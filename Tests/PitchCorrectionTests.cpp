// Samples outside an edit are compared bit for bit on purpose.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include "../Source/PitchCorrection.h"
#include "../Source/AudioEdits.h"
#include "../Source/PitchEditor.h"
#include "../Source/Platform.h"
#include "../Source/Session.h"
#include "TestUtils.h"
#include "PitchCorrectionTests.h"

namespace
{
    using TestUtils::check;

    constexpr double rate = 48000.0;
    constexpr int second = (int) rate;

    /** A voice-like buzz: 30 harmonics falling 6 dB an octave, shaped by a formant at 800 Hz, at
        the pitch hz (i) gives for each frame, at about -12 dBFS peak; both channels alike. */
    AudioDocument::Snapshot buzz (int frames, const std::function<double (int)>& hz)
    {
        torq::AudioBuffer<float> b (2, frames);
        double phase = 0.0;

        for (int i = 0; i < frames; ++i)
        {
            const auto f0 = hz (i);
            double v = 0.0;

            for (int h = 1; h <= 30 && h * f0 < 0.45 * rate; ++h)
            {
                const auto formant = 1.0 / std::sqrt (1.0 + std::pow ((h * f0 - 800.0) / 300.0, 2.0));
                v += std::sin (h * phase) / h * (0.3 + formant);
            }

            b.setSample (0, i, (float) (0.12 * v));
            b.setSample (1, i, (float) (0.12 * v));
            phase += torq::MathConstants<double>::twoPi * f0 / rate;
        }

        return AudioEdits::fromBuffer (std::move (b));
    }

    double cents (double hz, double reference) { return 1200.0 * std::log2 (hz / reference); }

    /** The median pitch over [from, to) frames, from the detector; 0 if mostly without one. */
    double medianPitch (const AudioSnapshot& s, torq::int64 from, torq::int64 to)
    {
        const auto track = PitchCorrection::detect (s, from, to, rate);
        std::vector<float> voiced;

        for (auto hz : track.hz)
            if (hz > 0.0f)
                voiced.push_back (hz);

        if (voiced.size() * 2 < track.hz.size())
            return 0.0;

        std::nth_element (voiced.begin(), voiced.begin() + (long) voiced.size() / 2, voiced.end());
        return voiced[voiced.size() / 2];
    }

    double rms (const AudioSnapshot& s, torq::int64 from, torq::int64 to)
    {
        torq::AudioBuffer<float> b (1, (int) (to - from));
        s.read (b, 0, from, b.getNumSamples());
        return b.getRMSLevel (0, 0, b.getNumSamples());
    }

    void testDetect()
    {
        torq::StringArray seen;
        auto worst = 0.0;

        for (auto hz : { 98.0, 220.0, 440.5, 830.0 })
        {
            const auto s = buzz (second, [hz] (int) { return hz; });
            const auto found = medianPitch (*s, 0, second);
            worst = torq::jmax (worst, found > 0.0 ? std::abs (cents (found, hz)) : 1200.0);
            seen.add (torq::String (hz, 1) + " as " + torq::String (found, 2));
        }

        // Noise and silence: no pitch.
        torq::AudioBuffer<float> noise (1, second);
        torq::Random random (4);

        for (int i = 0; i < second; ++i)
            noise.setSample (0, i, 0.2f * (2.0f * random.nextFloat() - 1.0f));

        const auto noisy = AudioEdits::fromBuffer (std::move (noise));
        const auto noiseTrack = PitchCorrection::detect (*noisy, 0, second, rate);
        const auto voicedInNoise = std::count_if (noiseTrack.hz.begin(), noiseTrack.hz.end(), [] (float h) { return h > 0.0f; });
        torq::AudioBuffer<float> quiet (1, second);
        quiet.clear();
        const auto silent = PitchCorrection::detect (*AudioEdits::fromBuffer (std::move (quiet)), 0, second, rate);
        const auto voicedInSilence = std::count_if (silent.hz.begin(), silent.hz.end(), [] (float h) { return h > 0.0f; });

        check (worst < 1.0 && voicedInNoise * 20 < (long) noiseTrack.hz.size() && voicedInSilence == 0 && noiseTrack.hz.size() == 200,
               "pitch correction: the pitch of a buzz is found within 1 cent (" + seen.joinIntoString (", ") + " Hz; worst "
                   + torq::String (worst, 2) + " cents); white noise has a pitch in " + torq::String ((int) voicedInNoise) + " of "
                   + torq::String ((int) noiseTrack.hz.size()) + " frames, silence in none");
    }

    void testScales()
    {
        // 228 Hz: 38 cents below A#3 (233.08 Hz), 62 above A3 (220). Chromatic, it goes to A#; in C
        // major, with no A#, to A; at half strength, half way to A#.
        const auto in = buzz (2 * second, [] (int) { return 228.0; });
        const auto run = [&] (PitchCorrection::Settings s)
        {
            const auto out = PitchCorrection::correct (*in, 0, 2 * second, rate, s);
            return out != nullptr ? medianPitch (*out, second / 2, 3 * second / 2) : 0.0;
        };

        PitchCorrection::Settings chromatic;
        PitchCorrection::Settings major;
        major.scale = PitchCorrection::Scale::major;
        PitchCorrection::Settings half;
        half.strengthPercent = 50.0f;
        const auto aSharp = 440.0 * std::pow (2.0, 1.0 / 12.0) / 2.0;
        const auto toChromatic = cents (run (chromatic), aSharp), toMajor = cents (run (major), 220.0);
        const auto halfWay = cents (run (half), 228.0), wanted = 0.5 * cents (aSharp, 228.0);
        const auto out = PitchCorrection::correct (*in, 0, 2 * second, rate, chromatic);
        const auto levelChange = out != nullptr ? torq::Decibels::gainToDecibels (rms (*out, second / 2, 3 * second / 2) / rms (*in, second / 2, 3 * second / 2)) : 99.0f;

        check (std::abs (toChromatic) < 3.0 && std::abs (toMajor) < 3.0 && std::abs (halfWay - wanted) < 3.0 && std::abs (levelChange) < 0.5,
               "pitch correction: a voice at 228 Hz goes to A#3 in the chromatic scale (" + torq::String (toChromatic, 2) + " cents off), to A3 in "
               "C major (" + torq::String (toMajor, 2) + " cents off), half way at half strength (" + torq::String (halfWay, 1) + " cents for "
                   + torq::String (wanted, 1) + "), its level kept (" + torq::String (levelChange, 2) + " dB)");
    }

