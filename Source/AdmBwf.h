#pragma once

#include "Session.h"
#include "SessionMixer.h"
#include "SpatialRenderer.h"
#include "Surround.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

/** Clean-room ITU-R BS.2076 (ADM) + ITU-R BS.2088 (BW64 / RF64) + EBU Tech 3285 (BWF)
    exporter, validator, and importer for pro-interoperable Dolby Atmos-compatible ADM BWF (.wav) masters.

    Key pro-interoperability properties:
    - Streams 24-bit little-endian PCM (up to 128 channels at 48 kHz or 96 kHz) directly to disk
      with constant memory usage, automatically promoting RIFF -> RF64 (or BW64) via ds64 past 4 GiB.
    - Writes canonical 16-byte WAVE_FORMAT_PCM fmt chunk, 602-byte EBU Tech 3285 v1 bext chunk,
      ITU-R BS.2076-2 axml XML chunk (7.1.2 bed + dynamic Cartesian 3D objects + loudnessMetadata),
      and exact ITU-R BS.2088 40-byte-record chna chunk.
    - Validates structural & referential integrity across RIFF/RF64/BW64, fmt, bext, data, chna, and axml.
    - Imports existing ADM BWF files (both Cartesian and Polar trajectories) back into a Torqwave
      Spatial session with bed tracks, object tracks, and reconstructed X/Y/Z/size envelopes. */
namespace AdmBwf
{
    constexpr int maxChannels = Surround::maxAdmTracks;   // 128
    constexpr int bedChannels = Surround::sevenOneTwoChannels;   // 10 (7.1.2)
    constexpr int maxObjectChannels = maxChannels - bedChannels; // 118

    struct BlockKeyframe
    {
        double rtimeSec = 0.0;
        double durationSec = 0.0;
        float x = 0.0f;       // -1 left .. +1 right
        float y = 1.0f;       // -1 back .. +1 front
        float z = 0.0f;       // -1 floor .. 0 ear .. +1 ceiling
        float size = 0.0f;    // 0 point .. 1 diffuse
        float gain = 1.0f;    // linear
    };

    struct ObjectTrackDesc
    {
        torq::String name;
        int firstChannelIndex = 0;    // 0-based channel index in file (>= 10 when 7.1.2 bed is present)
        bool isStereoPair = false;    // uses 2 channels (L + R) under one audioObject
        BinauralMode binauralMode = BinauralMode::mid;
        std::vector<BlockKeyframe> keyframesL;
        std::vector<BlockKeyframe> keyframesR;   // populated when isStereoPair == true
    };

    struct ChnaEntry
    {
        uint16_t trackIndex = 0;      // 1-based channel index in data chunk
        torq::String trackUid;        // 12 chars max, e.g. ATU_00000001
        torq::String trackFormatRef;  // 14 chars max, e.g. AT_00010001_01
        torq::String packFormatRef;   // 11 chars max, e.g. AP_00011001
    };

    struct Metadata
    {
        torq::String programmeName { "Torqwave Spatial Mix" };
        torq::String originator { "Torqwave" };
        int sampleRate = 48000;
        int bitsPerSample = 24;
        int numChannels = bedChannels;
        uint64_t numFrames = 0;
        uint64_t timeReference = 0;
        bool hasBed712 = true;
        BinauralMode bedBinauralMode = BinauralMode::mid;
        double integratedLoudness = -18.0;
        double maxTruePeak = -1.0;
        bool hasLoudness = false;
        std::vector<ObjectTrackDesc> objects;
        std::vector<ChnaEntry> chna;
    };

    struct ExportOptions
    {
        torq::String programmeName { "Torqwave Spatial Mix" };
        int targetSampleRate = 48000;      // 48000 (standard pro Atmos) or 96000
        int bitsPerSample = 24;            // 24-bit PCM (standard pro Atmos)
        double keyframeStepSec = 0.050;    // 50 ms automation sampling during movement (static collapses to 1 block)
        bool forceRf64 = false;            // if false, auto-promotes RIFF -> RF64 when > 4 GiB
        bool useBw64Header = false;        // if true (with RF64/BW64), writes "BW64" instead of "RF64"
        bool includeBed712 = true;         // always emit channels 1..10 as 7.1.2 bed (required by most pro Atmos workflows)
        uint64_t timeReferenceSamples = 0; // BWF bext timeReference (e.g. 01:00:00:00 = 172800000 at 48 kHz)
    };

