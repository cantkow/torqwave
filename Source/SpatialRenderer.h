#pragma once

#include "Loudness.h"
#include "Session.h"
#include "Surround.h"
#include <array>
#include <atomic>
#include <vector>

/** Clean-room 3D object-based spatial renderer implementing ITU-R BS.2127-1 Cartesian/allocentric
    (Section 7.3.10 point-source & Section 7.3.11 extent) and polar/egocentric VBAP speaker panning,
    paired with Torqwave's own analytical headphone binaural monitor.

    - Zero third-party SDKs, zero binary HRTF asset dependencies, 100% AGPL-3.0 C++20.
    - Audio-thread rendering is strictly allocation-free after prepare().
    - Supports BS.2051-3 Systems A (2.0), B (5.1), D (5.1.4), I (7.1), J (7.1.4), Z (Headphones),
      plus BS.2094-2 7.1.2 (2+7+0) and 9.1.6 (6+9+0).
    - Torqwave's BinauralProcessor is an independent analytical headphone monitor driven by the
      BS.2127-1 compliant 7.1.4 virtual rig (not a Dolby proprietary binaural renderer). */
namespace SpatialRenderer
{
    constexpr int maxOutputChannels = Surround::nineOneSixChannels;   // 16
    constexpr int maxTelemetryObjects = 64;

    struct Vec3
    {
        float x = 0.0f;   // -1 left .. +1 right
        float y = 1.0f;   // -1 back .. +1 front
        float z = 0.0f;   // -1 floor .. 0 ear .. +1 ceiling
    };

    /** Object position with explicit coordinate-system selector (BS.2127-1 Section 7.3.1). */
    struct SpatialPos
    {
        float x = 0.0f;          // -1 left .. +1 right
        float y = 1.0f;          // -1 back .. +1 front
        float z = 0.0f;          // -1 floor .. 0 ear .. +1 ceiling
        bool cartesian = true;   // true: BS.2127-1 Cartesian/allocentric; false: Polar/egocentric VBAP

        /** Builds a polar-mode direction vector from ADM polar coordinates (+az left, +el up). */
        static SpatialPos fromPolar (float azDeg, float elDeg, float distance = 1.0f) noexcept;
    };

    /** Computes BS.2127-1 speaker gains for an object at `pos` with independent (width, depth, height)
        extents in [0, 1] targeting an explicit Surround::Layout.
        - When pos.cartesian == true: runs BS.2127-1 Section 7.3.10 point-source & Section 7.3.11 extent panner.
        - When pos.cartesian == false: runs polar/egocentric 3D VBAP (symmetric rear quad + nadir/zenith).
        - LFE channel is always 0.0f for Objects.
        - Deferred (TODO): screenRef, objectDivergence, zoneExclusion, channelLock, 512-tap MT19937 decorrelators. */
    std::array<float, maxOutputChannels> objectGains (SpatialPos pos,
                                                      float width, float depth, float height,
                                                      Surround::Layout layout) noexcept;

    /** Computes BS.2127-1 speaker gains targeting a SpatialMonitorMode (binaural uses 7.1.4 virtual rig). */
    std::array<float, maxOutputChannels> objectGains (SpatialPos pos,
                                                      float width, float depth, float height,
                                                      SpatialMonitorMode mode) noexcept;

    /** Backward-compatible convenience wrapper computing Cartesian BS.2127-1 gains for isotropic `size`. */
    std::array<float, maxOutputChannels> vbapGains (Vec3 pos, float size, SpatialMonitorMode mode) noexcept;

    /** Computes L and R 3D object positions for a stereo source with width in [0, 1]. */
    std::pair<Vec3, Vec3> stereoObjectPositions (const SurroundPan& pan) noexcept;

    /** BS.2127-1 Section 6.4-6.5 / 7.2 ADM block timing and gain interpolation descriptor (Cases A/B/C/D). */
    struct BlockTiming
    {
        double startTime = 0.0;
        double duration = 0.0;
        bool jumpPosition = false;
        bool hasInterpolationLength = false;
        double interpolationLength = 0.0;
        bool isFirstOrAfterGap = false;
    };

    /** Computes the ramp target time for an ADM block per BS.2127-1 Cases A/B/C/D. */
    double blockTargetTime (const BlockTiming& block) noexcept;

    /** Evaluates linear gain interpolation at time `t` within [startTime, startTime + duration). */
    float interpolateBlockGain (double t, const BlockTiming& block, float fromGain, float toGain) noexcept;

    /** Maps a 10-channel 7.1.2 bed (L R C LFE Lss Rss Lrs Rrs Ltm Rtm) into a target speaker layout
        buffer (additive into dst). For SpatialMonitorMode::binaural, mixes into a 12-ch 7.1.4 rig. */
    void mixBed712Into (const float* const* bed10,
                        float* const* dst,
                        int dstChannels,
                        SpatialMonitorMode mode,
                        int numFrames) noexcept;

    /** Single object snapshot for live 3D room visualization. */
    struct ObjectTelemetry
    {
        torq::uint32 trackId = 0;
        float x = 0.0f;
        float y = 1.0f;
        float z = 0.0f;
        float size = 0.0f;
        float peak = 0.0f;
        bool isBed = false;
        bool isStereoRight = false;
    };

