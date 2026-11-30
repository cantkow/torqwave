#include "TimeStretch.h"
#include "PhaseVocoder.h"
#include "SampleRateConverter.h"
#include <signalsmith-stretch.h>

namespace TimeStretch
{
namespace
{
    using Stretcher = signalsmith::stretch::SignalsmithStretch<float>;

    /** Every channel of the input with `pad` samples either side, carried on past each end as its
        image turned through the end sample (2 x[0] - x[i] before, likewise after): the waveform's
        slope carries on through the end, so the stretcher starts and ends inside sound that
        continues smoothly and the output keeps its level to its edges (a plain mirror turns the
        slope back, and the stretcher smears that kink into the audio kept). */
    torq::AudioBuffer<float> reflected (const torq::AudioBuffer<float>& input, int pad)
    {
        const auto length = input.getNumSamples();
        torq::AudioBuffer<float> padded (input.getNumChannels(), length + 2 * pad);

        for (int ch = 0; ch < input.getNumChannels(); ++ch)
        {
            const auto* in = input.getReadPointer (ch);
            auto* out = padded.getWritePointer (ch);
            std::copy (in, in + length, out + pad);

            for (int i = 1; i <= pad; ++i)
            {
                out[pad - i] = 2.0f * in[0] - in[torq::jmin (i, length - 1)];
                out[pad + length - 1 + i] = 2.0f * in[length - 1] - in[torq::jmax (length - 1 - i, 0)];
            }
        }

        return padded;
    }

    /** The input (ratio within shortest to longest) to round (length * ratio) samples, through a
        stretcher already set up for its pitch. As the library's exact(), but in pieces so progress
        hears how far it is and can stop it (an empty buffer then). */
    torq::AudioBuffer<float> run (Stretcher& stretcher, const torq::AudioBuffer<float>& input, double ratio,
                                  const std::function<bool (float)>& progress)
    {
        const auto channels = input.getNumChannels();
        const auto length = input.getNumSamples();
        const auto outLength = (int) std::llround ((double) length * ratio);
        torq::AudioBuffer<float> out (channels, outLength);
        out.clear();

        if (length == 0 || outLength == 0 || channels == 0)
            return out;

        // The library needs some input before its first output: a little more than its seek
        // length, reflected either side, cut away again afterwards.
        const auto playbackRate = 1.0f / (float) ratio;
        const auto pad = stretcher.outputSeekLength (playbackRate) + stretcher.blockSamples();
        const auto padded = reflected (input, pad);
        const auto inTotal = padded.getNumSamples();
        const auto outTotal = (int) std::llround ((double) inTotal * ratio);
        const auto rate = (float) inTotal / (float) outTotal;
        const auto seek = stretcher.outputSeekLength (rate);
        torq::AudioBuffer<float> whole (channels, outTotal);
        whole.clear();

        const auto inputsFrom = [&padded] (int offset)
        {
            std::vector<const float*> p;

            for (int ch = 0; ch < padded.getNumChannels(); ++ch)
                p.push_back (padded.getReadPointer (ch) + offset);

            return p;
        };

        const auto outputsFrom = [&whole] (int offset)
        {
            std::vector<float*> p;

            for (int ch = 0; ch < whole.getNumChannels(); ++ch)
                p.push_back (whole.getWritePointer (ch) + offset);

            return p;
        };

        stretcher.outputSeek (inputsFrom (0), seek);
        const auto outputEnd = outTotal - (int) ((float) seek / rate);
        const auto inputCount = inTotal - seek;

        // 8192 samples of output at a time (a sixth of a second at 48 kHz), so stopping is soon
        // heard; the input to each piece in proportion.
        const auto pieces = torq::jmax (1, outputEnd / 8192);

        for (int k = 0; k < pieces; ++k)
        {
            if (progress != nullptr && ! progress ((float) k / (float) pieces))
                return {};

            const auto inFrom = (int) ((torq::int64) inputCount * k / pieces), inTo = (int) ((torq::int64) inputCount * (k + 1) / pieces);
            const auto outFrom = (int) ((torq::int64) outputEnd * k / pieces), outTo = (int) ((torq::int64) outputEnd * (k + 1) / pieces);
            stretcher.process (inputsFrom (seek + inFrom), inTo - inFrom, outputsFrom (outFrom), outTo - outFrom);
        }

        stretcher.flush (outputsFrom (outputEnd), outTotal - outputEnd, rate);

        // The part that came from the input itself.
        const auto first = torq::jlimit (0, outTotal - outLength, (int) std::llround ((double) pad * ratio));

        for (int ch = 0; ch < channels; ++ch)
            out.copyFrom (ch, 0, whole, ch, first, outLength);

        return out;
    }