    void testGlideAndSpeed()
    {
        // A glide from 200 to 260 Hz over 3 s, corrected at once: every moment on a note (all but
        // the moments a note changes).
        const auto glideIn = buzz (3 * second, [] (int i) { return 200.0 * std::pow (260.0 / 200.0, (double) i / (3.0 * rate)); });
        PitchCorrection::Settings now;
        now.speedMs = 0.0f;
        const auto glideOut = PitchCorrection::correct (*glideIn, 0, 3 * second, rate, now);
        auto onNote = 0, voiced = 0;

        if (glideOut != nullptr)
            for (auto hz : PitchCorrection::detect (*glideOut, second / 10, 3 * second - second / 10, rate).hz)
                if (hz > 0.0f)
                {
                    ++voiced;
                    const auto note = 69.0 + 12.0 * std::log2 (hz / 440.0);
                    onNote += std::abs (note - std::round (note)) < 0.05 ? 1 : 0;
                }

        // Slowly (200 ms): a note at 228 Hz is still near where it was 30 ms in, and on A# by 1.5 s.
        const auto in = buzz (2 * second, [] (int) { return 228.0; });
        PitchCorrection::Settings slow;
        slow.speedMs = 200.0f;
        const auto out = PitchCorrection::correct (*in, 0, 2 * second, rate, slow);
        const auto aSharp = 440.0 * std::pow (2.0, 1.0 / 12.0) / 2.0;
        const auto early = out != nullptr ? cents (medianPitch (*out, (int) (0.02 * rate), (int) (0.04 * rate)), 228.0) : 99.0;
        const auto late = out != nullptr ? cents (medianPitch (*out, (int) (1.4 * rate), (int) (1.6 * rate)), aSharp) : 99.0;

        check (voiced > 400 && onNote * 100 >= voiced * 95 && std::abs (early) < 10.0 && std::abs (late) < 3.0,
               "pitch correction: a glide from 200 to 260 Hz corrected at once is within 5 cents of a note in " + torq::String (onNote) + " of "
                   + torq::String (voiced) + " frames; corrected over 200 ms, a note 38 cents flat is " + torq::String (early, 1)
                   + " cents from where it was 30 ms in and " + torq::String (late, 2) + " cents from A# by 1.5 s");
    }

    void testKeptAndRange()
    {
        // In tune: kept in tune. Noise (no pitch): passes as it was, to float rounding.
        const auto tuned = buzz (2 * second, [] (int) { return 220.0; });
        const auto tunedOut = PitchCorrection::correct (*tuned, 0, 2 * second, rate, {});
        const auto stays = tunedOut != nullptr ? cents (medianPitch (*tunedOut, second / 2, 3 * second / 2), 220.0) : 99.0;

        torq::AudioBuffer<float> noise (2, second);
        torq::Random random (9);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < second; ++i)
                noise.setSample (ch, i, 0.2f * (2.0f * random.nextFloat() - 1.0f));

        const auto noisy = AudioEdits::fromBuffer (torq::AudioBuffer<float> (noise));
        const auto noiseOut = PitchCorrection::correct (*noisy, 0, second, rate, {});
        auto largest = noiseOut != nullptr ? 0.0f : 1.0f;

        if (noiseOut != nullptr)
        {
            torq::AudioBuffer<float> b (2, second);
            noiseOut->read (b, 0, 0, second);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < second; ++i)
                    largest = torq::jmax (largest, std::abs (b.getSample (ch, i) - noise.getSample (ch, i)));
        }

        // A range: the audio outside it bit for bit, and the pitch in it moved.
        const auto in = buzz (3 * second, [] (int) { return 228.0; });
        const torq::int64 start = second, end = 2 * second;
        const auto out = PitchCorrection::correct (*in, start, end, rate, {});
        auto outsideSame = out != nullptr;

        if (out != nullptr)
        {
            torq::AudioBuffer<float> a (2, 3 * second), b (2, 3 * second);
            in->read (a, 0, 0, a.getNumSamples());
            out->read (b, 0, 0, b.getNumSamples());

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 3 * second; ++i)
                    if (i < start || i >= end)
                        outsideSame = outsideSame && a.getSample (ch, i) == b.getSample (ch, i);
        }

        const auto aSharp = 440.0 * std::pow (2.0, 1.0 / 12.0) / 2.0;
        const auto inside = out != nullptr ? cents (medianPitch (*out, start + second / 4, end - second / 4), aSharp) : 99.0;
        int calls = 0;
        const auto stopped = PitchCorrection::correct (*in, 0, 3 * second, rate, {}, [&] (float) { return ++calls < 2; });
        PitchCorrection::Settings badKey, badSpeed, badStrength;
        badKey.key = 12;
        badSpeed.speedMs = 501.0f;
        badStrength.strengthPercent = -1.0f;

        check (std::abs (stays) < 1.0 && largest < 1.0e-6f && outsideSame && std::abs (inside) < 3.0 && stopped == nullptr && calls == 2
                   && PitchCorrection::correct (*in, 10, 10, rate, {}) == nullptr && ! PitchCorrection::isValid (badKey)
                   && ! PitchCorrection::isValid (badSpeed) && ! PitchCorrection::isValid (badStrength),
               "pitch correction: a voice in tune stays in tune (" + torq::String (stays, 2) + " cents), noise passes as it was (within "
                   + torq::String (largest, 8) + "), a range moves the pitch in it (" + torq::String (inside, 2) + " cents from A#) and leaves "
                   "the audio outside it bit for bit; an empty range and settings out of range are refused, and it can be stopped");
    }
}

