#include "Loudness.h"
#include "SampleRateConverter.h"
#include <cmath>
#include <numeric>

namespace Loudness
{
namespace
{
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;

        double process (double x)
        {
            const auto y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    /** The two K-weighting stages for any rate, matching the BS.1770-5 48 kHz Table 1 & Table 2
        frequency response across sample rates (scaling Stage 2 numerator by a0_48 / a0_rate so
        the +0.043 dB passband normalization of Table 2 stays exact at 44.1 / 48 / 96 kHz). */
    std::pair<Biquad, Biquad> kWeighting (double rate)
    {
        const double sr = torq::jmax (8000.0, rate);
        Biquad shelf, highPass;

        {
            const auto f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
            const auto k = std::tan (torq::MathConstants<double>::pi * f0 / sr);
            const auto vh = std::pow (10.0, gainDb / 20.0);
            const auto vb = std::pow (vh, 0.4996667741545416);
            const auto a0 = 1.0 + k / q + k * k;
            shelf.b0 = (vh + vb * k / q + k * k) / a0;
            shelf.b1 = 2.0 * (k * k - vh) / a0;
            shelf.b2 = (vh - vb * k / q + k * k) / a0;
            shelf.a1 = 2.0 * (k * k - 1.0) / a0;
            shelf.a2 = (1.0 - k / q + k * k) / a0;
        }

        {
            const auto f0 = 38.13547087602444, q = 0.5003270373238773;
            const auto k = std::tan (torq::MathConstants<double>::pi * f0 / sr);
            const auto a0 = 1.0 + k / q + k * k;
            const auto k48 = std::tan (torq::MathConstants<double>::pi * f0 / 48000.0);
            const auto a0_48 = 1.0 + k48 / q + k48 * k48;
            const auto scale = a0_48 / a0;
            highPass.b0 =  1.0 * scale;
            highPass.b1 = -2.0 * scale;
            highPass.b2 =  1.0 * scale;
            highPass.a1 = 2.0 * (k * k - 1.0) / a0;
            highPass.a2 = (1.0 - k / q + k * k) / a0;
        }

        return { shelf, highPass };
    }

    double channelWeightForCount (int channel, int numChannels) noexcept
    {
        if (numChannels == 6)
            return channelWeight (Surround::Layout::fiveOne, channel);
        if (numChannels == 8)
            return channelWeight (Surround::Layout::sevenOne, channel);
        if (numChannels == 10)
            return channelWeight (Surround::Layout::sevenOneTwo, channel);
        if (numChannels == 12)
            return channelWeight (Surround::Layout::sevenOneFour, channel);
        if (numChannels == 16)
            return channelWeight (Surround::Layout::nineOneSix, channel);
        return 1.0;
    }

    double toLufs (double meanSquare)             { return meanSquare > 0.0 ? -0.691 + 10.0 * std::log10 (meanSquare) : -HUGE_VAL; }

    /** Accumulates K-weighted power in 100 ms steps; windows are sums of consecutive steps. */
    struct Meter
    {
        Meter (int channels, double rate, std::optional<Surround::Layout> explicitLayout = std::nullopt)
            : numChannels (channels), stepLength ((int) std::llround (rate / 10.0)), layout (explicitLayout)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                filters.push_back (kWeighting (rate));
                weights.push_back (layout.has_value() ? channelWeight (*layout, ch) : channelWeightForCount (ch, numChannels));
            }
        }

        void process (const torq::AudioBuffer<float>& buffer, int count)
        {
            for (int i = 0; i < count; ++i)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto w = weights[(size_t) ch];

                    if (w <= 0.0)
                        continue;

                    auto& [shelf, highPass] = filters[(size_t) ch];
                    const auto y = highPass.process (shelf.process ((double) buffer.getSample (ch, i)));
                    stepSum += w * y * y;
                }