    void setUp (Stretcher& stretcher, int channels, double sampleRate)
    {
        stretcher.presetDefault (channels, (float) sampleRate);
    }
}

torq::AudioBuffer<float> stretch (const torq::AudioBuffer<float>& input, double ratio, double sampleRate,
                                  const std::function<bool (float)>& progress, Method method)
{
    ratio = torq::jlimit (shortest, longest, ratio);

    if (method == Method::torqwave)
        return PhaseVocoder::stretch (input, ratio, sampleRate, progress);

    Stretcher stretcher;
    setUp (stretcher, torq::jmax (1, input.getNumChannels()), sampleRate);
    return run (stretcher, input, ratio, progress);
}

torq::AudioBuffer<float> stretchAlong (const torq::AudioBuffer<float>& input, const std::vector<MapPoint>& map, double sampleRate,
                                       const std::function<bool (float)>& progress)
{
    const auto channels = input.getNumChannels();
    const auto length = input.getNumSamples();

    if (map.size() < 2 || channels == 0 || length == 0 || std::abs (map.front().in) > 0.0 || std::abs (map.front().out) > 0.0
        || std::abs (map.back().in - (double) length) > 0.5)
        return {};

    for (size_t i = 1; i < map.size(); ++i)
        if (map[i].in - map[i - 1].in <= 0.0 || map[i].out - map[i - 1].out <= 0.0)
            return {};

    // Each part of the map stretched on its own at its one ratio (which puts every moment where
    // it should be), from a quarter second of the audio either side of it so it carries on into
    // its neighbours, and the parts crossfaded over joinSeconds where they meet.
    const auto outLength = (int) std::llround (map.back().out);
    const auto context = (int) std::llround (0.25 * sampleRate);
    const auto half = torq::jmax (1, (int) std::llround (joinSeconds * sampleRate) / 2);
    const auto parts = map.size() - 1;
    torq::AudioBuffer<float> out (channels, outLength);
    out.clear();

    for (size_t i = 1; i < map.size(); ++i)
    {
        const auto& a = map[i - 1];
        const auto& b = map[i];
        const auto ratio = (b.out - a.out) / (b.in - a.in);
        const auto from = torq::jmax (0, (int) std::floor (a.in) - context);
        const auto to = torq::jmin (length, (int) std::ceil (b.in) + context);

        torq::AudioBuffer<float> piece (channels, to - from);

        for (int ch = 0; ch < channels; ++ch)
            piece.copyFrom (ch, 0, input, ch, from, to - from);

        const auto share = [&progress, i, parts] (float p)
        {
            return progress == nullptr || progress (((float) (i - 1) + p) / (float) parts);
        };

        Stretcher stretcher;
        setUp (stretcher, channels, sampleRate);
        const auto stretched = run (stretcher, piece, ratio, share);

        if (stretched.getNumSamples() == 0)
            return {};

        // Output o of this part is the piece's stretched sample at o - a.out + (a.in - from) * ratio.
        // It fades in over the joinSeconds before its own start and out over those before the next
        // part's, so whatever starts on a point of the map (most often an attack: a marker's, or a
        // beat's where the tempo changes) is heard whole from the part it starts.
        const auto outA = (int) std::llround (a.out), outB = (int) std::llround (b.out);
        const auto first = i > 1 ? outA - 2 * half : 0;
        const auto last = i < map.size() - 1 ? outB : outLength;
        const auto shift = (a.in - (double) from) * ratio - a.out;

        for (int o = torq::jmax (0, first); o < torq::jmin (outLength, last); ++o)
        {
            const auto at = (int) std::llround ((double) o + shift);

            if (! torq::isPositiveAndBelow (at, stretched.getNumSamples()))
                continue;

            auto weight = 1.0f;

            if (i > 1 && o < outA)
                weight *= (float) (o - first) / (float) (2 * half);

            if (i < map.size() - 1 && o >= outB - 2 * half)
                weight *= 1.0f - (float) (o - (outB - 2 * half)) / (float) (2 * half);

            for (int ch = 0; ch < channels; ++ch)
                out.addSample (ch, o, weight * stretched.getSample (ch, at));
        }
    }

    return out;
}

torq::AudioBuffer<float> shiftPitch (const torq::AudioBuffer<float>& input, double semitones, double sampleRate,
                                     const std::function<bool (float)>& progress, Method method)
{
    if (method == Method::torqwave)
    {
        // Longer by the pitch ratio, then played that much faster: higher by it, and as long as before.
        const auto ratio = std::pow (2.0, torq::jlimit (-widestShift, widestShift, semitones) / 12.0);
        const auto part = [&progress] (float from, float to)
        {
            return [&progress, from, to] (float p) { return progress == nullptr || progress (from + (to - from) * p); };
        };

        const auto stretched = PhaseVocoder::stretch (input, ratio, sampleRate, part (0.0f, 0.8f));
        torq::AudioBuffer<float> out;

        if (stretched.getNumSamples() == 0 && input.getNumSamples() > 0)
            return {};

        if (! SampleRateConverter::convert (stretched, sampleRate * ratio, sampleRate, out, part (0.8f, 1.0f)))
            return {};

        // The converter rounds its length up: exactly the input's length, as silence if short.
        out.setSize (out.getNumChannels(), input.getNumSamples(), true, true);
        return out;
    }

    Stretcher stretcher;
    setUp (stretcher, torq::jmax (1, input.getNumChannels()), sampleRate);
    stretcher.setTransposeSemitones ((float) torq::jlimit (-widestShift, widestShift, semitones));
    return run (stretcher, input, 1.0, progress);
}

namespace
{
    /** Where processed audio meets the audio either side of it: crossfaded over joinSeconds
        (or a quarter of the range when that is shorter), from the original into the processed
        at the start and back at the end, so the joins don't click. A join at the file's start
        or end needs none. */
    void blendJoins (torq::AudioBuffer<float>& processed, const torq::AudioBuffer<float>& original, bool atStart, bool atEnd, double rate)
    {
        const auto length = processed.getNumSamples(), originalLength = original.getNumSamples();
        const auto frames = torq::jmin ((int) std::llround (joinSeconds * rate), length / 4, originalLength / 4);

        if (frames <= 0)
            return;

        for (int ch = 0; ch < processed.getNumChannels(); ++ch)
        {
            auto* p = processed.getWritePointer (ch);
            const auto* o = original.getReadPointer (ch);

            for (int i = 0; i < frames; ++i)
            {
                const auto t = ((float) i + 0.5f) / (float) frames;

                if (! atStart)
                    p[i] = o[i] + (p[i] - o[i]) * t;

                if (! atEnd)
                {
                    auto& last = p[length - frames + i];
                    last = last + (o[originalLength - frames + i] - last) * t;
                }
            }
        }
    }
}

AudioDocument::Snapshot processRange (const AudioSnapshot& audio, torq::int64 start, torq::int64 end, double ratio, double rate,
                                      const std::function<torq::AudioBuffer<float> (const torq::AudioBuffer<float>&)>& process)
{
    constexpr double contextSeconds = 0.25;
    start = torq::jlimit ((torq::int64) 0, audio.getNumFrames(), start);
    end = torq::jlimit (start, audio.getNumFrames(), end);
    const auto context = (torq::int64) std::llround (contextSeconds * rate);
    const auto from = torq::jmax ((torq::int64) 0, start - context), to = torq::jmin (audio.getNumFrames(), end + context);

    if (end <= start || to - from > std::numeric_limits<int>::max())
        return nullptr;

    torq::AudioBuffer<float> wide (audio.getNumChannels(), (int) (to - from));
    audio.read (wide, 0, from, wide.getNumSamples());
    const auto worked = process (wide);

    if (worked.getNumSamples() == 0)
        return nullptr;

    const auto length = (int) (end - start);
    const auto first = torq::jlimit (0, worked.getNumSamples(), (int) std::llround ((double) (start - from) * ratio));
    const auto count = torq::jmin (worked.getNumSamples() - first, (int) std::llround ((double) length * ratio));
    torq::AudioBuffer<float> original (audio.getNumChannels(), length), processed (worked.getNumChannels(), count);

    for (int ch = 0; ch < wide.getNumChannels(); ++ch)
    {
        original.copyFrom (ch, 0, wide, ch, (int) (start - from), length);
        processed.copyFrom (ch, 0, worked, ch, first, count);
    }

    blendJoins (processed, original, start == 0, end == audio.getNumFrames(), rate);
    const auto frames = (torq::int64) processed.getNumSamples();
    AudioClip clip { processed.getNumChannels(), rate, { { std::make_shared<const AudioBlock> (std::move (processed)), 0, frames } } };
    return AudioEdits::replaceWithClip (audio, start, end, clip);
}

AudioDocument::Snapshot stretchRange (const AudioSnapshot& audio, torq::int64 start, torq::int64 end, double ratio, double rate,
                                      const std::function<bool (float)>& progress, Method method)
{
    ratio = torq::jlimit (shortest, longest, ratio);
    return processRange (audio, start, end, ratio, rate, [&] (const torq::AudioBuffer<float>& in) { return stretch (in, ratio, rate, progress, method); });
}

AudioDocument::Snapshot shiftRange (const AudioSnapshot& audio, torq::int64 start, torq::int64 end, double semitones, double rate,
                                    const std::function<bool (float)>& progress, Method method)
{
    return processRange (audio, start, end, 1.0, rate, [&] (const torq::AudioBuffer<float>& in) { return shiftPitch (in, semitones, rate, progress, method); });
}
}