namespace
{
    /** A melody: A3, B3 with a vibrato of 30 cents at 5 Hz, C4, each 0.5 s and joined; 0.2 s of
        silence; then 228 Hz for 0.5 s. */
    double melody (int i)
    {
        const auto t = i / rate;

        if (t < 0.5)  return 220.0;
        if (t < 1.0)  return 246.94 * std::pow (2.0, 0.3 / 12.0 * std::sin (torq::MathConstants<double>::twoPi * 5.0 * t));
        if (t < 1.5)  return 261.63;
        if (t < 1.7)  return 0.0;
        return 228.0;
    }

    AudioDocument::Snapshot melodySnapshot()
    {
        const auto all = buzz ((int) (2.2 * rate), [] (int i) { const auto hz = melody (i); return hz > 0.0 ? hz : 100.0; });
        torq::AudioBuffer<float> b (2, (int) all->getNumFrames());
        all->read (b, 0, 0, b.getNumSamples());
        b.clear ((int) (1.5 * rate), (int) (0.2 * rate));
        return AudioEdits::fromBuffer (std::move (b));
    }

    void testNotes()
    {
        const auto in = melodySnapshot();
        const auto length = in->getNumFrames();
        const auto track = PitchCorrection::analyse (*in, 0, length, rate);
        const auto notes = PitchCorrection::findNotes (track);
        torq::StringArray seen;
        const double wanted[] { 57.0, 59.0, 60.0, 69.0 + 12.0 * std::log2 (228.0 / 440.0) };
        auto right = notes.size() == 4;

        for (size_t k = 0; k < notes.size(); ++k)
        {
            seen.add (torq::String (notes[k].pitch, 2) + " from " + torq::String ((double) (track.first + (torq::int64) notes[k].first * track.hop) / rate, 2) + " s");
            right = right && k < 4 && std::abs (notes[k].pitch - wanted[k]) < (k == 1 ? 0.15 : 0.05);
        }

        check (right, "pitch correction by hand: a melody of A3, B3 with vibrato, C4, a pause and a note at 228 Hz is found as four notes, "
                      "within 5 cents of each (15 for the one with vibrato, whose median over its 2.5 swings isn't its centre: "
                          + seen.joinIntoString ("; ") + ")");

        if (notes.size() != 4)
            return;

        // B3 moved up a semitone and the last note snapped to its nearest (A#3): those move, the others stay.
        auto moved = PitchCorrection::snapped (notes);
        moved[0].shiftCents = moved[2].shiftCents = 0.0;
        moved[1].shiftCents = 100.0;
        const auto out = PitchCorrection::moveNotes (*in, 0, length, rate, track, moved);
        const auto pitchOf = [&] (const AudioSnapshot& s, double from, double to) { return medianPitch (s, (torq::int64) (from * rate), (torq::int64) (to * rate)); };
        const auto aSharp = 440.0 * std::pow (2.0, 1.0 / 12.0) / 2.0;

        if (out == nullptr)
        {
            check (false, "pitch correction by hand: notes are moved");
            return;
        }

        const auto first = cents (pitchOf (*out, 0.1, 0.4), 220.0), raised = cents (pitchOf (*out, 0.6, 0.9), pitchOf (*in, 0.6, 0.9)) - 100.0;
        const auto third = cents (pitchOf (*out, 1.1, 1.4), 261.63), last = cents (pitchOf (*out, 1.8, 2.1), aSharp);
        const auto snapCents = moved[3].shiftCents, snapWanted = cents (aSharp, 228.0);

        check (std::abs (first) < 1.0 && std::abs (raised) < 1.0 && std::abs (third) < 1.0 && std::abs (last) < 1.0 && std::abs (snapCents - snapWanted) < 1.0,
               "pitch correction by hand: B3 (with vibrato) moved up a semitone sounds a semitone higher (" + torq::String (raised, 2) + " cents off), the "
               "note at 228 Hz snapped to the nearest semitone moves " + torq::String (snapCents, 1) + " cents to A#3 (" + torq::String (last, 2)
                   + " cents off), and the notes left alone stay (" + torq::String (first, 2) + " and " + torq::String (third, 2) + " cents)");

        // Shifts ease from note to note; a track that doesn't reach the range is refused; nothing
        // moved, a note sounds as it was.
        const auto shifts = PitchCorrection::shiftsFor (track, moved);
        auto eased = true;

        for (size_t f = 1; f < shifts.size(); ++f)
            if (track.hz[f] > 0.0f && track.hz[f - 1] > 0.0f)
                eased = eased && std::abs (shifts[f] - shifts[f - 1]) <= 100.0 / 5.0 + 1.0e-9;

        const auto still = PitchCorrection::moveNotes (*in, 0, length, rate, track, notes);
        const auto stillPitch = still != nullptr ? cents (pitchOf (*still, 1.1, 1.4), 261.63) : 99.0;
        const auto shortTrack = PitchCorrection::analyse (*in, 0, length / 2, rate);

        check (eased && std::abs (stillPitch) < 1.0 && PitchCorrection::moveNotes (*in, 0, length, rate, shortTrack, moved) == nullptr
                   && PitchCorrection::moveNotes (*in, 10, 10, rate, track, moved) == nullptr,
               "pitch correction by hand: from one note to the next the shift changes by at most a fifth of the step a frame (over 25 ms); "
               "with nothing moved a note stays (" + torq::String (stillPitch, 2) + " cents); a pitch track that doesn't reach the range, "
               "and an empty range, are refused");

        // 30 s of audio is analysed quickly enough to wait for in the panel.
        const auto longOne = buzz (30 * second, [] (int) { return 196.0; });
        const auto began = torq::Time::getMillisecondCounterHiRes();
        const auto longTrack = PitchCorrection::analyse (*longOne, 0, 30 * second, rate);
        const auto longNotes = PitchCorrection::findNotes (longTrack);
        const auto took = (torq::Time::getMillisecondCounterHiRes() - began) / 1000.0;
        const auto budget = std::getenv ("CI") != nullptr ? 8.0 : 3.0;
        check (took < budget && longNotes.size() == 1,
               "pitch correction by hand: 30 s of a held note is analysed and found as one note in " + torq::String (took, 2) + " s");
    }
}

