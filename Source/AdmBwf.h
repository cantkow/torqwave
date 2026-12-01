#pragma once

#include "Session.h"
#include "SessionMixer.h"
#include "SpatialRenderer.h"
#include "Surround.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** Clean-room ITU-R BS.2076 (ADM) + ITU-R BS.2088 (BW64 / RF64) + ITU-R BS.2094-2 (Common Definitions)
    + EBU Tech 3285 (BWF v2 / dbmd) + Dolby Atmos Master ADM Profile v1.1 exporter, validator, and importer.

    Key pro-interoperability properties:
    - Dual export profiles:
      1. ExportProfile::dolbyAtmosV1_1 (default): strict BS.2076-0 whitelist, custom RoomCentric* 7.1.2 bed
         (AC_00011001..100a, RC_* labels), AO_1001 bed reserving 1002..100a, dynamic objects starting at AO_100b
         with 1 channel/UID per audioObject (stereo objects split into L/R), mandatory jumpPosition,
         RIFF (< 4 GiB) / RF64 (>= 4 GiB), and EBU Tech 3285 v2 bext.
      2. ExportProfile::ituBs2076_3: ITU-R BS.2076-3 header, BS.2094-2 Common Definition bed IDs (AP_00010816 /
         AC_000108xx), BS.2076-3 PCM shortcut (AC_yyyyxxxx_00 in chna), loudnessMetadata with renderer config,
         and RIFF (< 4 GiB) / BW64 (>= 4 GiB) with zeroed ds64 dummy fields.
    - Streams 24-bit little-endian PCM (up to 128 channels at 48 kHz or 96 kHz) directly to disk
      with constant memory usage and stateful Kaiser-sinc resampling when sessionRate != outRate.
    - Measures ITU-R BS.1770-5 gated integrated loudness and 4x oversampled true peak (dBTP) on a
      5.1 (ITU-R BS.2051 System B) re-render for Dolby Atmos Music QC (-18 LKFS / -1 dBTP).
    - Validates structural, referential, BS.2094-2 common-definition, bext v2, dbmd framing, and
      strict Dolby Atmos v1.1 profile compliance.
    - Imports ADM BWF files (RIFF/RF64/BW64, Cartesian or Polar, BS.2076-0/2/3, BS.2094-2 common defs)
      back into a Torqwave Spatial session with bed tracks, object tracks, and 3D envelopes. */
namespace AdmBwf
{
    constexpr int maxChannels = Surround::maxAdmTracks;          // 128
    constexpr int bedChannels = Surround::sevenOneTwoChannels;   // 10 (7.1.2)
    constexpr int maxObjectChannels = maxChannels - bedChannels; // 118
    constexpr int maxElements = 123;                             // Dolby Profile v1.1 max beds + objects

    enum class ExportProfile
    {
        dolbyAtmosV1_1 = 0,   // Strict Dolby Atmos Master ADM Profile v1.1 (BS.2076-0 + RIFF/RF64)
        ituBs2076_3    = 1    // ITU-R BS.2076-3 + BS.2094-2 Common Definitions + RIFF/BW64
    };

    enum class ValidationProfile
    {
        permissive     = 0,   // Accepts BS.2076-0/2/3, Dolby Atmos v1.1, RIFF/RF64/BW64
        dolbyAtmosV1_1 = 1,   // Enforces strict Dolby Atmos Master ADM Profile v1.1 whitelist & rules
        ituBs2076_3    = 2    // Enforces ITU-R BS.2076-3 + BS.2088-2 rules
    };

    struct BlockKeyframe
    {
        double rtimeSec = 0.0;
        double durationSec = 0.0;
        float x = 0.0f;       // -1 left .. +1 right
        float y = 1.0f;       // -1 back .. +1 front
        float z = 0.0f;       // -1 floor .. 0 ear .. +1 ceiling
        float size = 0.0f;    // 0 point .. 1 diffuse
        float gain = 1.0f;    // linear (>= 0.0; may exceed 1.0)
        bool hasJumpPosition = false;
        int jumpPosition = 0;
        double interpolationLengthSec = 0.0;
        float width = 0.0f;
        float depth = 0.0f;
        float height = 0.0f;
        float diffuse = 0.0f;
        int importance = 10;
        bool channelLock = false;
        double channelLockMaxDistance = -1.0;
        bool hasDiffuse = false;
        bool hasImportance = false;
        bool hasRtime = false;
        bool hasDuration = false;
    };