    /** Lock-free live telemetry snapshot updated by the audio engine and read by the UI. */
    class Telemetry
    {
    public:
        struct Snapshot
        {
            int numObjects = 0;
            std::array<ObjectTelemetry, maxTelemetryObjects> objects {};
            std::array<float, maxOutputChannels> speakerPeaks {};
            float momentaryLufs = -100.0f;       // 400 ms BS.1770-5 K-weighted momentary on 5.1 re-render (LKFS)
            float truePeakDb = -100.0f;          // Oversampled BS.1770-5 true peak on 5.1 re-render (dBTP)
            int activeChannels = 2;              // Spatial monitor layout channel count
            int hardwareChannels = 2;            // Actual hardware output channel count (2 when folded down)
            Surround::Layout monitorLayout = Surround::Layout::headphones;
        };

        void publish (const Snapshot& s) noexcept;
        Snapshot read() const noexcept;
        void clear() noexcept;

    private:
        std::array<Snapshot, 2> buffers {};
        std::atomic<int> activeIndex { 0 };
    };

    /** Torqwave's clean-room analytical headphone monitor transforming a 12-channel 7.1.4 virtual
        speaker rig (with optional dry stereo bypass for BinauralMode::off and 3 distance feeds
        for Near / Mid / Far) into stereo headphones (BS.2051-3 System Z). Allocation-free during process(). */
    class BinauralProcessor
    {
    public:
        void prepare (double sampleRate);
        void reset() noexcept;

        /** Processes 12-channel 7.1.4 virtual rig (near, mid, far) plus optional dry stereo bypass
            into stereo outL / outR (overwrites outL and outR). Any distance rig pointer may be null. */
        void process (const float* const* rigNear12,
                      const float* const* rigMid12,
                      const float* const* rigFar12,
                      const float* dryBypassL,
                      const float* dryBypassR,
                      float* outL,
                      float* outR,
                      int numFrames) noexcept;

        /** Convenience: renders a single 12-channel 7.1.4 virtual rig at a uniform BinauralMode. */
        void processSingleRig (const float* const* rig12,
                               BinauralMode mode,
                               float* outL,
                               float* outR,
                               int numFrames) noexcept;

    private:
        struct Biquad
        {
            float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
            float z1 = 0.0f, z2 = 0.0f;

            void reset() noexcept { z1 = z2 = 0.0f; }
            float tick (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        struct HeadShadow
        {
            float b0 = 1.0f, b1 = 0.0f, a1 = 0.0f;
            float x1 = 0.0f, y1 = 0.0f;

            void reset() noexcept { x1 = y1 = 0.0f; }
            float tick (float x) noexcept
            {
                const float y = b0 * x + b1 * x1 - a1 * y1;
                x1 = x;
                y1 = y;
                return y;
            }
        };

        struct FracDelay
        {
            static constexpr int kSize = 128;   // supports full Woodworth ITD up to 96+ kHz (~63 samples @ 96k)
            static constexpr int kMask = kSize - 1;
            std::array<float, kSize> buf {};
            int writePos = 0;
            float delaySamples = 0.0f;

            void reset() noexcept { buf.fill (0.0f); writePos = 0; }
            float tick (float x) noexcept
            {
                buf[(size_t) writePos] = x;
                const float r = (float) writePos - delaySamples;
                const int i0 = ((int) std::floor (r)) & kMask;
                const int i1 = (i0 + 1) & kMask;
                const float frac = r - std::floor (r);
                writePos = (writePos + 1) & kMask;
                return buf[(size_t) i0] * (1.0f - frac) + buf[(size_t) i1] * frac;
            }
        };

        struct EarPath
        {
            FracDelay itd;
            HeadShadow shadow;
            Biquad pinna1;
            Biquad pinna2;
            float gain = 1.0f;

            void reset() noexcept
            {
                itd.reset();
                shadow.reset();
                pinna1.reset();
                pinna2.reset();
            }
        };

        struct EarlyReflections
        {
            static constexpr int kBufSize = 8192;   // accommodates scaled reflection taps up to 192 kHz
            static constexpr int kMask = kBufSize - 1;
            std::array<float, kBufSize> bufL {}, bufR {};
            int tapsL[4] { 311, 563, 887, 1327 };
            int tapsR[4] { 349, 619, 941, 1399 };
            int writePos = 0;
            Biquad dampL, dampR;

            void prepare (double sr);
            void reset() noexcept
            {
                bufL.fill (0.0f);
                bufR.fill (0.0f);
                writePos = 0;
                dampL.reset();
                dampR.reset();
            }
            void tick (float inL, float inR, float wetGain, float& outL, float& outR) noexcept;
        };

        double sampleRate = 48000.0;
        std::array<EarPath, Surround::sevenOneFourChannels> earL {};
        std::array<EarPath, Surround::sevenOneFourChannels> earR {};
        Biquad lfeFilter;
        EarlyReflections roomNear, roomMid, roomFar;

        static Biquad makePeak (double sr, double freq, double q, double gainDb) noexcept;
        static Biquad makeLowPass (double sr, double freq, double q) noexcept;
        static HeadShadow makeHeadShadow (double sr, double angleToEarRad) noexcept;
    };