                if (++stepFill == stepLength)
                {
                    steps.push_back (stepSum / stepLength);
                    stepSum = 0.0;
                    stepFill = 0;
                }
            }
        }

        /** Mean power of every window of n steps, one per step. */
        std::vector<double> windows (int n) const
        {
            std::vector<double> result;
            double sum = 0.0;

            for (size_t i = 0; i < steps.size(); ++i)
            {
                sum += steps[i];

                if (i >= (size_t) n)
                    sum -= steps[i - (size_t) n];

                if (i + 1 >= (size_t) n)
                    result.push_back (torq::jmax (0.0, sum) / n);
            }

            return result;
        }

        int numChannels;
        int stepLength;
        std::optional<Surround::Layout> layout;
        std::vector<std::pair<Biquad, Biquad>> filters;
        std::vector<double> weights;
        std::vector<double> steps;
        double stepSum = 0.0;
        int stepFill = 0;
    };

    void finish (const Meter& meter, Result& r)
    {
        // Integrated: 400 ms blocks every 100 ms, absolute gate (-70 LKFS), then relative gate
        // per BS.1770-5 Eq. (7): J_g = { j : l_j > Gamma_r AND l_j > -70.0 }.
        const auto blocks = meter.windows (4);
        auto gatedMean = [] (const std::vector<double>& powers, double gate)
        {
            double sum = 0.0;
            int n = 0;

            for (auto p : powers)
                if (toLufs (p) > gate)
                    sum += p, ++n;

            return n > 0 ? sum / n : 0.0;
        };

        for (auto p : blocks)
            r.maxMomentary = torq::jmax (r.maxMomentary, toLufs (p));

        const auto absolute = gatedMean (blocks, -70.0);

        if (absolute > 0.0)
            r.integrated = toLufs (gatedMean (blocks, torq::jmax (-70.0, toLufs (absolute) - 10.0)));

        // Loudness range: 3 s windows every 100 ms, absolute gate, relative gate at -20 LU,
        // then the spread between the 10th and 95th percentiles.
        const auto shortTerm = meter.windows (30);
        std::vector<double> levels;

        for (auto p : shortTerm)
        {
            r.maxShortTerm = torq::jmax (r.maxShortTerm, toLufs (p));

            if (toLufs (p) > -70.0)
                levels.push_back (p);
        }

        if (! levels.empty())
        {
            const auto gate = toLufs (std::accumulate (levels.begin(), levels.end(), 0.0) / (double) levels.size()) - 20.0;
            std::vector<double> kept;

            for (auto p : levels)
                if (toLufs (p) > gate)
                    kept.push_back (toLufs (p));

            std::sort (kept.begin(), kept.end());

            if (kept.size() > 1)
            {
                auto percentile = [&] (double q) { return kept[(size_t) std::llround (q * (double) (kept.size() - 1))]; };
                r.range = percentile (0.95) - percentile (0.10);
            }
        }
    }

    double peakDb (const torq::AudioBuffer<float>& b)
    {
        float peak = 0.0f;

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            peak = torq::jmax (peak, b.getMagnitude (ch, 0, b.getNumSamples()));

        return peak > 0.0f ? 20.0 * std::log10 ((double) peak) : -HUGE_VAL;
    }

    std::optional<Result> measureImpl (const AudioSnapshot& snapshot, torq::int64 start, torq::int64 end, double sampleRate,
                                       std::optional<Surround::Layout> explicitLayout,
                                       const std::function<bool (float)>& progress)
    {
        constexpr int chunk = 1 << 16;
        const auto channels = snapshot.getNumChannels();
        const auto total = torq::jmax ((torq::int64) 1, end - start);
        const int oversample = truePeakOversampleFactor (sampleRate);
        Meter meter (channels, sampleRate, explicitLayout);
        Result r;
        torq::AudioBuffer<float> buffer (channels, chunk), oversampled;

        // True peak is found chunk by chunk with some overlap, so the converter's filter has context.
        constexpr int context = 256;
        torq::AudioBuffer<float> withContext (channels, chunk + 2 * context);

        for (auto pos = start; pos < end; pos += chunk)
        {
            const auto count = (int) torq::jmin ((torq::int64) chunk, end - pos);
            snapshot.read (buffer, 0, pos, count);
            meter.process (buffer, count);

            const torq::AudioBuffer<float> read (buffer.getArrayOfWritePointers(), channels, count);
            r.samplePeak = torq::jmax (r.samplePeak, peakDb (read));

            // Context before and after comes from the file itself; outside the measured range it is
            // silence, as if the range were a file of its own.
            withContext.clear();
            const auto before = (int) torq::jmin ((torq::int64) context, pos - start);
            const auto after = (int) torq::jmin ((torq::int64) context, end - (pos + count));
            snapshot.read (withContext, context - before, pos - before, before + count + after);
            torq::AudioBuffer<float> span (withContext.getArrayOfWritePointers(), channels, 0, count + 2 * context);
            SampleRateConverter::convert (span, sampleRate, sampleRate * (double) oversample, oversampled);

            const int midStart = context * oversample;
            const int midLen = torq::jmin (count * oversample, torq::jmax (0, oversampled.getNumSamples() - midStart));
            if (midLen > 0)
            {
                torq::AudioBuffer<float> middle (oversampled.getArrayOfWritePointers(), channels, midStart, midLen);
                r.truePeak = torq::jmax (r.truePeak, peakDb (middle));
            }

            if (progress != nullptr && ! progress ((float) ((double) (pos + count - start) / (double) total)))
                return std::nullopt;
        }

        r.truePeak = torq::jmax (r.truePeak, r.samplePeak);
        finish (meter, r);
        return r;
    }

    // ITU-R BS.1770-5 Annex 2 reference 48-tap 4-phase interpolating FIR filter coefficients.
    constexpr float kBs1770Fir[4][12] = {
        {  0.0017089843750f,  0.0109863281250f, -0.0196533203125f,  0.0332031250000f,
          -0.0594482421875f,  0.1373291015625f,  0.9721679687500f, -0.1022949218750f,
           0.0476074218750f, -0.0266113281250f,  0.0148925781250f, -0.0083007812500f },
        { -0.0291748046875f,  0.0292968750000f, -0.0517578125000f,  0.0891113281250f,
          -0.1665039062500f,  0.4650878906250f,  0.7797851562500f, -0.2003173828125f,
           0.1015625000000f, -0.0582275390625f,  0.0330810546875f, -0.0189208984375f },
        { -0.0189208984375f,  0.0330810546875f, -0.0582275390625f,  0.1015625000000f,
          -0.2003173828125f,  0.7797851562500f,  0.4650878906250f, -0.1665039062500f,
           0.0891113281250f, -0.0517578125000f,  0.0292968750000f, -0.0291748046875f },
        { -0.0083007812500f,  0.0148925781250f, -0.0266113281250f,  0.0476074218750f,
          -0.1022949218750f,  0.9721679687500f,  0.1373291015625f, -0.0594482421875f,
           0.0332031250000f, -0.0196533203125f,  0.0109863281250f,  0.0017089843750f }
    };
}