namespace
{
    torq::MouseEvent mouseAt (torq::Component& c, torq::Point<float> at, torq::Point<float> down, torq::ModifierKeys mods = {}, int clicks = 1)
    {
        const auto now = torq::Time::getCurrentTime();
        return { torq::Desktop::getInstance().getMainMouseSource(), at, mods, torq::MouseInputSource::defaultPressure,
                 torq::MouseInputSource::defaultOrientation, torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                 torq::MouseInputSource::defaultTiltY, &c, &c, now, down, now, clicks, at != down };
    }

    void testPitchEditor()
    {
        const auto audio = melodySnapshot();
        torq::uint32 version = 7;
        std::vector<PitchCorrection::Note> handed;
        PitchEditor editor;
        editor.setSize (900, 320);
        editor.readSource = [&] { return std::optional<PitchEditor::Source> ({ audio, 0, audio->getNumFrames(), rate, 7 }); };
        editor.readVersion = [&] { return version; };
        editor.apply = [&] (const PitchEditor::Source&, const PitchCorrection::Track&, const std::vector<PitchCorrection::Note>& notes) { handed = notes; };
        editor.analyse();
        const auto found = editor.getNotes().size();

        const auto drag = [&] (int note, float dy, torq::ModifierKeys mods)
        {
            const auto from = editor.centreOf (note);
            editor.mouseDown (mouseAt (editor, from, from, mods));
            editor.mouseDrag (mouseAt (editor, from.translated (0.0f, dy), from, mods));
            editor.mouseUp (mouseAt (editor, from.translated (0.0f, dy), from, mods));
            return editor.getNotes()[(size_t) note];
        };

        // Up about one and a half semitones' worth: to a whole semitone; with Option, by cents.
        const auto rowHeight = found == 4 ? (editor.centreOf (0).y - editor.centreOf (2).y) / (float) (editor.getNotes()[2].pitch - editor.getNotes()[0].pitch) : 1.0f;
        const auto whole = found == 4 ? drag (1, -1.4f * rowHeight, {}) : PitchCorrection::Note {};
        const auto landed = whole.pitch + whole.shiftCents / 100.0;
        const auto free = found == 4 ? drag (0, -0.37f * rowHeight, torq::ModifierKeys::altModifier) : PitchCorrection::Note {};

        // Double-clicking the last note snaps it to the nearest semitone.
        if (found == 4)
            editor.mouseDoubleClick (mouseAt (editor, editor.centreOf (3), editor.centreOf (3), {}, 2));

        const auto snappedLast = found == 4 ? editor.getNotes()[3].shiftCents : 0.0;

        // Apply hands the notes over; once the audio has changed, it asks for a new analysis instead.
        for (auto* child : editor.getChildren())
            if (auto* b = dynamic_cast<torq::TextButton*> (child); b != nullptr && b->getButtonText() == "Apply")
                b->onClick();

        const auto handedOver = handed.size() == found && found == 4 && torq::exactlyEqual (handed[1].shiftCents, whole.shiftCents);
        handed.clear();
        version = 8;

        for (auto* child : editor.getChildren())
            if (auto* b = dynamic_cast<torq::TextButton*> (child); b != nullptr && b->getButtonText() == "Apply")
                b->onClick();

        const auto refusedStale = handed.empty() && editor.getNotes().empty() && editor.getStatus().contains ("Analyse again");

        check (found == 4 && std::abs (landed - std::round (landed)) < 1.0e-9 && whole.shiftCents > 50.0 && whole.shiftCents < 250.0
                   && std::abs (free.shiftCents - 37.0) < 3.0 && std::abs (snappedLast - cents (440.0 * std::pow (2.0, 1.0 / 12.0) / 2.0, 228.0)) < 1.0
                   && handedOver && refusedStale,
               "pitch editor: analysed, a melody shows its four notes; dragging a note lands it on a whole semitone ("
                   + torq::String (whole.shiftCents, 1) + " cents), with Option it moves by cents (" + torq::String (free.shiftCents, 1)
                   + " for 0.37 of a semitone's height), double-clicking snaps one (" + torq::String (snappedLast, 1) + " cents); Apply hands "
                   "the notes over, and once the audio has changed asks for a new analysis instead");
    }
}

