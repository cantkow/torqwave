#pragma once

#include "Session.h"
#include "Sampler.h"

#include <cstdint>
#include <map>
#include <span>
#include <vector>

class TrackEffects;

/** Clean-room FL Studio (.flp and Zipped Loop Package .zip) importer.
    Structured as a two-stage pipeline:
    1) Stage 1 (parseBuffer / parseFile): pure binary decoder into plain C++ FlpProject structs.
    2) Stage 2 (buildSession / importFile): sample resolution + SessionState & TrackEffects builder. */
namespace FlpImport
{
    //==========================================================================
    // Safety limits enforced by the parser and ZIP extractor
    inline constexpr size_t maxEventPayloadBytes = 64u * 1024u * 1024u;
    inline constexpr size_t maxChannels          = 2048u;
    inline constexpr size_t maxPatterns          = 4096u;
    inline constexpr size_t maxArrangements      = 128u;
    inline constexpr size_t maxPlaylistItems     = 100000u;
    inline constexpr size_t maxNotesPerPattern   = 250000u;
    inline constexpr size_t maxEditEvents        = 250000u;
    inline constexpr size_t maxMixerInserts      = 128u;
    inline constexpr size_t maxAutoClips         = 2048u;
    inline constexpr size_t maxAutoPoints        = 65536u;
    inline constexpr size_t maxAutoLinks         = 8192u;
    inline constexpr size_t maxZipEntries        = 10000u;
    inline constexpr uint64_t maxZipTotalBytes   = 2ull * 1024ull * 1024ull * 1024ull;

    //==========================================================================
    // Stage 1 intermediate data model (pure C++, decoupled from SessionState)

    enum class ChannelType : uint8_t
    {
        sampler    = 0,
        ts404      = 1,
        generator  = 2,
        layer      = 3,
        audioClip  = 4,
        automation = 5
    };

    struct FlpChannel
    {
        int index = 0;
        ChannelType type = ChannelType::sampler;
        bool enabled = true;
        torq::String name;              // display name (event 203)
        torq::String pluginDll;         // internal plugin / wrapper DLL name (event 201)
        torq::String samplePath;        // raw sample filename / path (event 196)
        uint32_t colorBgr = 0;          // FL BGR color (event 128)
        bool hasColor = false;
        int mixerInsert = 0;            // 0 = Master, 1..125 = Mixer Insert (event 97)

        // Channel parameters (events 215 / 219 / 229 and scalar fallbacks)
        int32_t volume = 10000;         // 0..12800 (10000 = FL default)
        int32_t pan = 6400;             // 0..12800 (6400 = center)
        int32_t pitchCents = 0;         // coarse/fine pitch offset in cents
        int rootNote = 60;              // MIDI root key (C5 in FL = 60)
        int cutGroup = 0;               // cut group (0 = none)
        int cutByGroup = 0;             // cut-by group (0 = none)
        bool reverse = false;
        bool useLoopPoints = false;
        int loopType = 0;               // 0 = none, 1 = forward, 2 = ping-pong
        float sampleStartNorm = 0.0f;   // 0..1 normalized start offset (event 229)
        float sampleEndNorm = 1.0f;     // 0..1 normalized end offset (event 229)
        float trimThreshold = 0.0f;     // 0..1 trim amount (event 229)

        // Raw plugin blob (event 213) preserved for wrapper / synth decoders
        std::vector<uint8_t> pluginState;

        // Layer channel child indices (event 96)
        std::vector<int> layerChildren;
    };

    struct FlpNote
    {
        uint32_t position = 0;          // start tick
        uint16_t flags = 0;             // FL note flags (slide, porta, etc.)
        uint16_t rackChannel = 0;       // 0-based channel rack index
        uint32_t length = 0;            // duration in ticks (0 = step sequencer trigger)
        uint16_t key = 60;              // MIDI note number (0..127)
        uint16_t group = 0;
        uint8_t finePitch = 120;        // 0..240 (120 = 0 cents)
        uint8_t release = 64;           // 0..128
        uint8_t midiChannel = 0;        // 0..15 (FL note color)
        uint8_t pan = 64;               // 0..128 (64 = center)
        uint8_t velocity = 100;         // 0..128
        uint8_t modX = 128;             // 0..255
        uint8_t modY = 128;             // 0..255
    };

    struct FlpEditEvent
    {
        uint32_t position = 0;          // tick
        uint32_t targetId = 0;          // FL parameter / CC target
        int32_t value = 0;
    };

    struct FlpPattern
    {
        int id = 1;                     // 1-based FL pattern number
        torq::String name;              // event 193
        uint32_t colorBgr = 0;          // event 150
        bool hasColor = false;
        std::vector<FlpNote> notes;     // event 224 + legacy step events 22/23
        std::vector<FlpEditEvent> editEvents; // event 225
    };