    struct ExportResult
    {
        torq::String error;
        int numChannels = 0;
        int numObjectTracks = 0;
        int sampleRate = 48000;
        uint64_t numFrames = 0;
        uint64_t fileSizeBytes = 0;
        bool used64BitHeader = false;
        double integratedLoudness = -HUGE_VAL;
        double maxTruePeak = -HUGE_VAL;
        bool meetsAtmosLoudnessSpec = false;   // integrated <= -18.0 LUFS && truePeak <= -1.0 dBTP
    };

    struct ValidationReport
    {
        bool ok = false;
        torq::String container;        // "RIFF", "RF64", or "BW64"
        int sampleRate = 0;
        int bitsPerSample = 0;
        int numChannels = 0;
        uint64_t numFrames = 0;
        int bedChannels = 0;
        int numObjectChannels = 0;
        int numChnaEntries = 0;
        bool hasBext = false;
        bool hasAxml = false;
        bool hasChna = false;
        bool hasLoudness = false;
        double integratedLoudness = -HUGE_VAL;
        double maxTruePeak = -HUGE_VAL;
        torq::StringArray errors;
        torq::StringArray warnings;
    };

    struct ImportedSession
    {
        torq::String error;
        SessionState state;
        Metadata metadata;
    };

    /** Formats a time offset in seconds as ITU-R BS.2076 HH:MM:SS.fffff (5 fractional digits). */
    torq::String formatAdmTime (double seconds);

    /** Parses an ITU-R BS.2076 time string (HH:MM:SS.fffff or HH:MM:SS.fffffS48000) into seconds. */
    std::optional<double> parseAdmTime (const torq::String& text);

    /** Generates the canonical ITU-R BS.2076-2 axml XML document and matching chna entries. */
    torq::String buildAxml (const Metadata& meta, std::vector<ChnaEntry>& outChna);

    /** Serializes chna entries into the exact ITU-R BS.2088 binary chunk payload (4 + 40*N bytes). */
    std::vector<uint8_t> serializeChna (int numTracks, const std::vector<ChnaEntry>& entries);

    /** Parses a binary chna chunk payload into ChnaEntry structs (bounds-checked & fuzz-safe). */
    bool parseChna (const uint8_t* data, size_t size, int& outNumTracks, std::vector<ChnaEntry>& outEntries);

    /** Parses and validates an ADM BWF byte buffer (used by both validateFile and ASan/UBSan fuzzing). */
    ValidationReport validateBytes (const uint8_t* data, size_t size);

    /** Validates an ADM BWF .wav file on disk (streams header/tail chunks without loading full PCM). */
    ValidationReport validateFile (const torq::File& file);

    /** Streaming 64-bit ADM BWF writer: writes 24-bit PCM blocks directly to disk and finalizes
        axml, chna, bext, and RIFF/RF64/BW64 sizes without holding full PCM in memory. */
    class StreamingWriter
    {
    public:
        StreamingWriter();
        ~StreamingWriter();

        bool open (const torq::File& target, int numChannels, int sampleRate, int bitsPerSample = 24,
                   uint64_t timeReference = 0, const torq::String& description = "Torqwave ADM BWF",
                   bool forceRf64 = false, bool useBw64 = false);

        /** Writes numFrames of non-interleaved float channel pointers [0..numChannels-1]. */
        bool writeBlock (const float* const* channels, int numFrames);

        /** Writes axml + chna chunks and patches RIFF/RF64/BW64 + ds64 + data sizes, then closes. */
        bool finalize (const Metadata& meta, torq::String* errorOut = nullptr);

        uint64_t getFramesWritten() const noexcept { return framesWritten; }
        bool used64BitContainer() const noexcept { return promoted64; }

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        uint64_t framesWritten = 0;
        bool promoted64 = false;
    };

    /** Exports a Torqwave SessionState (spatial or surround) over `range` directly to a pro-ready
        ADM BWF (.wav) file, streaming PCM blocks to disk and measuring BS.1770-4 loudness + true peak. */
    ExportResult exportSession (const SessionState& state,
                                torq::Range<torq::int64> range,
                                const torq::File& target,
                                const ExportOptions& options = {},
                                SessionMixer::Inserts* inserts = nullptr,
                                const std::function<bool (float progress)>& progress = {});

    /** Imports any pro ADM BWF (.wav) file (RIFF, RF64, or BW64; Cartesian or Polar metadata) into
        a new Torqwave Spatial SessionState with bed + object tracks and reconstructed 3D envelopes. */
    ImportedSession importFile (const torq::File& file,
                                const std::function<bool (float progress)>& progress = {});
}
