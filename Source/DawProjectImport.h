#pragma once

#include "Session.h"
#include "PluginImportHelper.h"

#include <cstdint>
#include <map>
#include <span>
#include <vector>

/** Clean-room DAWproject (.dawproject v1.0) open-standard project importer.
    Conforms to the published DAWproject Project.xsd / MetaData.xsd specification
    (interoperable with Cubase 14/15, Cubasis 3.7.5+, Bitwig Studio, and Studio One).
    Two-stage pipeline:
      1) Stage 1 (parseXmlBuffer / parseArchiveBuffer): pure ZIP + XML decoder into plain C++ structs.
      2) Stage 2 (buildSession / importFile): media resolution + SessionState & TrackEffects builder. */
namespace DawProjectImport
{
    //==========================================================================
    // Safety limits enforced by the ZIP/XML parser (fuzz-hardened)
    inline constexpr size_t maxZipEntries        = 10000u;
    inline constexpr uint64_t maxZipTotalBytes   = 2ull * 1024ull * 1024ull * 1024ull;
    inline constexpr size_t maxXmlBytes          = 64u * 1024u * 1024u;
    inline constexpr size_t maxStateBytes        = 32u * 1024u * 1024u;
    inline constexpr int    maxXmlDepth          = 64;
    inline constexpr size_t maxTracks            = 2048u;
    inline constexpr size_t maxClips             = 100000u;
    inline constexpr size_t maxNotesPerClip      = 250000u;
    inline constexpr size_t maxPointsPerLane     = 250000u;
    inline constexpr size_t maxWarpsPerClip      = 65536u;
    inline constexpr size_t maxDevicesPerTrack   = 128u;
    inline constexpr size_t maxMarkers           = 16384u;

    //==========================================================================
    // Stage 1 intermediate data model (pure C++, decoupled from SessionState)

    enum class TimeUnit { beats, seconds };
    enum class ParamUnit { unknown, linear, normalized, percent, decibel, hertz, semitones, seconds, beats, bpm };
    enum class MixerRole { regular, master, effect, submix, vca };
    enum class DeviceKind { unknown, vst3, vst2, clap, au, equalizer, compressor, limiter, noiseGate, builtin };
    enum class DeviceRole { unknown, instrument, noteFX, audioFX, analyzer };
    enum class EqBandType { bell, lowShelf, highShelf, highPass, lowPass, bandPass, notch };

    struct DawMetadata
    {
        torq::String title;
        torq::String artist;
        torq::String album;
        torq::String composer;
        torq::String producer;
        torq::String genre;
        torq::String year;
        torq::String comment;
    };

    struct DawParam
    {
        torq::String id;
        torq::String name;
        int parameterID = -1;
        ParamUnit unit = ParamUnit::unknown;
        double value = 0.0;
        double minVal = 0.0;
        double maxVal = 1.0;
        bool hasValue = false;
        bool hasMin = false;
        bool hasMax = false;
        bool boolValue = false;
        bool isBool = false;
    };

    struct DawSend
    {
        torq::String id;
        torq::String name;
        torq::String destinationChannelId;
        bool preFader = false;
        bool enabled = true;
        DawParam volume;
        DawParam pan;
    };

    struct DawEqBand
    {
        EqBandType type = EqBandType::bell;
        double freqHz = 1000.0;
        double gainDb = 0.0;
        double q = 0.70710678;
        bool enabled = true;
        int order = 2;
    };

    struct DawDevice
    {
        torq::String id;
        torq::String name;
        torq::String deviceName;
        torq::String deviceID;
        torq::String deviceVendor;
        torq::String pluginVersion;
        DeviceKind kind = DeviceKind::unknown;
        DeviceRole role = DeviceRole::audioFX;
        bool enabled = true;
        bool loaded = true;

        torq::String statePath;
        bool stateExternal = false;

        // Standard DAWproject built-in device parameters
        std::vector<DawEqBand> eqBands;
        DawParam inputGain;
        DawParam outputGain;
        DawParam threshold;
        DawParam ratio;
        DawParam attack;
        DawParam release;
        DawParam range;
        DawParam autoMakeup;

        // Generic parameters (used for automation target lookup)
        std::vector<DawParam> parameters;
    };