    struct FlpPlaylistItem
    {
        uint32_t position = 0;          // start tick
        uint16_t patternBase = 20480;   // FL pattern index base
        uint16_t itemIndex = 0;         // >= patternBase: pattern clip; < patternBase: channel rack index
        uint32_t length = 0;            // length in ticks
        uint32_t trackIndex = 0;        // playlist track index (normalized 1-based where possible)
        uint16_t group = 0;
        uint16_t flags = 0;             // bit 0x2000 = muted
        int32_t startOffsetTicks = -1;  // for pattern clips (< 0 means unset/0)
        int32_t endOffsetTicks = -1;    // for pattern clips (< 0 means unset)
        float startOffsetSec = -1.0f;   // for audio clips (< 0 means unset/0)
        float endOffsetSec = -1.0f;     // for audio clips (< 0 means unset)

        bool isPattern() const noexcept
        {
            if (patternBase > 0)
                return itemIndex >= patternBase;
            return (itemIndex & 0x8000u) != 0;
        }

        int patternId() const noexcept
        {
            if (! isPattern())
                return 0;
            if (patternBase > 0)
            {
                const int diff = static_cast<int> (itemIndex) - static_cast<int> (patternBase);
                return diff > 0 ? diff : 1;
            }
            return static_cast<int> (itemIndex & 0x7FFFu) + 1;
        }

        int channelIndex() const noexcept
        {
            return isPattern() ? -1 : static_cast<int> (itemIndex);
        }

        bool isMuted() const noexcept
        {
            return (flags & 0x2000u) != 0;
        }
    };

    struct FlpPlaylistTrack
    {
        uint32_t index = 1;             // 1-based FL playlist track index
        uint32_t colorBgr = 0;
        bool hasColor = false;
        int32_t icon = 0;
        bool enabled = true;
        torq::String name;
    };

    struct FlpTimeMarker
    {
        uint32_t positionTicks = 0;
        uint8_t type = 0;               // 0 = marker, 1 = loop, 8 = time signature
        uint8_t numerator = 0;          // for time signature markers
        uint8_t denominator = 0;        // for time signature markers
        torq::String name;
    };

    struct FlpArrangement
    {
        uint32_t id = 0;
        torq::String name;
        std::vector<FlpPlaylistTrack> tracks;
        std::vector<FlpPlaylistItem> items;
        std::vector<FlpTimeMarker> markers;
    };

    struct FlpFxSlot
    {
        int slotIndex = 0;
        torq::String pluginDll;
        torq::String name;
        bool enabled = true;
        std::vector<uint8_t> state;
    };

    struct FlpMixerRoute
    {
        int targetInsert = 0;           // 0 = Master, 1..125 = destination insert
        int32_t sendLevel = 12800;      // 0..16000 (12800 = 0 dB, 0 = sidechain)
    };

    struct FlpMixerInsert
    {
        int index = 0;                  // 0 = Master, 1..125 = Inserts
        torq::String name;              // event 204
        uint32_t colorBgr = 0;          // event 149
        bool hasColor = false;
        int32_t volume = 12800;         // 0..16000 (12800 = 0 dB)
        int32_t pan = 0;                // -6400..+6400 (0 = center)
        int32_t stereoSep = 0;          // -64..+64
        bool muted = false;
        bool solo = false;
        bool invertPolarity = false;
        bool hasExplicitRoutes = false;
        std::vector<FlpMixerRoute> routes;
        std::vector<FlpFxSlot> fxSlots;
    };

    enum class AutoCurveMode : uint8_t
    {
        singleCurve  = 0,
        doubleCurve  = 1,
        hold         = 2,
        stairs       = 3,
        smoothStairs = 4,
        pulse        = 5,
        wave         = 6,
        halfSine     = 7
    };

    struct FlpAutoPoint
    {
        double timeBeats = 0.0;
        double value = 0.0;             // normalized 0..1
        float tension = 0.0f;           // -1..+1
        uint8_t mode = 0;               // AutoCurveMode (0..7)
    };

    struct FlpAutomationClip
    {
        int channelIndex = 0;
        float minVal = 0.0f;
        float maxVal = 1.0f;
        std::vector<FlpAutoPoint> points;
    };

    struct FlpAutomationLink
    {
        int autoChannelIndex = -1;
        uint32_t paramId = 0;
        int targetMixerInsert = -1;
        int targetChannel = -1;
        int targetFxSlot = -1;
        bool isTempo = false;
        bool isPan = false;
        bool isVolume = false;
    };

    struct FlpProject
    {
        int16_t format = 0;             // 0 = project, 16 = score
        uint16_t declaredChannels = 0;
        int ppq = 96;                   // ticks per quarter note

        torq::String flVersion;
        int versionMajor = 0;
        int versionMinor = 0;
        bool useUtf16 = false;