double channelWeight (Surround::Layout layout, int channel) noexcept
{
    // ITU-R BS.1770-5 Annex 3 Tables 4 & 5:
    // - LFE: 0.0
    // - |el| < 30 deg AND 60 <= |az| <= 120 deg: 1.41 (+1.5 dB)
    // - All other channels (fronts, rear surrounds at +-135 deg, and ALL height channels): 1.00
    const auto& specs = Surround::layoutSpeakers (layout);
    if (! torq::isPositiveAndBelow (channel, (int) specs.size()))
        return 1.0;

    const auto& sp = specs[(size_t) channel];
    if (sp.isLfe)
        return 0.0;

    const float absAz = std::abs (sp.azDeg);
    const float absEl = std::abs (sp.elDeg);
    if (absEl < 30.0f && absAz >= 60.0f && absAz <= 120.0f)
        return 1.41;

    return 1.0;
}

int truePeakOversampleFactor (double sampleRate) noexcept
{
    const double sr = torq::jmax (1.0, sampleRate);
    // BS.1770-5 Annex 2 requires oversampled rate >= 192 kHz (5x @ 44.1 kHz, 4x @ 48 kHz, 2x @ 96 kHz).
    return torq::jmax (2, (int) std::ceil (192000.0 / sr));
}

std::optional<Result> measure (const AudioSnapshot& snapshot, torq::int64 start, torq::int64 end, double sampleRate,
                               const std::function<bool (float)>& progress)
{
    return measureImpl (snapshot, start, end, sampleRate, std::nullopt, progress);
}

std::optional<Result> measure (const AudioSnapshot& snapshot, torq::int64 start, torq::int64 end, double sampleRate,
                               Surround::Layout layout, const std::function<bool (float)>& progress)
{
    return measureImpl (snapshot, start, end, sampleRate, layout, progress);
}

