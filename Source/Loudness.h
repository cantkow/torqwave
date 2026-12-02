#pragma once

#include "AudioDocument.h"
#include "Surround.h"
#include <array>

/** Loudness as defined by ITU-R BS.1770-5 and EBU R128 (EBU Tech 3341 and 3342).

    Channels are K-weighted (a high shelf and a high-pass, matched across sample rates) and
    summed by power with BS.1770-5 Annex 3 weights: 1.41 (+1.5 dB) only for ear-level channels
    with 60 <= |azimuth| <= 120 deg and |elevation| < 30 deg (Ls/Rs in 5.1/5.1.4, Lss/Rss in
    7.1/7.1.2/7.1.4/9.1.6, and Lw/Rw in 9.1.6), 1.00 for front, rear (135 deg), and all height
    channels, and 0.0 for LFE. True peak oversamples to at least 192 kHz. */
namespace Loudness
{
    struct Result
    {
        double integrated = -HUGE_VAL;     // LUFS, gated (-70 LUFS absolute, max(-70, -10 LU) relative)
        double range = 0.0;                // LU (EBU Tech 3342)
        double maxMomentary = -HUGE_VAL;   // LUFS, 400 ms windows
        double maxShortTerm = -HUGE_VAL;   // LUFS, 3 s windows
        double truePeak = -HUGE_VAL;       // dBTP (>= 192 kHz oversampling)
        double samplePeak = -HUGE_VAL;     // dBFS
    };

    /** BS.1770-5 Annex 3 channel weight G_i for an explicit layout and 0-based channel index. */
    double channelWeight (Surround::Layout layout, int channel) noexcept;

    /** Minimum integer oversampling factor ensuring sampleRate * factor >= 192 kHz (at least 2x). */
    int truePeakOversampleFactor (double sampleRate) noexcept;

    /** Measures frames [start, end) of the snapshot. progress gets 0..1 and returns false to cancel. */
    std::optional<Result> measure (const AudioSnapshot&, torq::int64 start, torq::int64 end, double sampleRate,
                                   const std::function<bool (float)>& progress = {});

    /** Measures frames [start, end) of the snapshot with an explicit loudspeaker Layout. */
    std::optional<Result> measure (const AudioSnapshot&, torq::int64 start, torq::int64 end, double sampleRate,
                                   Surround::Layout layout, const std::function<bool (float)>& progress = {});

    /** For a buffer (tests), inferring default layout from channel count. */
    Result measure (const torq::AudioBuffer<float>&, double sampleRate);

    /** For a buffer (tests), with an explicit loudspeaker Layout (e.g. 5.1.4 vs 7.1.2). */
    Result measure (const torq::AudioBuffer<float>&, double sampleRate, Surround::Layout layout);

    /** The K-weighted power of frames [start, end) in steps of stepFrames (the last one may be
        shorter), summed over channels with BS.1770-5 weights: -0.691 + 10 log10 of a mean of
        these is loudness in LUFS. Outside the snapshot counts as silence. progress as above;
        nothing when cancelled. */
    std::optional<std::vector<double>> stepPowers (const AudioSnapshot&, torq::int64 start, torq::int64 end, double sampleRate,
                                                   int stepFrames, const std::function<bool (float)>& progress = {});

    /** "-23.0 LUFS", or "-inf" when there is nothing above the gate. */
    torq::String format (double value, const torq::String& unit);

    /** Real-time allocation-free BS.1770-5 momentary loudness (400 ms sliding window, K-weighted,
        channel-weighted, LFE excluded) and Annex 2 oversampled true-peak (dBTP) meter. */
    class LiveMeter
    {
    public:
        void prepare (double sampleRate, Surround::Layout layout) noexcept;
        void reset() noexcept;

        /** Processes `numFrames` from `channelData` (must have at least layoutChannels(layout) pointers).
            Strictly allocation-free for real-time audio-thread use. */
        void processBlock (const float* const* channelData, int numChannels, int numFrames) noexcept;

        /** Current 400 ms BS.1770-5 momentary loudness in LKFS (-100.0 when silent). */
        float getMomentaryLkfs() const noexcept     { return momentaryLkfs; }

        /** Peak oversampled true peak (dBTP) observed in the most recent block (-100.0 when silent). */
        float getBlockTruePeakDb() const noexcept   { return blockTruePeakDb; }

        /** Latched maximum oversampled true peak (dBTP) since prepare/reset (-100.0 when silent). */
        float getMaxTruePeakDb() const noexcept     { return maxTruePeakDb; }

        Surround::Layout getLayout() const noexcept { return layout; }

    private:
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1 = 0.0, z2 = 0.0;

            void reset() noexcept { z1 = z2 = 0.0; }
            double process (double x) noexcept
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        struct TruePeakFir
        {
            static constexpr int kTaps = 12;
            std::array<float, kTaps> history {};
            int writeIdx = 0;

            void reset() noexcept { history.fill (0.0f); writeIdx = 0; }
            float tick (float x, bool extraMidpoints) noexcept;
        };

        double sampleRate = 48000.0;
        Surround::Layout layout = Surround::Layout::fiveOne;
        int numChannels = Surround::fiveOneChannels;
        int stepLength = 4800; // 100 ms at 48 kHz
        bool sub48k = false;

        std::array<Biquad, Surround::maxPlayedChannels> shelfFilters {};
        std::array<Biquad, Surround::maxPlayedChannels> hpFilters {};
        std::array<double, Surround::maxPlayedChannels> weights {};
        std::array<TruePeakFir, Surround::maxPlayedChannels> tpDetectors {};

        std::array<double, 4> stepRing {};
        int ringPos = 0;
        int stepsFilled = 0;
        double currentStepSum = 0.0;
        int currentStepFill = 0;

        float momentaryLkfs = -100.0f;
        float blockTruePeakDb = -100.0f;
        float maxTruePeakDb = -100.0f;
    };
}