    struct ObjectTrackDesc
    {
        torq::String name;
        int firstChannelIndex = 0;    // 0-based channel index in file (>= 10 when 7.1.2 bed is present)
        bool isStereoPair = false;    // uses 2 channels (L + R); split into 2 mono audioObjects in Dolby v1.1 mode
        BinauralMode binauralMode = BinauralMode::mid;
        std::vector<BlockKeyframe> keyframesL;
        std::vector<BlockKeyframe> keyframesR;   // populated when isStereoPair == true
    };

    struct ChnaEntry
    {
        uint16_t trackIndex = 0;      // 1-based channel index in data chunk
        torq::String trackUid;        // 12 chars max, e.g. ATU_00000001
        torq::String trackFormatRef;  // 14 chars max, e.g. AT_00011001_01 or AC_00010801_00
        torq::String packFormatRef;   // 11 chars max, e.g. AP_00011001 or AP_00010816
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
        ExportProfile profile = ExportProfile::dolbyAtmosV1_1;
        torq::String originationDate; // optional yyyy-mm-dd override (empty = current UTC)
        torq::String originationTime; // optional hh:mm:ss override (empty = current UTC)
        double loudnessRange = -HUGE_VAL;
        double maxMomentaryLoudness = -HUGE_VAL;
        double maxShortTermLoudness = -HUGE_VAL;
        torq::String loudnessRendererName { "Torqwave SpatialRenderer" };
        torq::String loudnessLayoutName { "5.1 (ITU-R BS.2051 System B)" };
    };

    struct ExportOptions
    {
        torq::String programmeName { "Torqwave Spatial Mix" };
        int targetSampleRate = 48000;      // 48000 (standard pro Atmos) or 96000
        int bitsPerSample = 24;            // 24-bit PCM (standard pro Atmos)
        double keyframeStepSec = 0.015;    // < 20 ms automation sampling during movement (static collapses to 1 block)
        bool forceRf64 = false;            // if false, auto-promotes RIFF -> RF64/BW64 when >= 4 GiB
        bool useBw64Header = false;        // ignored in dolbyAtmosV1_1 (RF64 only); used in ituBs2076_3 when >= 4 GiB
        bool includeBed712 = true;         // emit channels 1..10 as 7.1.2 bed
        uint64_t timeReferenceSamples = 0; // BWF bext timeReference (e.g. 01:00:00:00 = 172800000 at 48 kHz)
        ExportProfile profile = ExportProfile::dolbyAtmosV1_1;
        torq::String originationDate;      // optional deterministic yyyy-mm-dd override (empty = current UTC)
        torq::String originationTime;      // optional deterministic hh:mm:ss override (empty = current UTC)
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
        bool meetsAtmosLoudnessSpec = false;   // integrated <= -18.0 LKFS && truePeak <= -1.0 dBTP (on 5.1 render)
        torq::String loudnessLayout;           // e.g. "5.1 (ITU-R BS.2051 System B)"
        torq::String loudnessRenderer;         // renderer algorithm description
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
        bool hasDbmd = false;
        bool dbmdValid = false;
        bool hasBxml = false;
        bool hasSxml = false;
        bool bextHasLoudness = false;
        double bextIntegratedLoudness = -HUGE_VAL;
        double bextMaxTruePeak = -HUGE_VAL;
        uint64_t timeReference = 0;
        torq::String admVersion;
        int numProgrammes = 0;
        int numAudioObjects = 0;
        int numBedObjects = 0;
        int numDynamicObjects = 0;
    };

    struct ImportedSession
    {
        torq::String error;
        SessionState state;
        Metadata metadata;
    };