        double tempo = 120.0;           // BPM
        bool hasFineTempo = false;
        int beatsPerBar = 4;            // event 17
        int stepsPerBeat = 4;           // event 18
        int globalSwing = 0;            // event 11 (0..128)

        torq::String title;             // event 194
        torq::String comment;           // event 195
        torq::String genre;             // event 206
        torq::String author;            // event 207
        torq::String dataPath;          // event 202

        std::vector<FlpChannel> channels;
        std::vector<FlpPattern> patterns;
        std::vector<FlpArrangement> arrangements;
        int activeArrangement = 0;      // active arrangement index (event 100)
        std::vector<FlpMixerInsert> mixerInserts;
        std::vector<FlpAutomationClip> automationClips;
        std::vector<FlpAutomationLink> automationLinks;
        torq::StringArray parseWarnings;
    };

    struct ParseResult
    {
        FlpProject project;
        torq::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    //==========================================================================
    // Public API (shared with UI layer)

    struct ProjectPreview
    {
        torq::String title;
        torq::String flVersion;
        torq::StringArray arrangementNames;
        int activeArrangement = 0;
        torq::String error;
        bool ok() const noexcept { return error.isEmpty(); }
    };

    struct MissingAudioPlacement
    {
        torq::uint32 trackId = 0;
        torq::String clipName;
        torq::String originalPath;      // raw FL sample path
        torq::int64 position = 0;
        torq::int64 offset = 0;
        torq::int64 length = 0;
        float gainDb = 0.0f;
        bool muted = false;
        int colour = -1;
        double pitchSemitones = 0.0;
    };

    struct RelinkResult
    {
        int clipsRelinked = 0;
        int samplerZonesRelinked = 0;
        torq::StringArray stillMissing;
    };

    struct Report
    {
        torq::String projectTitle;
        torq::String flVersion;
        double tempo = 120.0;
        int beatsPerBar = 4;
        int ppq = 96;
        int patternsImported = 0;
        int patternClipsPlaced = 0;
        int instrumentTracks = 0;
        int audioTracks = 0;
        int audioClipsPlaced = 0;
        int busesCreated = 0;
        int markersImported = 0;
        int samplesResolved = 0;
        int fxMapped = 0;
        int wrappersMapped = 0;
        int vst2Skipped = 0;
        int automationClipsBaked = 0;
        int editEventLanes = 0;
        int sidechainsWired = 0;
        int arrangementsImported = 1;
        int slidesConverted = 0;
        int generatorsMapped = 0;
        int layerChannelsExpanded = 0;
        torq::StringArray missingSamples;
        torq::StringArray unmappedPlugins;
        torq::StringArray warnings;
        std::vector<MissingAudioPlacement> missingAudioClips;

        torq::String summaryText() const;
    };

    struct Options
    {
        double sampleRate = 48000.0;
        torq::File extraSampleFolder;
        torq::File zipExtractFolder;
        const torq::KnownPluginList* knownPlugins = nullptr;
        int arrangementIndex = -1;           // -1 = active/first, >= 0 = specific, -2 = all as ArrangerSections
        bool convertMonophonicSlides = true; // synthesize ControllerLane::pitchBend for monophonic FL slide notes
    };

    struct Result
    {
        SessionFile::Loaded loaded;
        Report report;
        bool ok() const noexcept { return loaded.error.isEmpty(); }
    };

    /** Evaluate a single FL automation curve segment for normalized u in [0, 1]. */
    double evaluateAutomationCurve (double u, double y0, double y1, float tension, uint8_t mode) noexcept;

    /** Returns true for .flp files and for .zip archives containing at least one safe .flp entry. */
    bool isFlpOrZipProject (const torq::File& file);

    /** Fast inspection of an .flp or .zip project to list arrangements before full import. */
    ProjectPreview inspectFile (const torq::File& file);

    /** Stage 1: Parse a raw .flp byte buffer into a plain FlpProject structure. */
    ParseResult parseBuffer (std::span<const uint8_t> data);

    /** Stage 1: Parse a .flp file from disk into a plain FlpProject structure. */
    ParseResult parseFile (const torq::File& file);

    /** Stage 2: Convert a parsed FlpProject into a SessionFile::Loaded + Report. */
    Result buildSession (const FlpProject& project,
                         const torq::File& sourceDir,
                         torq::AudioFormatManager& formats,
                         const Options& options = {});

    /** Full import pipeline for .flp and Zipped Loop Package (.zip) files. */
    Result importFile (const torq::File& file,
                       torq::AudioFormatManager& formats,
                       const Options& options = {});

    /** Scan searchFolder to restore missing Audio Clips and Sampler zones in place. */
    RelinkResult relinkMissingSamples (SessionState& state,
                                       TrackEffects& trackEffects,
                                       torq::AudioFormatManager& formats,
                                       const torq::File& searchFolder,
                                       Report& report);
}
