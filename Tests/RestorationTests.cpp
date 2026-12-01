#include <torq/TorqHeader.h>
#include "../Source/Restoration.h"
#include "TestUtils.h"
#include "RestorationTests.h"

namespace
{
    using TestUtils::check;
    constexpr double rate = 48000.0;

    /** Two channels of sines (frequency, amplitude), seconds long. */
    AudioEdits::Snapshot tones (std::initializer_list<std::pair<double, float>> sines, double seconds)
    {
        torq::AudioBuffer<float> b (2, (int) (seconds * rate));

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            double v = 0.0;

            for (auto [f, a] : sines)
                v += a * std::sin (torq::MathConstants<double>::twoPi * f * i / rate);

            b.setSample (0, i, (float) v);
            b.setSample (1, i, (float) (0.5 * v));
        }

        return AudioEdits::fromBuffer (std::move (b));
    }

    torq::AudioBuffer<float> readAll (const AudioSnapshot& s)
    {
        torq::AudioBuffer<float> b (s.getNumChannels(), (int) s.getNumFrames());
        s.read (b, 0, 0, b.getNumSamples());
        return b;
    }

    /** A sine's amplitude in [from, from + n) of a channel, n holding whole cycles of it. */
    double amplitude (const torq::AudioBuffer<float>& b, int channel, double frequency, int from, int n)
    {
        double re = 0.0, im = 0.0;

        for (int i = from; i < from + n; ++i)
        {
            const auto w = torq::MathConstants<double>::twoPi * frequency * i / rate;
            re += b.getSample (channel, i) * std::cos (w);
            im += b.getSample (channel, i) * std::sin (w);
        }

        return 2.0 * std::sqrt (re * re + im * im) / n;
    }

    double db (double ratio)   { return 20.0 * std::log10 (torq::jmax (ratio, 1.0e-12)); }

    void testHum()
    {
        const auto source = tones ({ { 50.0, 0.3f }, { 150.0, 0.1f }, { 1000.0, 0.2f } }, 2.0);
        const auto before = readAll (*source);
        const auto out = Restoration::removeHum (*source, 0, source->getNumFrames(), rate, {});
        const auto after = readAll (*out);
        const auto second = (int) rate;

        const auto cut50 = db (amplitude (after, 0, 50.0, second, second) / amplitude (before, 0, 50.0, second, second));
        const auto cut150 = db (amplitude (after, 0, 150.0, second, second) / amplitude (before, 0, 150.0, second, second));
        const auto kept1k = db (amplitude (after, 0, 1000.0, second, second) / amplitude (before, 0, 1000.0, second, second));
        const auto right50 = db (amplitude (after, 1, 50.0, second, second) / amplitude (before, 1, 50.0, second, second));
        check (cut50 < -40.0 && cut150 < -40.0 && right50 < -40.0 && std::abs (kept1k) < 0.1,
               "hum: 50 Hz hum and its third harmonic drop by " + torq::String (torq::roundToInt (-cut50)) + " and " + torq::String (torq::roundToInt (-cut150))
                   + " dB on both channels, while a 1 kHz tone changes by " + torq::String (kept1k, 3) + " dB");

        const auto tenth = second / 10;   // five cycles of 50 Hz
        const auto opening = db (amplitude (after, 0, 50.0, 0, tenth) / amplitude (before, 0, 50.0, 0, tenth));
        check (opening < -20.0, "hum: gone from the file's first frames too (the first 0.1 s " + torq::String (torq::roundToInt (-opening)) + " dB down)");

        const auto part = Restoration::removeHum (*source, second / 2, second * 3 / 2, rate, {});
        const auto partAfter = readAll (*part);
        bool untouched = true;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < before.getNumSamples(); ++i)
                if (i < second / 2 || i >= second * 3 / 2)
                    untouched = untouched && torq::exactlyEqual (partAfter.getSample (ch, i), before.getSample (ch, i));

        const auto inside = db (amplitude (partAfter, 0, 50.0, second / 2 + tenth, second / 2) / amplitude (before, 0, 50.0, second / 2 + tenth, second / 2));
        check (untouched && inside < -40.0 && part->getNumFrames() == source->getNumFrames(),
               "hum: on a selection, the audio outside it is left bit for bit and the hum inside it is taken out (" + torq::String (torq::roundToInt (-inside)) + " dB)");

        Restoration::Hum sixty;
        sixty.frequency = 60.0;
        const auto both = tones ({ { 50.0, 0.3f }, { 60.0, 0.3f } }, 2.0);
        const auto bothBefore = readAll (*both);
        const auto bothAfter = readAll (*Restoration::removeHum (*both, 0, both->getNumFrames(), rate, sixty));
        const auto cut60 = db (amplitude (bothAfter, 0, 60.0, second, second) / amplitude (bothBefore, 0, 60.0, second, second));
        const auto kept50 = db (amplitude (bothAfter, 0, 50.0, second, second) / amplitude (bothBefore, 0, 50.0, second, second));
        check (cut60 < -40.0 && std::abs (kept50) < 0.5,
               "hum: at 60 Hz it takes 60 Hz out (" + torq::String (torq::roundToInt (-cut60)) + " dB) and leaves 50 Hz within " + torq::String (std::abs (kept50), 2) + " dB");

        Restoration::Hum high;
        high.frequency = 1000.0;
        Restoration::Hum low = {}, none = {}, sharp = {};
        low.frequency = 10.0;
        none.harmonics = 0;
        sharp.q = 300.0;
        check (Restoration::humFrequencies (high, 8000.0) == std::vector<double> { 1000.0, 2000.0, 3000.0 }
                   && Restoration::humFrequencies ({}, rate).size() == 8
                   && ! Restoration::isValid (low, rate) && ! Restoration::isValid (none, rate) && ! Restoration::isValid (sharp, rate)
                   && Restoration::removeHum (*source, 100, 100, rate, {}) == nullptr,
               "hum: harmonics stop below 0.45 of the sample rate; 10 Hz, no harmonics, a Q of 300 and an empty range are refused");
    }
}