    /** Formats a time offset in seconds as ITU-R BS.2076 HH:MM:SS.fffff (5+ fractional digits). */
    torq::String formatAdmTime (double seconds, int fractionalDigits = 5);

    /** Parses an ITU-R BS.2076 time string (HH:MM:SS.fffff, HH:MM:SS.zzzzzSfffff, zzzzzSfffff, or ss.zzzzz) into seconds. */
    std::optional<double> parseAdmTime (const torq::String& text);

    /** Generates the ADM axml XML document (Dolby Atmos v1.1 or ITU-R BS.2076-3) and matching chna entries. */
    torq::String buildAxml (const Metadata& meta, std::vector<ChnaEntry>& outChna);

    /** Serializes chna entries into the exact ITU-R BS.2088 binary chunk payload (4 + 40*N bytes). */
    std::vector<uint8_t> serializeChna (int numTracks, const std::vector<ChnaEntry>& entries);

    /** Parses a binary chna chunk payload into ChnaEntry structs (bounds-checked & fuzz-safe). */
    bool parseChna (const uint8_t* data, size_t size, int& outNumTracks, std::vector<ChnaEntry>& outEntries);

    /** Validates EBU Tech 3285 Supplement 6 <dbmd> chunk framing and per-segment two's-complement checksums. */
    bool validateDbmdChunk (const uint8_t* data, size_t size, torq::StringArray* errorsOut = nullptr);

    /** Parses and validates an ADM BWF byte buffer (used by both validateFile and ASan/UBSan fuzzing). */
    ValidationReport validateBytes (const uint8_t* data, size_t size,
                                    ValidationProfile profile = ValidationProfile::permissive);

    /** Validates an ADM BWF .wav/.bw64 file on disk (streams header/tail chunks without loading full PCM). */
    ValidationReport validateFile (const torq::File& file,
                                   ValidationProfile profile = ValidationProfile::permissive);

    /** Streaming 64-bit ADM BWF writer: writes 24-bit PCM blocks directly to disk and finalizes
        axml, chna, bext v2, and RIFF/RF64/BW64 sizes without holding full PCM in memory. */
    class StreamingWriter
    {
    public:
        StreamingWriter();
        ~StreamingWriter();

        bool open (const torq::File& target, int numChannels, int sampleRate, int bitsPerSample = 24,
                   uint64_t timeReference = 0, const torq::String& description = "Torqwave ADM BWF",
                   bool forceRf64 = false, bool useBw64 = false,
                   ExportProfile profile = ExportProfile::dolbyAtmosV1_1,
                   const torq::String& originationDate = {},
                   const torq::String& originationTime = {});

        /** Writes numFrames of non-interleaved float channel pointers [0..numChannels-1]. */
        bool writeBlock (const float* const* channels, int numFrames);

        /** Writes axml + chna chunks, patches bext v2 loudness and RIFF/RF64/BW64 + ds64 + data sizes, then closes. */
        bool finalize (const Metadata& meta, torq::String* errorOut = nullptr);

        uint64_t getFramesWritten() const noexcept { return framesWritten; }
        bool used64BitContainer() const noexcept { return promoted64; }

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        uint64_t framesWritten = 0;
        bool promoted64 = false;
    };

    /** Exports a Torqwave SessionState (spatial or surround) over `range` directly to an ADM BWF (.wav) file,
        streaming PCM blocks to disk and measuring BS.1770-5 5.1 loudness + 4x oversampled true peak. */
    ExportResult exportSession (const SessionState& state,
                                torq::Range<torq::int64> range,
                                const torq::File& target,
                                const ExportOptions& options = {},
                                SessionMixer::Inserts* inserts = nullptr,
                                const std::function<bool (float progress)>& progress = {});

    /** Imports an ADM BWF (.wav/.bw64) file (RIFF, RF64, or BW64; Cartesian or Polar; BS.2076-0/2/3;
        Dolby Atmos v1.1 or BS.2094-2 common definitions) into a new Torqwave Spatial SessionState. */
    ImportedSession importFile (const torq::File& file,
                                const std::function<bool (float progress)>& progress = {});
}