namespace
{
    void testSplitAndJoin()
    {
        const auto in = melodySnapshot();
        const auto length = in->getNumFrames();
        const auto track = PitchCorrection::analyse (*in, 0, length, rate);
        const auto notes = PitchCorrection::findNotes (track);

        if (notes.size() != 4)
        {
            check (false, "pitch editing, splitting and joining: the melody's four notes are found");
            return;
        }

        // B3 (with vibrato) cut in the middle: two notes, each with its own frames' pitch and B3's shift.
        auto shifted = notes;
        shifted[1].shiftCents = 30.0;
        const auto b3 = shifted[1];
        const auto middle = (b3.first + b3.end) / 2;
        const auto split = PitchCorrection::splitNote (track, shifted, 1, middle);
        const auto halvesRight = split.size() == 5 && split[1].first == b3.first && split[1].end == middle && split[2].first == middle
                                 && split[2].end == b3.end && torq::exactlyEqual (split[1].shiftCents, 30.0) && torq::exactlyEqual (split[2].shiftCents, 30.0)
                                 && torq::exactlyEqual (split[1].pitch, PitchCorrection::pitchOf (track, b3.first, middle))
                                 && std::abs (split[1].pitch - 59.0) < 0.3 && std::abs (split[2].pitch - 59.0) < 0.3;
        const auto nearEnd = PitchCorrection::splitNote (track, shifted, 1, b3.first + 1).size() == 4
                             && PitchCorrection::splitNote (track, shifted, 1, b3.end - 1).size() == 4
                             && PitchCorrection::splitNote (track, shifted, 1, b3.first + PitchCorrection::shortestNote).size() == 5;

        // Joined again: B3 as it was found, pitch and all, with the shift of the longer half.
        auto unequal = split;
        unequal[2].shiftCents = 80.0;
        const auto rejoined = PitchCorrection::joinNotes (track, split, 1);
        const auto longerWins = PitchCorrection::joinNotes (track, unequal, 1)[1].shiftCents;
        const auto backAsFound = rejoined.size() == 4 && rejoined[1].first == b3.first && rejoined[1].end == b3.end
                                 && torq::exactlyEqual (rejoined[1].pitch, notes[1].pitch) && torq::exactlyEqual (rejoined[1].shiftCents, 30.0);
        const auto halfLength = [&] (const PitchCorrection::Note& n) { return n.end - n.first; };
        const auto wantShift = halfLength (unequal[2]) > halfLength (unequal[1]) ? 80.0 : 30.0;

        // Notes with a pause between them don't join.
        auto apart = -1;

        for (int k = 0; k + 1 < (int) notes.size(); ++k)
            if (notes[(size_t) k].end < notes[(size_t) k + 1].first)
                apart = k;

        const auto refused = apart >= 0 && ! PitchCorrection::canJoin (notes, apart) && PitchCorrection::joinNotes (track, notes, apart).size() == 4
                             && ! PitchCorrection::canJoin (notes, 3) && ! PitchCorrection::canJoin (notes, -1);

        check (halvesRight && nearEnd && backAsFound && torq::exactlyEqual (longerWins, wantShift) && refused,
               "pitch editing, splitting and joining: B3 (with vibrato) split in the middle is two notes, each with its own frames' pitch ("
                   + torq::String (split.size() == 5 ? split[1].pitch : 0.0, 2) + " and " + torq::String (split.size() == 5 ? split[2].pitch : 0.0, 2)
                   + ") and the note's shift; not within 10 ms of an end; joined again it is the note as found, with the longer half's shift; "
                   "notes with a pause between them don't join");

        // The second half moved up a semitone, the first left: only the second half sounds higher.
        if (split.size() != 5)
            return;

        auto moved = split;

        for (auto& n : moved)
            n.shiftCents = 0.0;

        moved[2].shiftCents = 100.0;
        const auto out = PitchCorrection::moveNotes (*in, 0, length, rate, track, moved);
        const auto secondsOf = [&] (int frame) { return (double) (track.first + (torq::int64) frame * track.hop) / rate; };
        const auto pitchOver = [&] (const AudioSnapshot& a, double from, double to) { return medianPitch (a, (torq::int64) (from * rate), (torq::int64) (to * rate)); };

        // Each half away from the 25 ms where the shift eases between them.
        const auto firstFrom = secondsOf (b3.first) + 0.03, firstTo = secondsOf (middle) - 0.03;
        const auto secondFrom = secondsOf (middle) + 0.03, secondTo = secondsOf (b3.end) - 0.03;
        const auto kept = out != nullptr ? cents (pitchOver (*out, firstFrom, firstTo), pitchOver (*in, firstFrom, firstTo)) : 99.0;
        const auto raised = out != nullptr ? cents (pitchOver (*out, secondFrom, secondTo), pitchOver (*in, secondFrom, secondTo)) - 100.0 : 99.0;

        check (std::abs (kept) < 1.0 && std::abs (raised) < 1.0,
               "pitch editing, splitting and joining: with B3's second half moved up a semitone and its first left, the first half "
               "sounds as it was (" + torq::String (kept, 2) + " cents) and the second a semitone higher (" + torq::String (raised, 2) + " cents off)");
    }