std::optional<std::vector<double>> stepPowers (const AudioSnapshot& snapshot, torq::int64 start, torq::int64 end, double sampleRate,
                                               int stepFrames, const std::function<bool (float)>& progress)
{
    constexpr int chunk = 1 << 16;
    const auto channels = snapshot.getNumChannels();
    std::vector<std::pair<Biquad, Biquad>> filters;
    std::vector<double> powers;

    if (end <= start || stepFrames <= 0)
        return powers;

    for (int ch = 0; ch < channels; ++ch)
        filters.push_back (kWeighting (sampleRate));

    torq::AudioBuffer<float> buffer (channels, chunk);
    double sum = 0.0;
    int fill = 0;

    for (auto pos = start; pos < end; pos += chunk)
    {
        const auto count = (int) torq::jmin ((torq::int64) chunk, end - pos);
        snapshot.read (buffer, 0, pos, count);

        for (int i = 0; i < count; ++i)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto w = channelWeightForCount (ch, channels);

                if (w <= 0.0)
                    continue;

                auto& [shelf, highPass] = filters[(size_t) ch];
                const auto y = highPass.process (shelf.process ((double) buffer.getSample (ch, i)));
                sum += w * y * y;
            }

            if (++fill == stepFrames)
            {
                powers.push_back (sum / stepFrames);
                sum = 0.0;
                fill = 0;
            }
        }

        if (progress != nullptr && ! progress ((float) ((double) (pos + count - start) / (double) (end - start))))
            return std::nullopt;
    }

    if (fill > 0)
        powers.push_back (sum / fill);

    return powers;
}

Result measure (const torq::AudioBuffer<float>& buffer, double sampleRate)
{
    std::vector<AudioSnapshot::Segment> segments;
    const auto frames = (torq::int64) buffer.getNumSamples();

    if (frames > 0)
        segments.push_back ({ std::make_shared<const AudioBlock> (torq::AudioBuffer<float> (buffer)), 0, frames });

    const AudioSnapshot snapshot (buffer.getNumChannels(), std::move (segments));
    return *measure (snapshot, 0, frames, sampleRate);
}

Result measure (const torq::AudioBuffer<float>& buffer, double sampleRate, Surround::Layout layout)
{
    std::vector<AudioSnapshot::Segment> segments;
    const auto frames = (torq::int64) buffer.getNumSamples();

    if (frames > 0)
        segments.push_back ({ std::make_shared<const AudioBlock> (torq::AudioBuffer<float> (buffer)), 0, frames });

    const AudioSnapshot snapshot (buffer.getNumChannels(), std::move (segments));
    return *measure (snapshot, 0, frames, sampleRate, layout);
}

torq::String format (double value, const torq::String& unit)
{
    return std::isfinite (value) ? torq::String (value, 1) + " " + unit : "-inf " + unit;
}

//==============================================================================
float LiveMeter::TruePeakFir::tick (float x, bool extraMidpoints) noexcept
{
    history[(size_t) writeIdx] = x;
    writeIdx = (writeIdx + 1) % kTaps;

    float p[4] {};
    for (int phase = 0; phase < 4; ++phase)
    {
        float acc = 0.0f;
        int idx = writeIdx;
        for (int t = 0; t < kTaps; ++t)
        {
            acc += history[(size_t) idx] * kBs1770Fir[phase][t];
            if (++idx == kTaps)
                idx = 0;
        }
        p[phase] = acc;
    }

    float peak = torq::jmax (std::abs (x),
                             torq::jmax (torq::jmax (std::abs (p[0]), std::abs (p[1])),
                                         torq::jmax (std::abs (p[2]), std::abs (p[3]))));

    // At < 48 kHz (e.g. 44.1 kHz), check midpoints between the 4 phases using 4-point Catmull-Rom
    // interpolation to achieve effective 8x (>= 352.8 kHz > 192 kHz) peak detection.
    if (extraMidpoints)
    {
        const float m1 = 0.5625f * (p[0] + p[1]) - 0.0625f * (p[0] + p[2]);
        const float m2 = 0.5625f * (p[1] + p[2]) - 0.0625f * (p[0] + p[3]);
        const float m3 = 0.5625f * (p[2] + p[3]) - 0.0625f * (p[1] + p[3]);
        peak = torq::jmax (peak, torq::jmax (std::abs (m1), torq::jmax (std::abs (m2), std::abs (m3))));
    }

    return peak;
}

