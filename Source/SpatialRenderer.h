#pragma once

#include "Session.h"
#include "Surround.h"
#include <array>
#include <atomic>
#include <vector>

/** Clean-room 3D object-based spatial renderer (VBAP + physically modeled binaural headphones)
    for Torqwave's 7.1.2 Bed + Dynamic 3D Object mixing mode.

    - Zero third-party SDKs, zero binary HRTF asset dependencies, 100% AGPL-3.0 C++20.
    - Audio-thread rendering is strictly allocation-free after prepare().
    - Constant-power 3D Vector Base Amplitude Panning across Stereo, 5.1, 7.1, 7.1.2, 7.1.4, and 9.1.6.
    - O(1) clean-room binaural headphone virtualization via a 12-channel 7.1.4 virtual speaker rig
      with Woodworth ITD, Brown-Duda spherical head shadowing, Blauert elevation pinna cues, and
      Off/Near/Mid/Far early-reflection studio room depth. */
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

    /** Computes constant-power 3D VBAP speaker gains for a point source at Cartesian (x, y, z)
        with divergence size in [0, 1] targeting the given SpatialMonitorMode.
        For SpatialMonitorMode::binaural, computes gains for the internal 12-ch 7.1.4 virtual rig.
        LFE channel (index 3 in multichannel layouts) is always 0.0f from VBAP. */
    std::array<float, maxOutputChannels> vbapGains (Vec3 pos, float size, SpatialMonitorMode mode) noexcept;

    /** Computes L and R 3D object positions for a stereo source with width in [0, 1]. */
    std::pair<Vec3, Vec3> stereoObjectPositions (const SurroundPan& pan) noexcept;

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
            float momentaryLufs = -70.0f;
            float truePeakDb = -100.0f;
            int activeChannels = 2;
        };

        void publish (const Snapshot& s) noexcept;
        Snapshot read() const noexcept;
        void clear() noexcept;

    private:
        std::array<Snapshot, 2> buffers {};
        std::atomic<int> activeIndex { 0 };
    };

    /** Clean-room physically modeled binaural processor transforming a 12-channel 7.1.4 virtual
        speaker rig (with optional dry stereo bypass for BinauralMode::off and 3 distance feeds
        for Near / Mid / Far) into stereo headphones. Allocation-free during process(). */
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
            static constexpr int kSize = 64;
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
            static constexpr int kBufSize = 4096;
            static constexpr int kMask = kBufSize - 1;
            std::array<float, kBufSize> bufL {}, bufR {};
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
        Holds preallocated 7.1.2 bed, virtual 7.1.4 binaural rigs, and speaker output buffers so
        rendering an arbitrary mix of bed tracks + up to 118 objects allocates zero heap memory. */
    class Engine
    {
    public:
        void prepare (double sampleRate, int maxBlockSize);
        void reset() noexcept;

        /** Clears internal bed and object accumulation rigs for a new audio block. */
        void beginBlock (int numFrames) noexcept;

        /** Adds a 10-channel 7.1.2 bed contribution into the internal bed bus (additive). */
        void addBed712 (const float* const* bed10, int numFrames, BinauralMode bm = BinauralMode::mid) noexcept;

        /** Pans and adds a mono or stereo source into the 7.1.2 bed (for bed-routed tracks). */
        void addTrackToBed (const float* inL, const float* inR, bool isStereo,
                            const SurroundPan& panStart, const SurroundPan& panEnd,
                            int numFrames, BinauralMode bm = BinauralMode::mid) noexcept;

        /** Renders a mono or stereo dynamic 3D object directly into the monitor rig with smooth
            per-sample gain ramping across the block (zero audio-thread allocations). */
        void addObject (const float* inL, const float* inR, bool isStereo,
                        const SurroundPan& panStart, const SurroundPan& panEnd,
                        SpatialMonitorMode monitorMode, BinauralMode bm,
                        int numFrames, torq::uint32 trackId = 0) noexcept;

        /** Finalizes the block into `dest` (resized to at least spatialMonitorChannels(mode)). */
        void finishBlock (torq::AudioBuffer<float>& dest, SpatialMonitorMode monitorMode,
                          int numFrames, Telemetry* telemetry = nullptr) noexcept;

    private:
        double sampleRate = 48000.0;
        int preparedBlockSize = 0;

        // Bed accumulation per binaural distance mode (0=off, 1=near, 2=mid, 3=far)
        std::array<torq::AudioBuffer<float>, 4> bedRigs;          // 10 ch each (7.1.2)
        // Virtual speaker accumulation per distance mode (12 ch for binaural, up to 16 ch for speakers)
        std::array<torq::AudioBuffer<float>, 4> speakerRigs;      // 16 ch each
        torq::AudioBuffer<float> dryBypassStereo;                 // 2 ch for BinauralMode::off

        BinauralProcessor binaural;
        Telemetry::Snapshot pendingTelemetry {};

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