    void testEditorSplitAndJoin()
    {
        const auto audio = melodySnapshot();
        PitchEditor editor;
        editor.setSize (900, 320);
        editor.readSource = [&] { return std::optional<PitchEditor::Source> ({ audio, 0, audio->getNumFrames(), rate, 7 }); };
        editor.analyse();

        if (editor.getNotes().size() != 4)
        {
            check (false, "pitch editor, splitting and joining: the melody's four notes are shown");
            return;
        }

        // Cmd-click in the middle of B3 splits it there.
        const auto b3 = editor.getNotes()[1];
        const auto at = editor.centreOf (1);
        editor.mouseDown (mouseAt (editor, at, at, torq::ModifierKeys::commandModifier));
        editor.mouseUp (mouseAt (editor, at, at, torq::ModifierKeys::commandModifier));
        const auto afterSplit = editor.getNotes().size();
        const auto halves = afterSplit == 5 ? editor.getNotes()[2].first - editor.getNotes()[1].first : 0;

        // The right half's menu: Split Here (it's long enough), Join with Previous (the left half
        // touches it); Join with Next only if the next note touches it. Its Join with Previous
        // puts B3 back.
        const auto menu = editor.menuAt (editor.centreOf (2));
        std::map<torq::String, std::pair<bool, std::function<void()>>> items;

        for (torq::PopupMenu::MenuItemIterator it (menu); it.next();)
            items[it.getItem().text] = { it.getItem().isEnabled, it.getItem().action };

        const auto offered = items.size() == 3 && items["Split Here"].first && items["Join with Previous Note"].first;

        if (items["Join with Previous Note"].second != nullptr)
            items["Join with Previous Note"].second();

        const auto joined = editor.getNotes().size() == 4 && editor.getNotes()[1].first == b3.first && editor.getNotes()[1].end == b3.end
                            && torq::exactlyEqual (editor.getNotes()[1].pitch, b3.pitch);
        const auto offNotes = editor.menuAt ({ 5.0f, 5.0f }).getNumItems() == 0;

        check (afterSplit == 5 && halves > 0 && offered && joined && offNotes && editor.getStatus().contains (Platform::keys ("Cmd-click to split")),
               "pitch editor, splitting and joining: Cmd-clicking a note splits it where it is clicked (4 notes become 5); right-clicking "
               "a half offers Split Here and Join with Previous Note, which makes them one again; off the notes, no menu");
    }
}

namespace
{
    void testMovingInTime()
    {
        const auto in = melodySnapshot();
        const auto length = in->getNumFrames();
        const auto track = PitchCorrection::analyse (*in, 0, length, rate);
        auto notes = PitchCorrection::findNotes (track);

        if (notes.size() != 4)
        {
            check (false, "pitch editing, moving in time: the melody's four notes are found");
            return;
        }

        // C4 (1.0 to 1.5 s, touching B3 before it, a pause after) 100 ms later: B3 stretched to
        // meet it, the pause squeezed to 100 ms, the last note left where it is.
        const auto frames100ms = (int) std::lround (0.1 * rate / track.hop);
        notes[2].moveFrames = frames100ms;
        const auto map = PitchCorrection::timeMapFor (track, 0, length, notes);
        const auto out = PitchCorrection::moveNotes (*in, 0, length, rate, track, notes);

        if (out == nullptr || ! map.has_value())
        {
            check (false, "pitch editing, moving in time: C4 moved 100 ms later is rendered");
            return;
        }

        const auto pitchOver = [&] (const AudioSnapshot& a, double from, double to) { return medianPitch (a, (torq::int64) (from * rate), (torq::int64) (to * rate)); };
        const auto levelOver = [&] (const AudioSnapshot& a, double from, double to) { return rms (a, (torq::int64) (from * rate), (torq::int64) (to * rate)); };
        const auto c4 = cents (pitchOver (*out, 1.2, 1.5), 261.63);
        const auto b3Late = cents (pitchOver (*out, 1.0, 1.08), 246.94);
        const auto last = cents (pitchOver (*out, 1.8, 2.1), 228.0);
        const auto c4Was = levelOver (*in, 1.3, 1.45);
        const auto stillSounding = levelOver (*out, 1.52, 1.58) / c4Was, pause = levelOver (*out, 1.62, 1.68) / c4Was;
        const auto lastLevel = levelOver (*out, 1.75, 2.1) / levelOver (*in, 1.75, 2.1);
        const auto c4Frame = (double) notes[2].first;
        const auto roundTrip = std::abs (map->toInput (map->toOutput (c4Frame + 3.5)) - (c4Frame + 3.5)) < 1.0e-9
                               && torq::exactlyEqual (map->toOutput (c4Frame), c4Frame + frames100ms);

        check (out->getNumFrames() == length && std::abs (c4) < 1.0 && std::abs (b3Late) < 50.0 && std::abs (last) < 1.0
                   && stillSounding > 0.5 && pause < 0.01 && std::abs (lastLevel - 1.0) < 0.05 && roundTrip,
               "pitch editing, moving in time: C4 moved 100 ms later keeps its pitch (" + torq::String (c4, 2) + " cents), B3 stretched to meet "
               "it is still B3 where C4 used to start (" + torq::String (b3Late, 1) + " cents, with its vibrato), C4 sounds on to 1.6 s ("
                   + torq::String (stillSounding, 2) + " of its level) and the pause after it is squeezed to 100 ms (" + torq::String (pause, 4)
                   + " of the level), the last note stays (" + torq::String (last, 2) + " cents, " + torq::String (lastLevel, 3) + " of its level), "
               "and the length doesn't change");

        // Moves that would squeeze something to nothing, or stretch it more than four times, are refused.
        auto tooFar = notes;
        tooFar[2].moveFrames = 3 * frames100ms;
        auto tooStretched = notes;
        tooStretched[2].moveFrames = 0;
        tooStretched[3].moveFrames = -frames100ms * 2 + 1;
        auto none = notes;
        none[2].moveFrames = 0;

        check (! PitchCorrection::timeMapFor (track, 0, length, tooFar).has_value() && PitchCorrection::moveNotes (*in, 0, length, rate, track, tooFar) == nullptr
                   && ! PitchCorrection::timeMapFor (track, 0, length, tooStretched).has_value()
                   && PitchCorrection::timeMapFor (track, 0, length, none)->isIdentity(),
               "pitch editing, moving in time: C4 moved 300 ms later (through the 200 ms pause) is refused, and so is the last note moved "
               "earlier until the pause is under a quarter of its length; with nothing moved in time, the map changes nothing");
    }
}