    /** Stateful real-time spatial rendering engine owned by SessionMixer / AudioEngine.
        Holds preallocated 7.1.2 bed, virtual 7.1.4 binaural rigs, 5.1 QC meter bus, and speaker
        output buffers so rendering an arbitrary mix of bed tracks + up to 118 objects allocates
        zero heap memory. */
    class Engine
    {
    public:
        void prepare (double sampleRate, int maxBlockSize);
        void reset() noexcept;

        /** Clears internal bed and object accumulation rigs for a new audio block.
            When collect51Meter is true, also accumulates a dedicated BS.2051 System B 5.1 re-render
            for live BS.1770-5 loudness + dBTP metering. */
        void beginBlock (int numFrames, bool collect51Meter = false) noexcept;

        /** Adds a 10-channel 7.1.2 bed contribution into the internal bed bus (additive). */
        void addBed712 (const float* const* bed10, int numFrames, BinauralMode bm = BinauralMode::mid) noexcept;

        /** Pans and adds a mono or stereo source into the 7.1.2 bed over a fixed session-frame grid slice
            so automated renders are bit-identical across host buffer sizes. */
        void addTrackToBedStepped (const float* inL, const float* inR, bool isStereo,
                                   const SurroundPan& panStart, const SurroundPan& panEnd,
                                   int destOffset, int numFrames,
                                   int gridOffset, int gridLength,
                                   BinauralMode bm = BinauralMode::mid) noexcept;

        /** Pans and adds a mono or stereo source into the 7.1.2 bed (for bed-routed tracks). */
        void addTrackToBed (const float* inL, const float* inR, bool isStereo,
                            const SurroundPan& panStart, const SurroundPan& panEnd,
                            int numFrames, BinauralMode bm = BinauralMode::mid) noexcept;

        /** Renders a mono or stereo dynamic 3D object over a fixed session-frame grid slice so
            automated renders are bit-identical across host buffer sizes (zero heap allocations). */
        void addObjectStepped (const float* inL, const float* inR, bool isStereo,
                               const SurroundPan& panStart, const SurroundPan& panEnd,
                               SpatialMonitorMode monitorMode, BinauralMode bm,
                               int destOffset, int numFrames,
                               int gridOffset, int gridLength,
                               torq::uint32 trackId = 0) noexcept;

        /** Renders a mono or stereo dynamic 3D object directly into the monitor rig with smooth
            per-sample gain ramping across the block (zero audio-thread allocations). */
        void addObject (const float* inL, const float* inR, bool isStereo,
                        const SurroundPan& panStart, const SurroundPan& panEnd,
                        SpatialMonitorMode monitorMode, BinauralMode bm,
                        int numFrames, torq::uint32 trackId = 0) noexcept;

        /** Finalizes the block into `dest` (resized to at least spatialMonitorChannels(mode)). */
        void finishBlock (torq::AudioBuffer<float>& dest, SpatialMonitorMode monitorMode,
                          int numFrames, Telemetry* telemetry = nullptr) noexcept;

        /** Publishes post-master-fader/mute/polarity telemetry including 5.1 BS.1770-5 K-weighted
            400 ms momentary loudness and oversampled true peak (dBTP). */
        void publishTelemetry (const torq::AudioBuffer<float>& postMasterBuf,
                               SpatialMonitorMode monitorMode,
                               int numFrames,
                               Telemetry* telemetry,
                               int hardwareChannels,
                               float masterStaticGain = 1.0f,
                               const float* masterGainCurve = nullptr,
                               bool masterMuted = false,
                               bool masterInvertPolarity = false) noexcept;

    private:
        double sampleRate = 48000.0;
        int preparedBlockSize = 0;
        bool meter51Active = false;

        // Bed accumulation per binaural distance mode (0=off, 1=near, 2=mid, 3=far)
        std::array<torq::AudioBuffer<float>, 4> bedRigs;          // 10 ch each (7.1.2)
        // Virtual speaker accumulation per distance mode (12 ch for binaural, up to 16 ch for speakers)
        std::array<torq::AudioBuffer<float>, 4> speakerRigs;      // 16 ch each
        torq::AudioBuffer<float> dryBypassStereo;                 // 2 ch for BinauralMode::off
        torq::AudioBuffer<float> meter51Rig;                      // 6 ch BS.2051 System B 5.1 re-render for live QC

        BinauralProcessor binaural;
        Loudness::LiveMeter liveMeter51;
        Telemetry::Snapshot pendingTelemetry {};

        void recordObjectTelemetry (torq::uint32 trackId, const Vec3& pos, float size, float peak, bool isStereoRight) noexcept;

        static int modeSlot (BinauralMode bm) noexcept
        {
            switch (bm)
            {
                case BinauralMode::off:       return 0;
                case BinauralMode::nearField: return 1;
                case BinauralMode::mid:       return 2;
                case BinauralMode::farField:  return 3;
            }
            return 2;
        }
    };
}