void LiveMeter::prepare (double sr, Surround::Layout targetLayout) noexcept
{
    sampleRate = torq::jmax (8000.0, sr);
    layout = targetLayout;
    numChannels = torq::jmin (Surround::maxPlayedChannels, Surround::layoutChannels (layout));
    stepLength = torq::jmax (1, (int) std::llround (sampleRate / 10.0));
    sub48k = sampleRate < 47999.0;

    const auto [shelf, hp] = kWeighting (sampleRate);
    for (int ch = 0; ch < Surround::maxPlayedChannels; ++ch)
    {
        shelfFilters[(size_t) ch] = { shelf.b0, shelf.b1, shelf.b2, shelf.a1, shelf.a2, 0.0, 0.0 };
        hpFilters[(size_t) ch]    = { hp.b0, hp.b1, hp.b2, hp.a1, hp.a2, 0.0, 0.0 };
        weights[(size_t) ch]      = ch < numChannels ? channelWeight (layout, ch) : 0.0;
        tpDetectors[(size_t) ch].reset();
    }

    reset();
}

void LiveMeter::reset() noexcept
{
    for (int ch = 0; ch < Surround::maxPlayedChannels; ++ch)
    {
        shelfFilters[(size_t) ch].reset();
        hpFilters[(size_t) ch].reset();
        tpDetectors[(size_t) ch].reset();
    }
    stepRing.fill (0.0);
    ringPos = 0;
    stepsFilled = 0;
    currentStepSum = 0.0;
    currentStepFill = 0;
    momentaryLkfs = -100.0f;
    blockTruePeakDb = -100.0f;
    maxTruePeakDb = -100.0f;
}

void LiveMeter::processBlock (const float* const* channelData, int channels, int numFrames) noexcept
{
    if (channelData == nullptr || numFrames <= 0)
        return;

    const int nCh = torq::jmin (channels, numChannels);
    float blockPeak = 0.0f;

    for (int i = 0; i < numFrames; ++i)
    {
        for (int ch = 0; ch < nCh; ++ch)
        {
            const float s = channelData[ch] != nullptr ? channelData[ch][i] : 0.0f;
            const float tp = tpDetectors[(size_t) ch].tick (s, sub48k);
            if (tp > blockPeak)
                blockPeak = tp;

            const double w = weights[(size_t) ch];
            if (w <= 0.0)
                continue;

            const double y = hpFilters[(size_t) ch].process (shelfFilters[(size_t) ch].process ((double) s));
            currentStepSum += w * y * y;
        }

        if (++currentStepFill == stepLength)
        {
            stepRing[(size_t) ringPos] = currentStepSum / (double) stepLength;
            ringPos = (ringPos + 1) & 3;
            if (stepsFilled < 4)
                ++stepsFilled;
            currentStepSum = 0.0;
            currentStepFill = 0;
        }
    }

    // Compute 400 ms sliding momentary loudness (exact 4 x 100 ms once >= 400 ms elapsed,
    // or sliding partial window during the initial 400 ms).
    double meanSq = 0.0;
    if (stepsFilled == 4)
    {
        meanSq = 0.25 * (stepRing[0] + stepRing[1] + stepRing[2] + stepRing[3]);
    }
    else
    {
        double totalEnergy = currentStepSum;
        int totalSamples = currentStepFill;
        for (int k = 0; k < stepsFilled; ++k)
        {
            totalEnergy += stepRing[(size_t) k] * (double) stepLength;
            totalSamples += stepLength;
        }
        meanSq = totalSamples > 0 ? totalEnergy / (double) totalSamples : 0.0;
    }

    momentaryLkfs = meanSq > 1.0e-12 ? (float) (-0.691 + 10.0 * std::log10 (meanSq)) : -100.0f;
    blockTruePeakDb = blockPeak > 1.0e-5f ? (float) (20.0 * std::log10 ((double) blockPeak)) : -100.0f;
    if (blockTruePeakDb > maxTruePeakDb)
        maxTruePeakDb = blockTruePeakDb;
}
}