    struct DawChannel
    {
        torq::String id;
        torq::String name;
        MixerRole role = MixerRole::regular;
        int audioChannels = 2;
        torq::String destinationChannelId;
        bool solo = false;
        DawParam volume;
        DawParam pan;
        DawParam mute;
        std::vector<DawSend> sends;
        std::vector<DawDevice> devices;
    };

    struct DawTrack
    {
        torq::String id;
        torq::String name;
        torq::String colorHex;
        torq::String comment;
        torq::String parentTrackId;
        bool hasAudioContent = false;
        bool hasNotesContent = false;
        bool hasTracksContent = false;
        bool hasMarkersContent = false;
        bool hasVideoContent = false;
        bool loaded = true;
        bool hasChannel = false;
        DawChannel channel;
    };

    struct DawNote
    {
        double time = 0.0;
        double duration = 0.25;
        int channel = 0;        // 0..15 in DAWproject
        int key = 60;
        double velocity = 0.8;
        double releaseVelocity = 0.0;
    };

    struct DawAutoPoint
    {
        double time = 0.0;
        double value = 0.0;
        bool hold = false;
    };

    struct DawAutoLane
    {
        torq::String trackId;
        torq::String targetParameterId;
        torq::String expression; // channelController, pitchBend, gain, pan, ...
        int controller = -1;
        int midiChannel = 0;
        TimeUnit timeUnit = TimeUnit::beats;
        ParamUnit unit = ParamUnit::unknown;
        std::vector<DawAutoPoint> points;
    };

    struct DawWarpPoint
    {
        double time = 0.0;        // timeline time (in Warps timeUnit, typically beats)
        double contentTime = 0.0; // media time (in Warps contentTimeUnit, typically seconds)
    };

    struct DawClip
    {
        torq::String trackId;
        torq::String name;
        torq::String colorHex;
        torq::String comment;
        TimeUnit timeUnit = TimeUnit::beats;
        TimeUnit contentTimeUnit = TimeUnit::beats;
        TimeUnit fadeTimeUnit = TimeUnit::seconds;
        bool hasContentTimeUnit = false;
        bool hasFadeTimeUnit = false;

        double time = 0.0;
        double duration = 0.0;
        bool hasDuration = false;
        double playStart = 0.0;
        double playStop = 0.0;
        bool hasPlayStart = false;
        bool hasPlayStop = false;
        double loopStart = 0.0;
        double loopEnd = 0.0;
        bool hasLoop = false;
        double fadeInTime = 0.0;
        double fadeOutTime = 0.0;
        bool enabled = true;

        // Audio payload
        bool isAudio = false;
        torq::String audioPath;
        bool audioExternal = false;
        double audioDurationSec = 0.0;
        int audioChannels = 2;
        int audioSampleRate = 48000;
        bool hasWarps = false;
        TimeUnit warpsTimeUnit = TimeUnit::beats;
        TimeUnit warpsContentTimeUnit = TimeUnit::seconds;
        std::vector<DawWarpPoint> warps;
        std::vector<DawAutoPoint> clipGainPoints;
        ParamUnit clipGainUnit = ParamUnit::linear;
        TimeUnit clipGainTimeUnit = TimeUnit::seconds;

        // MIDI / Notes payload
        bool isNotes = false;
        TimeUnit notesTimeUnit = TimeUnit::beats;
        std::vector<DawNote> notes;
        std::vector<DawAutoLane> clipControllerLanes;

        // Video payload
        bool isVideo = false;
        torq::String videoPath;
        bool videoExternal = false;
    };

    struct DawMarker
    {
        double time = 0.0;
        TimeUnit timeUnit = TimeUnit::beats;
        torq::String name;
        torq::String colorHex;
        torq::String comment;
    };

    struct DawTempoPoint
    {
        double time = 0.0;
        double bpm = 120.0;
        bool hold = true;
    };

    struct DawTimeSigPoint
    {
        double time = 0.0;
        int numerator = 4;
        int denominator = 4;
    };

    struct DawProjectData
    {
        torq::String schemaVersion;
        torq::String applicationName;
        torq::String applicationVersion;
        DawMetadata metadata;