namespace
{
    void testEditorMovingInTime()
    {
        const auto audio = melodySnapshot();
        PitchEditor editor;
        editor.setSize (900, 320);
        editor.readSource = [&] { return std::optional<PitchEditor::Source> ({ audio, 0, audio->getNumFrames(), rate, 7 }); };
        editor.analyse();

        if (editor.getNotes().size() != 4)
        {
            check (false, "pitch editor, moving in time: the melody's four notes are shown");
            return;
        }

        const auto drag = [&] (int note, torq::Point<float> by)
        {
            const auto from = editor.centreOf (note);
            editor.mouseDown (mouseAt (editor, from, from));
            editor.mouseDrag (mouseAt (editor, from + by * 0.5f, from));
            editor.mouseDrag (mouseAt (editor, from + by, from));
            editor.mouseUp (mouseAt (editor, from + by, from));
            return editor.getNotes()[(size_t) note];
        };

        // Pixels per frame, from where C4 and A3 are drawn.
        const auto& notes = editor.getNotes();
        const auto perFrame = (editor.centreOf (2).x - editor.centreOf (0).x) / (float) ((notes[2].first + notes[2].end - notes[0].first - notes[0].end) / 2);
        const auto wasX = editor.centreOf (2).x;
        const auto later = drag (2, { 20.0f * perFrame, 1.0f });
        const auto movedX = editor.centreOf (2).x - wasX;

        // Further than the pause allows: it stops where the pause is a quarter of its length.
        const auto pause = notes[3].first - notes[2].end;
        const auto stopped = drag (2, { 60.0f * perFrame, 0.0f });

        // A drag mostly up moves only the pitch.
        const auto up = drag (1, { 3.0f, -40.0f });
        const auto reset = [&]
        {
            for (auto* child : editor.getChildren())
                if (auto* b = dynamic_cast<torq::TextButton*> (child); b != nullptr && b->getButtonText() == "Reset")
                    b->onClick();

            return std::all_of (editor.getNotes().begin(), editor.getNotes().end(), [] (auto& n) { return n.moveFrames == 0 && torq::exactlyEqual (n.shiftCents, 0.0); });
        }();

        check (std::abs (later.moveFrames - 20) <= 1 && torq::exactlyEqual (later.shiftCents, 0.0) && std::abs (movedX - (float) later.moveFrames * perFrame) < 2.0f
                   && stopped.moveFrames == pause - (pause + 3) / 4 && up.moveFrames == 0 && up.shiftCents > 50.0 && reset,
               "pitch editor, moving in time: dragging C4 sideways moves it in time (" + torq::String (later.moveFrames) + " frames, 100 ms, "
               "drawn " + torq::String (movedX, 1) + " points later) and not in pitch; dragged on into the pause it stops where the pause "
               "is a quarter of its length (moved " + torq::String (stopped.moveFrames) + " frames); a drag mostly up moves only the pitch; "
               "Reset puts every note back in pitch and time");
    }
}

namespace
{
    double goertzel (const AudioSnapshot& a, torq::int64 from, int n, double hz)
    {
        torq::AudioBuffer<float> b (1, n);
        a.read (b, 0, from, n);
        double re = 0.0, im = 0.0;

        for (int i = 0; i < n; ++i)
        {
            const auto w = 0.5 - 0.5 * std::cos (torq::MathConstants<double>::twoPi * i / (n - 1));
            re += w * b.getSample (0, i) * std::cos (torq::MathConstants<double>::twoPi * hz * i / rate);
            im -= w * b.getSample (0, i) * std::sin (torq::MathConstants<double>::twoPi * hz * i / rate);
        }

        return std::sqrt (re * re + im * im);
    }

    /** A buzz at 220 Hz with its formant at 800 Hz, moved by PSOLA up and down by large steps: the
        harmonics of what comes out against the voice's envelope kept where it was, and moved with
        the pitch (the level of each harmonic up to 3 kHz, in dB, after the best overall offset). */
    void testFormants()
    {
        const auto in = buzz (second, [] (int) { return 220.0; });
        const auto track = PitchCorrection::analyse (*in, 0, second, rate);
        auto notes = PitchCorrection::findNotes (track);
        const auto formant = [] (double f) { return 1.0 / std::sqrt (1.0 + std::pow ((f - 800.0) / 300.0, 2.0)); };
        auto allKept = notes.size() == 1;
        torq::StringArray seen;

        for (auto semitones : { -12.0, -7.0, 7.0, 12.0 })
        {
            for (auto& n : notes)
                n.shiftCents = semitones * 100.0;

            const auto out = PitchCorrection::moveNotes (*in, 0, second, rate, track, notes);

            if (out == nullptr)
            {
                allKept = false;
                continue;
            }

            const auto f0 = 220.0 * std::pow (2.0, semitones / 12.0), ratio = f0 / 220.0;
            std::vector<double> got, kept, moved;

            for (int h = 1; h * f0 < 3000.0; ++h)
            {
                const auto f = h * f0;
                got.push_back (20.0 * std::log10 (goertzel (*out, second / 4, second / 2, f) + 1.0e-12));
                kept.push_back (20.0 * std::log10 ((0.3 + formant (f)) * 220.0 / f));
                moved.push_back (20.0 * std::log10 ((0.3 + formant (f / ratio)) * 220.0 / (f / ratio)));
            }

            const auto misfit = [&] (const std::vector<double>& model)
            {
                double offset = 0.0, sum = 0.0;

                for (size_t i = 0; i < model.size(); ++i)
                    offset += (got[i] - model[i]) / (double) model.size();

                for (size_t i = 0; i < model.size(); ++i)
                    sum += std::pow (got[i] - model[i] - offset, 2.0);

                return std::sqrt (sum / (double) model.size());
            };

            const auto pitch = cents (medianPitch (*out, second / 4, 3 * second / 4), f0);
            const auto keptOff = misfit (kept), movedOff = misfit (moved);
            allKept = allKept && std::abs (pitch) < 1.0 && keptOff < 2.5 && keptOff < 0.7 * movedOff;
            seen.add (torq::String (semitones, 0) + ": " + torq::String (pitch, 2) + " cents, " + torq::String (keptOff, 2) + " dB from the kept envelope, "
                      + torq::String (movedOff, 2) + " from a moved one");
        }

        check (allKept,
               "pitch editing, formants: a voice-like buzz moved an octave and a fifth up and down keeps its formant where it was, its "
               "harmonics nearer the envelope it had than one moved with the pitch, and each lands on its pitch (" + seen.joinIntoString ("; ") + ")");
    }
}