namespace
{
    /** A 500 Hz sine at an amplitude, clipped at a level, 0.2 s on one channel; and the sine unclipped. */
    std::pair<AudioEdits::Snapshot, std::vector<float>> clippedSine (float amplitude, float clipAt, double frequency = 500.0)
    {
        torq::AudioBuffer<float> b (1, (int) (0.2 * rate));
        std::vector<float> truth ((size_t) b.getNumSamples());

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            truth[(size_t) i] = amplitude * (float) std::sin (torq::MathConstants<double>::twoPi * frequency * i / rate);
            b.setSample (0, i, torq::jlimit (-clipAt, clipAt, truth[(size_t) i]));
        }

        return { AudioEdits::fromBuffer (std::move (b)), truth };
    }

    void testDeclip()
    {
        Restoration::Declip plain;
        plain.keepPeak = false;
        const auto [clipped, truth] = clippedSine (1.5f, 1.0f);
        const auto before = readAll (*clipped);
        const auto result = Restoration::declip (*clipped, 0, clipped->getNumFrames(), rate, plain);
        const auto after = readAll (*result.audio);

        double errorBefore = 0.0, errorAfter = 0.0;
        bool untouched = true;
        int clippedSamples = 0;

        for (int i = 0; i < before.getNumSamples(); ++i)
        {
            const auto t = truth[(size_t) i];

            if (std::abs (before.getSample (0, i)) >= 1.0f)
            {
                ++clippedSamples;
                errorBefore += torq::square ((double) before.getSample (0, i) - t);
                errorAfter += torq::square ((double) after.getSample (0, i) - t);
            }
            else
            {
                untouched = untouched && torq::exactlyEqual (after.getSample (0, i), before.getSample (0, i));
            }
        }

        const auto rmsBefore = std::sqrt (errorBefore / clippedSamples), rmsAfter = std::sqrt (errorAfter / clippedSamples);
        const auto peak = after.getMagnitude (0, 0, after.getNumSamples());
        check (result.repaired >= 190 && result.tooLong == 0 && rmsAfter < rmsBefore / 4.0 && peak > 1.35f && peak < 1.65f && untouched,
               "declip: a 500 Hz sine at 1.5 clipped at 1.0 gets " + torq::String (result.repaired) + " peaks rebuilt, its peak back to "
                   + torq::String (peak, 3) + ", the clipped samples' error against the true sine down from " + torq::String (rmsBefore, 3)
                   + " to " + torq::String (rmsAfter, 3) + " RMS, and every sample that wasn't clipped left bit for bit");

        // Music, not one sine: a chord of four notes with three partials each over quiet noise,
        // struck every half second, turned up 4 dB over full scale and cut off there. The clipped
        // samples are rebuilt from the model of the sound round them, not a curve through the gap.
        {
            torq::AudioBuffer<float> chord (1, 96000);
            torq::Random random (11);

            for (int i = 0; i < chord.getNumSamples(); ++i)
            {
                const auto t = (i % 24000) / rate;
                auto v = 0.0;

                for (auto f : { 110.0, 164.8, 220.0, 277.2 })
                    for (int h = 1; h <= 3; ++h)
                        v += std::sin (torq::MathConstants<double>::twoPi * f * h * 1.0007 * t + f) / (h * h);

                chord.setSample (0, i, (float) (v * std::exp (-t * 4.0) * torq::jmin (1.0, t * 500.0) + 0.001 * (random.nextDouble() * 2.0 - 1.0)));
            }

            chord.applyGain (torq::Decibels::decibelsToGain (4.0f) / chord.getMagnitude (0, chord.getNumSamples()));
            auto cut = chord;
            int cutSamples = 0;

            for (int i = 0; i < cut.getNumSamples(); ++i)
                if (std::abs (cut.getSample (0, i)) > 1.0f)
                {
                    cut.setSample (0, i, cut.getSample (0, i) > 0.0f ? 1.0f : -1.0f);
                    ++cutSamples;
                }

            const auto rebuilt = Restoration::declip (*AudioEdits::fromBuffer (torq::AudioBuffer<float> (cut)), 0, cut.getNumSamples(), rate, plain);
            const auto out = rebuilt.audio != nullptr ? readAll (*rebuilt.audio) : cut;
            double wrongBefore = 0.0, wrongAfter = 0.0, all = 0.0;

            for (int i = 0; i < cut.getNumSamples(); ++i)
            {
                wrongBefore += torq::square ((double) cut.getSample (0, i) - chord.getSample (0, i));
                wrongAfter += torq::square ((double) out.getSample (0, i) - chord.getSample (0, i));
                all += torq::square ((double) chord.getSample (0, i));
            }

            const auto before = 10.0 * std::log10 (wrongBefore / all), after = 10.0 * std::log10 (wrongAfter / all);
            std::cout << "      declip, a chord cut off 4 dB over: " << cutSamples << " samples in " << rebuilt.repaired << " runs, from the true sound " << before << " dB clipped, " << after << " dB rebuilt" << std::endl;
            check (rebuilt.repaired > 0 && after < before - 12.0,
                   "declip: a struck chord (four notes, three partials each) turned up 4 dB over full scale and cut off there comes back over 12 dB "
                   "nearer the true sound than the clipped one was");
        }

        const auto kept = Restoration::declip (*clipped, 0, clipped->getNumFrames(), rate, {});
        const auto keptAudio = readAll (*kept.audio);
        const auto ratio = keptAudio.getSample (0, 10) / after.getSample (0, 10);
        check (std::abs (keptAudio.getMagnitude (0, 0, keptAudio.getNumSamples()) - 1.0f) < 1.0e-6f && std::abs (ratio * peak - 1.0f) < 1.0e-4f,
               "declip: keeping the peak scales the whole range by " + torq::String (ratio, 4) + ", so the rebuilt peaks reach the 1.0 the clipped ones had");

        const auto quieter = clippedSine (0.75f, 0.5f).first;
        check (Restoration::declip (*quieter, 0, quieter->getNumFrames(), rate, plain).repaired == result.repaired,
               "declip: clipping at half scale is found as clipping at full scale is, the level taken from the audio's own peak");

        int falseRuns = 0;

        for (auto f : { 100.0, 500.0, 3000.0 })
        {
            const auto clean = clippedSine (0.9f, 1.0f, f).first;
            falseRuns += Restoration::declip (*clean, 0, clean->getNumFrames(), rate, plain).repaired;
        }

        check (falseRuns == 0 && Restoration::declip (*clippedSine (0.9f, 1.0f).first, 0, 9600, rate, plain).audio == nullptr,
               "declip: unclipped sines at 100 Hz, 500 Hz and 3 kHz have no runs found, and nothing to rebuild gives no new audio");

        torq::AudioBuffer<float> square (1, 4800);

        for (int i = 0; i < square.getNumSamples(); ++i)
            square.setSample (0, i, (i / 1200) % 2 == 0 ? 0.8f : -0.8f);   // 25 ms flat stretches

        const auto flat = AudioEdits::fromBuffer (std::move (square));
        const auto long_ = Restoration::declip (*flat, 0, flat->getNumFrames(), rate, plain);
        check (long_.repaired == 0 && long_.tooLong == 4 && long_.audio == nullptr,
               "declip: flat stretches longer than 5 ms are counted and left alone");
    }
}

void runRestorationTests()
{
    testHum();
    testDeclip();
}