        double tempo = 120.0;
        torq::String tempoParamId;
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        torq::String timeSigParamId;

        std::vector<DawTrack> tracks;
        std::vector<DawChannel> standaloneChannels;

        TimeUnit tempoTimeUnit = TimeUnit::beats;
        std::vector<DawTempoPoint> tempoAutomation;
        TimeUnit timeSigTimeUnit = TimeUnit::beats;
        std::vector<DawTimeSigPoint> timeSigAutomation;

        std::vector<DawClip> clips;
        std::vector<DawAutoLane> automationLanes;
        std::vector<DawMarker> markers;

        torq::StringArray parseWarnings;
    };

    struct ParseResult
    {
        DawProjectData project;
        std::map<torq::String, std::vector<uint8_t>> embeddedStates; // plugin state blobs extracted from ZIP
        torq::StringArray embeddedAudioPaths;
        torq::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    //==========================================================================
    // Public API (shared with UI layer)

    struct MissingAudioPlacement
    {
        torq::uint32 trackId = 0;
        torq::String clipName;
        torq::String originalPath;
        torq::int64 position = 0;
        torq::int64 offset = 0;
        torq::int64 length = 0;
        torq::int64 fadeIn = 0;
        torq::int64 fadeOut = 0;
        bool muted = false;
        int colour = -1;
    };

    struct RelinkResult
    {
        int clipsRelinked = 0;
        torq::StringArray stillMissing;
    };

    struct Report
    {
        torq::String projectTitle;
        torq::String sourceApp;
        torq::String schemaVersion;
        double tempo = 120.0;
        int beatsPerBar = 4;
        int timeSigDenominator = 4;
        int audioTracks = 0;
        int instrumentTracks = 0;
        int busesCreated = 0;
        int foldersCreated = 0;
        int vcasCreated = 0;
        int audioClipsPlaced = 0;
        int noteClipsPlaced = 0;
        int warpedClips = 0;
        int markersImported = 0;
        int samplesResolved = 0;
        int builtInDevicesMapped = 0;
        int pluginsMapped = 0;
        int automationLanesImported = 0;
        int tempoChangesImported = 0;
        torq::StringArray missingSamples;
        torq::StringArray unmappedPlugins;
        torq::StringArray warnings;
        std::vector<MissingAudioPlacement> missingAudioClips;

        torq::String summaryText() const;
    };

    struct Options
    {
        double sampleRate = 48000.0;
        torq::File extractFolder;
        torq::File extraSampleFolder;
        const torq::KnownPluginList* knownPlugins = nullptr;
        bool allowExternalDiskPaths = true;
    };

    struct Result
    {
        SessionFile::Loaded loaded;
        Report report;
        bool ok() const noexcept { return loaded.error.isEmpty(); }
    };

    /** Returns true for .dawproject files that are valid ZIP archives containing project.xml. */
    bool isDawProjectFile (const torq::File& file);

    /** Stage 1: Parse raw project.xml (and optional metadata.xml) bytes into DawProjectData. */
    ParseResult parseXmlBuffer (std::span<const uint8_t> projectXmlBytes,
                                std::span<const uint8_t> metadataXmlBytes = {});

    /** Stage 1: Parse a raw .dawproject ZIP archive buffer in memory (fuzz-safe, no disk I/O). */
    ParseResult parseArchiveBuffer (std::span<const uint8_t> zipBytes);

    /** Stage 2: Convert a parsed DawProjectData into SessionFile::Loaded + Report. */
    Result buildSession (const DawProjectData& project,
                         const std::map<torq::String, std::vector<uint8_t>>& embeddedStates,
                         const torq::File& extractedDir,
                         const torq::File& sourceDir,
                         torq::AudioFormatManager& formats,
                         const Options& options = {});

    /** Full import pipeline for a .dawproject file on disk. */
    Result importFile (const torq::File& file,
                       torq::AudioFormatManager& formats,
                       const Options& options = {});

    /** Scan searchFolder to restore missing external Audio Clips in place. */
    RelinkResult relinkMissingSamples (SessionState& state,
                                       torq::AudioFormatManager& formats,
                                       const torq::File& searchFolder,
                                       Report& report);
}