namespace
{
    void testClipNotes()
    {
        // A clip playing the melody from 0.3 s into its audio, placed at 1 s in the session.
        const auto melody = melodySnapshot();
        const auto pad = (int) (0.3 * rate), length = (int) melody->getNumFrames();
        torq::AudioBuffer<float> padded (2, pad + length + pad);
        padded.clear();
        torq::AudioBuffer<float> m (2, length);
        melody->read (m, 0, 0, length);

        for (int ch = 0; ch < 2; ++ch)
            padded.copyFrom (ch, pad, m, ch, 0, length);

        SessionState s;
        s.sampleRate = rate;
        auto& t = s.addTrack();
        SessionClip c;
        c.id = s.nextId++;
        c.audio = AudioEdits::fromBuffer (std::move (padded));
        c.offset = pad;
        c.length = length;
        c.position = second;
        c.fadeIn = 480;
        t.clips.push_back (c);

        const auto all = SessionEdits::pitchRange (c, {});
        const auto under = SessionEdits::pitchRange (c, { second + second / 2, 2 * second });
        const auto missed = SessionEdits::pitchRange (c, { 0, second / 2 });
        const auto across = SessionEdits::pitchRange (c, { 0, 2 * second });
        check (all == torq::Range<torq::int64> (pad, pad + length) && under == torq::Range<torq::int64> (pad + second / 2, pad + second)
                   && missed == all && across == torq::Range<torq::int64> (pad, pad + second),
               "pitch editor on a clip: it works on the part of the clip's audio that plays (after its offset), or on the part under "
               "the time selection; a selection that misses the clip gives all it plays");

        // B3 moved up a semitone in the clip: its own copy plays it, the clip where and as long as it was.
        const auto track = PitchCorrection::analyse (*c.audio, all.getStart(), all.getEnd(), rate);
        auto notes = PitchCorrection::findNotes (track);

        if (notes.size() != 4)
        {
            check (false, "pitch editor on a clip: the melody in the clip is found as four notes (found " + torq::String ((int) notes.size()) + ")");
            return;
        }

        notes[1].shiftCents = 100.0;
        const auto moved = PitchCorrection::moveNotes (*c.audio, all.getStart(), all.getEnd(), rate, track, notes);
        const auto part = SessionEdits::playedPart (c, moved);
        const auto b3 = torq::Range<torq::int64> (track.first + (torq::int64) notes[1].first * track.hop, track.first + (torq::int64) notes[1].end * track.hop) - pad;
        const auto a3 = torq::Range<torq::int64> (track.first + (torq::int64) notes[0].first * track.hop, track.first + (torq::int64) notes[0].end * track.hop) - pad;
        const auto clipId = c.id;
        const auto applied = part != nullptr && SessionEdits::replaceActiveTake (s, clipId, torq::File(), part);
        const auto& now = s.tracks[0].clips[0];
        const auto inset = (b3.getLength()) / 4;
        const auto raised = cents (medianPitch (*now.audio, b3.getStart() + inset, b3.getEnd() - inset), medianPitch (*melody, b3.getStart() + inset, b3.getEnd() - inset));
        const auto kept = cents (medianPitch (*now.audio, a3.getStart() + inset, a3.getEnd() - inset), medianPitch (*melody, a3.getStart() + inset, a3.getEnd() - inset));

        check (applied && now.position == second && now.length == length && now.offset == 0 && now.audio->getNumFrames() == length
                   && now.fadeIn == 480 && std::abs (raised - 100.0) < 10.0 && std::abs (kept) < 5.0
                   && SessionEdits::playedPart (c, nullptr) == nullptr,
               "pitch editor on a clip: B3 moved up a semitone plays " + torq::String (raised, 1) + " cents higher from the clip's own "
               "copy of what it plays, A3 beside it " + torq::String (kept, 1) + " cents from where it was; the clip keeps its place, "
               "length and fades");
    }
}

void runPitchCorrectionTests()
{
    testClipNotes();
    testFormants();
    testEditorMovingInTime();
    testMovingInTime();
    testSplitAndJoin();
    testEditorSplitAndJoin();
    testPitchEditor();
    testNotes();
    testDetect();
    testScales();
    testGlideAndSpeed();
    testKeptAndRange();
}
