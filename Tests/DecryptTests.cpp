#include <cstring>
#include <torq/TorqHeader.h>
#include "../Source/Decrypt.h"
#include "../Source/AiDecrypt.h"
#include "TestUtils.h"
#include "../Source/DecryptView.h"
#include "../Source/InstrumentKeys.h"
#include "../Source/DecryptPatches.h"
#include "../Source/DecryptedView.h"
#include "../Source/SoundDrops.h"
#include "../Source/WaveSynthEditor.h"
#include "../Source/Theme.h"
#include "../Source/Ffmpeg.h"
#include "DecryptTests.h"
#include "DecryptReal.h"

namespace
{
    using TestUtils::check;
    using namespace Decrypt;

    /** A factory patch played dry, as a recording of it: `before` seconds of silence, then the key
        held for `hold` seconds, `length` in all, at `sampleRate` in stereo. */
    torq::AudioBuffer<float> recordingOf (const torq::String& name, int note, double hold, double length, double sampleRate = rate, double before = 0.0,
                                          std::function<void (Patch&)> change = nullptr)
    {
        Synth synth;
        synth.setPlayConfigDetails (0, 2, sampleRate, 512);
        synth.setNonRealtime (true);
        synth.loadPatch (name);

        if (change != nullptr)
        {
            auto patch = SignalConsole::capture (synth);
            change (patch);
            SignalConsole::apply (synth, patch);
        }

        for (auto* effect : { "fxDriveOn", "fxChorusOn", "fxPhaserOn", "fxDelayOn", "fxReverbOn" })
            if (auto* p = synth.parameter (effect))
                p->setValueNotifyingHost (0.0f);

        synth.prepareToPlay (sampleRate, 512);
        const auto total = (int) (length * sampleRate), start = (int) (before * sampleRate), off = start + (int) (hold * sampleRate);
        torq::AudioBuffer<float> out (2, total), part (2, 512);

        for (int at = 0; at < total; at += 512)
        {
            const auto n = torq::jmin (512, total - at);
            torq::MidiBuffer midi;
            if (start >= at && start < at + n) midi.addEvent (torq::MidiMessage::noteOn (1, note, 0.8f), start - at);
            if (off >= at && off < at + n) midi.addEvent (torq::MidiMessage::noteOff (1, note), off - at);
            part.setSize (2, n, false, false, true);
            part.clear();
            synth.processBlock (part, midi);
            for (int ch = 0; ch < 2; ++ch) out.copyFrom (ch, at, part, ch, 0, n);
        }

        return out;
    }

    /** Two patches the same but for Amp Level, which Decrypt trims when it puts one on the keys. */
    bool alikeButLevel (SignalConsole::Patch a, SignalConsole::Patch b)
    {
        a.values.erase ("ampLevel");
        b.values.erase ("ampLevel");
        return SignalConsole::addressOf (a) == SignalConsole::addressOf (b);
    }

    /** The peak, in dB, of a synth playing the target's note as the keys do: velocity 100, its effects as they are, held as long. */
    float peakOnKeys (Synth& synth, const Target& target)
    {
        synth.prepareToPlay (rate, 512);
        const auto length = target.audio.getNumSamples();
        torq::AudioBuffer<float> part (2, 512);
        float peak = 0.0f;

        for (int at = 0; at < length; at += 512)
        {
            const auto n = torq::jmin (512, length - at);
            torq::MidiBuffer midi;
            if (at == 0) midi.addEvent (torq::MidiMessage::noteOn (1, target.note, (torq::uint8) 100), 0);
            if (target.held >= at && target.held < at + n) midi.addEvent (torq::MidiMessage::noteOff (1, target.note), target.held - at);
            part.setSize (2, n, false, false, true);
            part.clear();
            synth.processBlock (part, midi);
            peak = torq::jmax (peak, part.getMagnitude (0, n));
        }

        return torq::Decibels::gainToDecibels (peak, -100.0f);
    }

    void testLevel()
    {
        // Found patches on the keys: before, at whatever level the patch has (the search matches peaks, not levels);
        // after, trimmed to where the window auditions them. Measured on a synth of their own, as the keys play them.
        torq::StringArray lines;
        auto within = true, flagged = true;
        float furthestBefore = 0.0f, furthestAfter = 0.0f;

        for (auto& [name, note] : std::vector<std::pair<torq::String, int>> { { "Warehouse Sub", 33 }, { "Abyss Reese", 45 }, { "Cold Bell", 57 }, { "Black Pluck", 60 },
                                                                              { "Concrete Pad", 57 }, { "Abrasive Bray", 48 } })
        {
            const auto target = prepare (recordingOf (name, note, 0.8, 1.5), rate);
            Options options;
            options.threads = 4;
            options.leaveOut.add (name);
            Search search (target, options);
            const auto best = search.runNow().best.front();
            Synth keys;
            keys.setPlayConfigDetails (0, 2, rate, 512);
            keys.setNonRealtime (true);
            SignalConsole::apply (keys, best.patch);
            const auto before = peakOnKeys (keys, target);
            const auto levelled = levelForKeys (best.patch, target);
            SignalConsole::apply (keys, levelled.patch);
            const auto after = peakOnKeys (keys, target);
            const auto apartAfter = std::abs (after - auditionDb);
            furthestBefore = torq::jmax (furthestBefore, std::abs (before - auditionDb));

            if (levelled.ranOut)
                flagged = flagged && apartAfter > 1.0f;
            else
            {
                within = within && apartAfter <= 1.0f;
                furthestAfter = torq::jmax (furthestAfter, apartAfter);
            }

            lines.add (name + " (as " + best.from + ") " + torq::String (before - auditionDb, 1) + " to " + torq::String (after - auditionDb, 1) + " dB"
                       + (levelled.ranOut ? ", Amp Level at its end" : torq::String()));
        }

        std::cout << "DECRYPT-LEVEL against the audition: " << lines.joinIntoString ("; ") << std::endl;
        check (within && flagged,
               "decrypt: a found patch put on the keys plays the matched note at velocity 100 within 1 dB of its audition (the furthest " + torq::String (furthestAfter, 2)
                   + " dB; " + torq::String (furthestBefore, 1) + " dB before it was trimmed), and where Amp Level's range runs out it is said: " + lines.joinIntoString ("; "));
    }

    /** A patch played dry with the key held for `seconds`: its peak, and its peak from `after` seconds on, in dB. */
    std::pair<float, float> heldFor (const Patch& patch, int note, double seconds, double after)
    {
        Target held;
        held.audio.setSize (1, (int) (seconds * rate));
        held.note = note;
        held.held = held.audio.getNumSamples();
        Synth synth;
        synth.setPlayConfigDetails (0, 2, rate, 512);
        synth.setNonRealtime (true);
        const auto audio = render (synth, patch, held);
        const auto from = torq::jmin (audio.getNumSamples() - 1, (int) (after * rate));
        return { torq::Decibels::gainToDecibels (audio.getMagnitude (0, audio.getNumSamples()), -100.0f),
                 torq::Decibels::gainToDecibels (audio.getMagnitude (from, audio.getNumSamples() - from), -100.0f) };
    }

    /** A target as it was matched before notes that die away were held: let go where it last falls 12 dB under its loudest, no silence after it. */
    Target heldForItsLoudPart (Target t)
    {
        if (! t.decays)
            return t;

        const auto samples = t.audio.getNumSamples() - (int) (silenceAfter * rate);
        t.audio.setSize (1, samples, true);
        t.measures = measure (t.audio.getReadPointer (0), samples);
        int last = 0;

        for (int f = 0; f < t.measures.frames; ++f)
            if (t.measures.loudness[(size_t) f] >= -12.0f)
                last = f;

        t.held = torq::jlimit (Measures::hop * 5, samples, (last + 1) * Measures::hop);
        t.decays = false;
        return t;
    }

    void testDecay()
    {
        // A stab: the reese with its amp falling to nothing in a quarter of a second, the key held all the way. The patch
        // found must fall silent with the key held too, as the recording does; matched the old way, it could go on as a pad.
        const auto stabClip = recordingOf ("Abyss Reese", 45, 1.5, 1.5, rate, 0.0, [] (Patch& p)
        {
            p.values["env1Attack"] = 2.0;
            p.values["env1Decay"] = 250.0;
            p.values["env1Sustain"] = 0.0;
            p.values["env1Release"] = 600.0;
        });
        const auto stab = prepare (stabClip, rate);
        const auto sourceEnds = (stab.audio.getNumSamples() - (stab.decays ? (int) (silenceAfter * rate) : 0)) / rate;
        Options options;
        options.threads = 4;
        options.leaveOut.add ("Abyss Reese");
        const auto found = Search (stab, options).runNow().best.front();
        const auto [peak, after] = heldFor (found.patch, stab.note, 3.0, sourceEnds + 0.1);
        const auto oldWay = Search (heldForItsLoudPart (stab), options).runNow().best.front();
        const auto [oldPeak, oldAfter] = heldFor (oldWay.patch, stab.note, 3.0, sourceEnds + 0.1);

        // A pad held for 0.8 s and let go: held for its loud part as before, and its patch still sounds while the key is down.
        const auto pad = prepare (recordingOf ("Concrete Pad", 57, 0.8, 1.5), rate);
        Options padOptions;
        padOptions.threads = 4;
        padOptions.leaveOut.add ("Concrete Pad");
        const auto padFound = Search (pad, padOptions).runNow().best.front();
        const auto [padPeak, padLate] = heldFor (padFound.patch, pad.note, 3.0, 2.5);

        check (stab.decays && after <= peak - 40.0f && ! pad.decays && padLate >= padPeak - 20.0f,
               "decrypt: a stab that dies away with the key held (" + torq::String (sourceEnds, 2) + " s) is matched with the key held, and its patch ("
                   + found.from + ", lock " + torq::String (found.lock, 1) + " %) held for 3 s is " + torq::String (peak - after, 1)
                   + " dB down from 0.1 s after the stab's end (matched the old way, " + oldWay.from + " at " + torq::String (oldWay.lock, 1) + " %, it was "
                   + torq::String (oldPeak - oldAfter, 1) + " dB down); a pad held and let go is matched as before, and its patch ("
                   + padFound.from + ", lock " + torq::String (padFound.lock, 1) + " %) still sounds at 2.5 s, " + torq::String (padPeak - padLate, 1) + " dB under its peak");
    }

    void testPrepare()
    {
        // A bell at A3 recorded at 44.1 kHz after a third of a second of silence: found at 220 Hz, from its start, at -6 dB.
        const auto clip = recordingOf ("Cold Bell", 57, 0.6, 1.5, 44100.0, 0.3);
        const auto t = prepare (clip, 44100.0);
        const auto cents = t.pitchHz > 0.0 ? 1200.0 * std::log2 (t.pitchHz / 220.0) : 9999.0;
        const auto peak = t.audio.getNumSamples() > 0 ? t.audio.getMagnitude (0, 0, t.audio.getNumSamples()) : 0.0f;
        const auto expectedLength = (int) ((1.5 - 0.3) * rate);
        check (t.problem.isEmpty() && std::abs (cents) < 20.0 && t.note == 57 && std::abs (peak - 0.5f) < 0.001f
                   && t.audio.getNumSamples() <= expectedLength + 600 && t.audio.getNumSamples() > expectedLength / 2,
               "decrypt: a note recorded at 44.1 kHz after silence is found at its pitch (" + torq::String (cents, 1) + " cents from 220 Hz, key "
                   + torq::String (t.note) + "), trimmed to the note (" + torq::String (t.audio.getNumSamples() / rate, 2) + " s) and levelled to -6 dB");

        torq::AudioBuffer<float> silent (2, 48000);
        silent.clear();
        torq::AudioBuffer<float> blip (1, 48000);
        blip.clear();
        for (int i = 0; i < 1000; ++i) blip.setSample (0, 10000 + i, 0.5f * std::sin ((float) i * 0.1f));
        check (prepare (silent, rate).problem.isNotEmpty() && prepare (blip, rate).problem.isNotEmpty(),
               "decrypt: a silent clip and a note shorter than a tenth of a second are refused, with a reason");

        // A sound is no distance from itself, and a different sound is some way off.
        const auto bell = prepare (recordingOf ("Cold Bell", 57, 0.6, 1.5), rate);
        const auto reese = prepare (recordingOf ("Abyss Reese", 57, 0.6, 1.5), rate);
        const auto self = distance (bell.measures, bell.measures).total;
        const auto other = distance (bell.measures, reese.measures).total;
        check (torq::exactlyEqual (self, 0.0f) && torq::exactlyEqual (lockOf (self), 100.0f) && other > 6.0f && lockOf (other) < 75.0f,
               "decrypt: a sound measures as no distance from itself (a lock of 100 %), and a bell is " + torq::String (other, 1) + " dB from a reese (a lock of "
                   + torq::String (lockOf (other), 0) + " %)");
    }

    /** Ten factory patches of different kinds, by name so new patches never move them, at a note that
        suits each: the simple set (a bass, reese, acid line, sub, lead, pad, pluck, bell, stab and brass,
        mostly one or two layers and few modulation routes), and the complex set, the first of the same
        categories since every category opened with patches that move (three layers with level
        envelopes, step gates, 6 to 16 modulation routes). */
    struct Case { const char* name; const char* category; int note; };
    const Case simpleCases[] = { { "Warehouse Sub", "Bass", 45 }, { "Abyss Reese", "Reese", 45 }, { "Acid Corrosion", "Acid", 45 }, { "Bare Shiver", "Sub", 33 },
                                 { "Siren Burn", "Lead", 57 }, { "Concrete Pad", "Pad", 57 }, { "Black Pluck", "Pluck", 57 }, { "Cold Bell", "Bell", 69 },
                                 { "Dub Chord Stab", "Stab", 57 }, { "Abrasive Bray", "Brass", 57 } };
    const Case complexCases[] = { { "Hydraulic Maw", "Bass", 45 }, { "Undertow Gnash", "Reese", 45 }, { "Caustic Gnaw", "Acid", 45 }, { "Bedrock Growl", "Sub", 33 },
                                  { "Voltage Scream", "Lead", 57 }, { "Furnace Halo", "Pad", 57 }, { "Rivet Snarl", "Pluck", 57 }, { "Foundry Knell", "Bell", 69 },
                                  { "Furnace Clamp", "Stab", 57 }, { "Foundry Horns", "Brass", 57 } };

    bool isFactoryPatch (const char* name)
    {
        const auto& all = WaveSynth::factoryPatches();
        return std::any_of (all.begin(), all.end(), [name] (const WaveSynth::Patch& p) { return p.name == name; });
    }

    /** Where a simple patch's match counts as found: set from what the search measured on the simple
        set in 16 rounds (the furthest 2.06 dB, Siren Burn), with a little room. Changes at or under the
        edge of hearing (3 cents of pitch, the filters 3 % higher, the envelopes' times 5 % longer, a
        recording made at 44.1 kHz) measure well under it (0.87 dB at most). */
    constexpr float foundWithin = 2.5f;

    void testThreshold()
    {
        torq::StringArray lines;
        auto worst = 0.0f;
        int measured = 0;

        for (auto* set : { &simpleCases, &complexCases })
        for (auto& c : *set)
        {
            if (! isFactoryPatch (c.name))
                continue;

            const torq::String name (c.name);
            const auto target = prepare (recordingOf (name, c.note, 0.8, 1.5), rate);
            const auto scale = [] (Patch& p, const torq::String& id, double by) { if (auto v = p.values.find (id); v != p.values.end()) v->second *= by; };
            const std::pair<const char*, std::function<void (Patch&)>> changes[] = {
                { "3 ct", [] (Patch& p) { for (auto* id : { "osc1Fine", "osc2Fine", "osc3Fine" }) p.values[id] += 3.0; } },
                { "cutoff +3 %", [scale] (Patch& p) { scale (p, "filter1Cutoff", 1.03); scale (p, "filter2Cutoff", 1.03); } },
                { "env +5 %", [scale] (Patch& p) { for (int e = 1; e <= WaveSynth::numEnvelopes; ++e) for (auto* stage : { "Attack", "Decay", "Release" }) scale (p, "env" + torq::String (e) + stage, 1.05); } },
            };
            torq::StringArray here;

            for (auto& [what, change] : changes)
            {
                const auto d = distance (target.measures, prepare (recordingOf (name, c.note, 0.8, 1.5, rate, 0.0, change), rate).measures).total;
                worst = torq::jmax (worst, d);
                here.add (torq::String (what) + " " + torq::String (d, 2));
            }

            const auto resampled = distance (target.measures, prepare (recordingOf (name, c.note, 0.8, 1.5, 44100.0), 44100.0).measures).total;
            worst = torq::jmax (worst, resampled);
            here.add ("44.1 kHz " + torq::String (resampled, 2));
            lines.add (name + ": " + here.joinIntoString (", "));
            ++measured;
        }

        std::printf ("DECRYPT-EDGE %s\n", lines.joinIntoString ("; ").toRawUTF8());
        check (measured == 20 && worst < foundWithin,
               "decrypt: changes at the edge of hearing (3 cents, the filters 3 % up, the envelopes 5 % longer, a 44.1 kHz recording) measure under the "
                   + torq::String (foundWithin, 1) + " dB a simple patch's match must come within, on the twenty patches of both sets (the furthest " + torq::String (worst, 2) + " dB)");
    }

    /** One set decrypted: each patch recorded dry and decrypted without its own name to start from.
        Each line has the distance found, its lock, the key it was heard at for the key that played
        it (a patch with a sub an octave down is heard an octave low: the patch found plays the
        recording's pitch from that key), where it grew from, the rounds and the time. */
    struct SetResult
    {
        torq::StringArray lines;
        float worst = 0.0f, meanLock = 0.0f;
        double longest = 0.0, meanSeconds = 0.0;
        int found = 0, within = 0, mostRounds = 0;
    };

    SetResult decryptSet (const Case (&set)[10], bool untilSettled, float within)
    {
        SetResult r;

        for (auto& c : set)
        {
            if (! isFactoryPatch (c.name))
                continue;

            const torq::String name (c.name);
            const auto target = prepare (recordingOf (name, c.note, 0.8, 1.5), rate);
            Options options;
            options.leaveOut.add (name);
            options.untilSettled = untilSettled;
            Search search (target, options);
            const auto result = search.runNow();
            const auto best = result.best.empty() ? 1000.0f : result.best.front().distance.total;
            const auto lock = result.best.empty() ? 0.0f : result.best.front().lock;
            r.worst = torq::jmax (r.worst, best);
            r.longest = torq::jmax (r.longest, result.seconds);
            r.meanSeconds += result.seconds / 10.0;
            r.meanLock += lock / 10.0f;
            r.mostRounds = torq::jmax (r.mostRounds, result.round);
            ++r.found;
            r.within += best < within ? 1 : 0;
            r.lines.add (name + " " + torq::String (best, 1) + " dB (" + torq::String (lock, 0) + " %, heard at " + noteName (target.note) + " for " + noteName (c.note) + ", from "
                         + (result.best.empty() ? torq::String ("nothing") : result.best.front().from) + ", " + torq::String (result.round) + " rounds, "
                         + torq::String (result.seconds, 1) + " s" + (target.decays ? ", dies away" : "") + ")");
        }

        return r;
    }

    /** Where a complex patch's match counts as found: set from what the search measured on the
        complex set until settled (the furthest 2.76 dB, Rivet Snarl; the mean lock 84 %), with a
        little room. It is wider than the simple set's: those patches move in ways a knob search
        reaches only in part. */
    constexpr float complexWithin = 3.5f;

    void testSearch()
    {
        const auto simple = decryptSet (simpleCases, false, foundWithin);
        std::printf ("DECRYPT simple %s\n", simple.lines.joinIntoString ("; ").toRawUTF8());
        check (simple.found == 10 && simple.within == 10,
               "decrypt: ten simple factory patches, recorded dry and decrypted in 16 rounds without their own names to start from, each come back within " + torq::String (foundWithin, 1) + " dB ("
                   + torq::String (simple.within) + " of " + torq::String (simple.found) + ", the furthest " + torq::String (simple.worst, 1) + " dB, the longest search "
                   + torq::String (simple.longest, 1) + " s: " + simple.lines.joinIntoString ("; ").substring (0, 900) + ")");

        const auto complex = decryptSet (complexCases, true, complexWithin);
        std::printf ("DECRYPT complex %s\n", complex.lines.joinIntoString ("; ").toRawUTF8());
        check (complex.found == 10 && complex.within == 10,
               "decrypt: ten complex factory patches (three layers, step gates, many modulation routes), decrypted until settled as the window does, each come back within "
                   + torq::String (complexWithin, 1) + " dB (" + torq::String (complex.within) + " of " + torq::String (complex.found) + ", the furthest " + torq::String (complex.worst, 1)
                   + " dB, mean lock " + torq::String (complex.meanLock, 1) + " %, at most " + torq::String (complex.mostRounds) + " rounds, the longest search "
                   + torq::String (complex.longest, 1) + " s: " + complex.lines.joinIntoString ("; ").substring (0, 1200) + ")");
    }

    void testRepeatable()
    {
        const auto target = prepare (recordingOf ("Abyss Reese", 45, 0.8, 1.5), rate);
        Options a, b;
        a.leaveOut.add ("Abyss Reese");
        a.rounds = 3;
        a.threads = 2;
        b = a;
        b.threads = 5;
        Search one (target, a), two (target, b);
        const auto first = one.runNow(), second = two.runNow();
        auto same = first.best.size() == second.best.size() && ! first.best.empty();

        for (size_t i = 0; same && i < first.best.size(); ++i)
            same = first.best[i].address == second.best[i].address && first.best[i].distance.total == second.best[i].distance.total;

        Options c = a;
        c.seed = 2;
        Search three (target, c);
        const auto other = three.runNow();
        torq::StringArray one8, two8;
        for (auto& k : first.best)  one8.add (SignalConsole::addressText (k.address) + " " + torq::String (k.distance.total, 4) + " " + k.from);
        for (auto& k : second.best) two8.add (SignalConsole::addressText (k.address) + " " + torq::String (k.distance.total, 4) + " " + k.from);
        check (same && ! other.best.empty() && other.best.front().address != first.best.front().address,
               "decrypt: the same clip and seed give the same candidates shown on 2 threads and on 5 (the same patches at the same distances, to the last bit), and another seed others"
               + (same ? torq::String() : " (on 2: " + one8.joinIntoString (", ") + "; on 5: " + two8.joinIntoString (", ") + ")"));
    }

    void testStopAndLoad()
    {
        // A synth playing alongside: its patch untouched, and no block of it late while a search runs.
        Synth playing;
        playing.setPlayConfigDetails (0, 2, rate, 512);
        playing.loadPatch ("Cathedral Stack Pad");
        playing.prepareToPlay (rate, 512);
        const auto before = SignalConsole::addressOf (SignalConsole::capture (playing));
        torq::AudioBuffer<float> buffer (2, 512);
        torq::MidiBuffer start;
        start.addEvent (torq::MidiMessage::noteOn (1, 48, 0.8f), 0);
        start.addEvent (torq::MidiMessage::noteOn (1, 55, 0.8f), 0);
        start.addEvent (torq::MidiMessage::noteOn (1, 60, 0.8f), 0);
        playing.processBlock (buffer, start);

        const auto blockTimes = [&playing, &buffer] (double seconds)
        {
            std::vector<double> times;
            const auto until = torq::Time::getMillisecondCounterHiRes() + seconds * 1000.0;

            while (torq::Time::getMillisecondCounterHiRes() < until)
            {
                torq::MidiBuffer none;
                const auto t0 = torq::Time::getMillisecondCounterHiRes();
                playing.processBlock (buffer, none);
                times.push_back (torq::Time::getMillisecondCounterHiRes() - t0);
                torq::Thread::sleep (8);   // a block's worth of time, as a device would call it (10.7 ms a block)
            }

            std::sort (times.begin(), times.end());
            return std::make_pair (times[times.size() * 99 / 100], times.back());
        };

        const auto quiet = blockTimes (2.0);
        // A search far longer than the measuring, so it is still running when told to stop.
        const auto target = prepare (recordingOf ("Abyss Reese", 45, 3.0, 4.0), rate);
        Options options;
        options.rounds = 1000;
        Search search (target, options);
        search.start();
        const auto loaded = blockTimes (3.0);
        const auto stopAsked = torq::Time::getMillisecondCounterHiRes();
        search.stop();

        while (search.isRunning() && torq::Time::getMillisecondCounterHiRes() - stopAsked < 5000.0)
            torq::Thread::sleep (5);

        const auto stopTook = torq::Time::getMillisecondCounterHiRes() - stopAsked;
        const auto progress = search.getProgress();
        const auto budget = 512.0 / rate * 1000.0;
        const auto wasRunning = progress.stopped && progress.round < options.rounds;
        check (wasRunning && loaded.second < budget && ! search.isRunning() && stopTook < 1000.0 && SignalConsole::addressOf (SignalConsole::capture (playing)) == before
                   && progress.rendered > 0,
               "decrypt: a synth playing a chord while a search runs is never late (its slowest block " + torq::String (loaded.second, 2) + " ms against "
                   + torq::String (budget, 1) + " ms, 99 % under " + torq::String (loaded.first, 2) + " ms; without a search " + torq::String (quiet.second, 2)
                   + " and " + torq::String (quiet.first, 2) + " ms), the search stops " + torq::String (stopTook, 0) + " ms after it is told to (after "
                   + torq::String (progress.rendered) + " renders), and the playing synth's patch is as it was");
    }
}

namespace
{
    /** A made-up model, as each kind the search must cope with. */
    class MadeUp final : public Advisor
    {
    public:
        enum class Kind { good, bad, nonsense, late, silent, namer };

        MadeUp (Kind k, Patch truth = {}) : kind (k), answer (std::move (truth))   {}

        Start start (const Brief& b) override
        {
            ++asked;
            sawClip = sawClip || b.clip != nullptr;
            Start s;

            if (kind == Kind::nonsense)
                s.patches = { "No Such Patch", "{]" };
            else if (! wait())
                return {};

            return s;
        }

        std::vector<Change> structure (const Brief& b) override
        {
            ++asked;
            briefs.add (b.difference);

            if (kind == Kind::nonsense)
                return { { "make it wetter", { { "noSuchSetting", 3.0 }, { "osc1Volume", std::nan ("") } } } };

            if (! wait())
                return {};

            if (kind == Kind::good)
                return { { "the original", answer.values } };

            if (kind == Kind::bad)
                return { { "a closed filter on noise", { { "osc1On", 0.0 }, { "osc2On", 0.0 }, { "osc3On", 0.0 }, { "subLevel", 0.0 }, { "noiseLevel", 100.0 },
                                                         { "filter1Type", 1.0 }, { "filter1Cutoff", 40.0 } } } };

            return {};
        }

        Name name (const Brief&) override
        {
            Name n;
            n.name = "Rust Reese";
            n.category = "Reese";
            n.macros = { "Grit", "Width", "", "" };
            return n;
        }

        void cancel() override      { cancelled = true; }

        std::atomic<int> asked { 0 };
        std::atomic<bool> sawClip { false }, cancelled { false };
        torq::StringArray briefs;

    private:
        /** The late one answers after its time; the silent one not until it is cancelled. False when cancelled. */
        bool wait()
        {
            if (kind == Kind::late)
                torq::Thread::sleep (timeLimitMs + 400);

            if (kind == Kind::silent)
                while (! cancelled)
                    torq::Thread::sleep (5);

            return ! cancelled.exchange (false);
        }

        Kind kind;
        Patch answer;
    };

    bool sameResult (const Progress& a, const Progress& b)
    {
        auto same = a.best.size() == b.best.size() && ! a.best.empty();

        for (size_t i = 0; same && i < a.best.size(); ++i)
            same = a.best[i].address == b.best[i].address && torq::exactlyEqual (a.best[i].distance.total, b.best[i].distance.total);

        return same;
    }

    void testModel()
    {
        Synth truth;
        truth.loadPatch ("Abyss Reese");
        const auto original = SignalConsole::capture (truth);
        const auto target = prepare (recordingOf ("Abyss Reese", 45, 0.8, 1.5), rate);
        const auto run = [&target] (std::shared_ptr<Advisor> advisor)
        {
            Options o;
            o.leaveOut.add ("Abyss Reese");
            o.rounds = 5;
            o.threads = 4;
            o.advisor = std::move (advisor);
            Search search (target, o);
            return search.runNow();
        };

        const auto alone = run (nullptr);
        const auto nonsense = std::make_shared<MadeUp> (MadeUp::Kind::nonsense);
        const auto late = std::make_shared<MadeUp> (MadeUp::Kind::late);
        late->timeLimitMs = 150;
        const auto silent = std::make_shared<MadeUp> (MadeUp::Kind::silent);
        silent->timeLimitMs = 150;
        const auto withNonsense = run (nonsense), withLate = run (late), withSilent = run (silent);
        check (sameResult (alone, withNonsense) && sameResult (alone, withLate) && sameResult (alone, withSilent) && nonsense->asked > 1 && late->asked > 0 && silent->asked > 0
                   && withSilent.seconds < alone.seconds * 2.0 + 1.0,
               "decrypt: a made-up model that answers nonsense, late or not at all leaves the result as it is with Ask Torq off (the search alone "
                   + torq::String (alone.seconds, 1) + " s, with the silent one " + torq::String (withSilent.seconds, 1) + " s: it never waits); its nonsense is logged as ignored ("
                   + withNonsense.model.joinIntoString (" | ").substring (0, 160) + ")");

        // The best a proposal of the reese's own settings can do: its own render against the clip (its
        // unison drifts, so a render is never the recording sample for sample).
        Synth renderer;
        const auto own = render (renderer, original, target);
        const auto ownLock = lockOf (distance (target.measures, measureRender (own)).total);

        const auto good = std::make_shared<MadeUp> (MadeUp::Kind::good, original);
        const auto bad = std::make_shared<MadeUp> (MadeUp::Kind::bad);
        const auto withGood = run (good), withBad = run (bad);
        const auto kept = withGood.model.joinIntoString ("|").contains ("\"the original\": kept");
        const auto dropped = withBad.model.joinIntoString ("|").contains (": dropped");
        check (kept && ! withGood.best.empty() && withGood.best.front().distance.total < alone.best.front().distance.total && withGood.best.front().lock > ownLock - 0.5f
                   && dropped && sameResult (alone, withBad) && good->sawClip && ! good->briefs.isEmpty(),
               "decrypt: a proposal that scores better is kept (the reese's own settings, proposed by a made-up model: lock " + torq::String (alone.best.empty() ? 0.0f : alone.best.front().lock, 1)
                   + " to " + torq::String (withGood.best.empty() ? 0.0f : withGood.best.front().lock, 1) + " %, its own render " + torq::String (ownLock, 1) + " %) and one that scores worse is dropped, leaving the result as without it; the model is told where the two differ ("
                   + (good->briefs.isEmpty() ? torq::String() : good->briefs[0].substring (0, 120)) + ")");
    }

    void testWindow()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        Synth synth;
        synth.setPlayConfigDetails (0, 2, rate, 512);
        synth.prepareToPlay (rate, 512);
        synth.loadPatch ("Cathedral Stack Pad");
        const auto before = SignalConsole::addressOf (SignalConsole::capture (synth));
        std::unique_ptr<torq::AudioProcessorEditor> made (synth.createEditorAndMakeActive());
        auto* window = dynamic_cast<WaveSynthEditor*> (made.get());

        if (window == nullptr || window->getDecryptView() == nullptr)
        {
            check (false, "decrypt: the synth's window has Decrypt");
            return;
        }

        auto& view = *window->getDecryptView();
        view.setMotion (false);
        window->showView (2);
        auto drawn = true;
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (false);   // no link played into the synth's output as it lands, while that output is measured

        const auto snapshots = [&]
        {
            for (auto scale : { 0.7f, 1.0f, 1.6f })
            {
                window->setSize (torq::roundToInt (WaveSynthEditor::designWidth * scale), torq::roundToInt (WaveSynthEditor::designHeight * scale));
                drawn = drawn && window->createComponentSnapshot (window->getLocalBounds(), true, 1.0f).getWidth() == window->getWidth();
            }

            window->setSize (WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
        };

        const auto click = [&view] (torq::Point<float> at, int clicks = 1)
        {
            const auto event = torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), clicks, false);
            if (clicks == 2) view.mouseDoubleClick (event); else view.mouseDown (event);
        };

        snapshots();
        torq::AudioBuffer<float> silence (2, 48000);
        silence.clear();
        const auto refused = ! view.decrypt (silence, rate, "silence") && view.getSearch() == nullptr;
        click (view.tablesBounds().getCentre());
        const auto tables = view.factoryTablesOnly();
        click (view.tablesBounds().getCentre());

        // Started, a candidate put on the keys, then Stop: the patch the synth had comes back.
        const auto clip = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
        const auto started = view.decrypt (clip, rate, "reese");
        // The view takes the search's progress on the message thread, after the search has it: wait for the view's own.
        TestUtils::runUntil ([&view] { return view.getSearch() != nullptr && view.candidateCount() >= 5; }, 20000);
        snapshots();
        const auto searchHad = view.getSearch()->getProgress().best.size();
        const auto placed = view.candidateCentre (3) != view.candidateCentre (-1);
        click (view.candidateCentre (3), 2);
        const auto onKeys = SignalConsole::addressOf (SignalConsole::capture (synth)) != before;
        const auto keysDb = peakOnKeys (synth, view.getSearch()->getTarget());
        const auto asHeard = std::abs (keysDb - auditionDb) <= 1.0f && std::abs (keysDb - view.lastKeysDb()) <= 0.1f;
        click (view.stopBounds().getCentre());
        TestUtils::runUntil ([&view] { return ! view.getSearch()->isRunning(); }, 5000);
        const auto stoppedBack = SignalConsole::addressOf (SignalConsole::capture (synth)) == before;
        const auto untabled = ! view.factoryTablesOnly();
        torq::StringArray failed;
        if (! refused)     failed.add ("a silent clip was taken");
        if (! tables || ! untabled) failed.add ("Tables only from the factory did not switch on and off");
        if (! started)     failed.add ("the clip did not start a search");
        if (! onKeys)      failed.add ("the double-click put nothing on the keys (the search had " + torq::String ((int) searchHad)
                                       + " candidates, the view had candidate 3 " + (placed ? "placed" : "not placed yet") + ")");
        if (! stoppedBack) failed.add ("Stop did not give back the patch from before");
        if (! asHeard)     failed.add ("the candidate on the keys peaks at " + torq::String (keysDb, 2) + " dB (the view measured " + torq::String (view.lastKeysDb(), 2)
                                       + "), not within 1 dB of the audition's " + torq::String (auditionDb, 1));
        if (! drawn)       failed.add ("a snapshot was not drawn at its size");
        check (failed.isEmpty(),
               "decrypt: the window refuses a silent clip, switches Tables only from the factory, starts on a clip, puts a candidate on the keys with a double-click, "
               "as loud on the keys as its audition (" + torq::String (keysDb - auditionDb, 2) + " dB apart), and Stop gives back the patch it had; it draws at 70 %, 100 % and 160 % "
                   "before and during a search" + (failed.isEmpty() ? torq::String() : " (failed: " + failed.joinIntoString ("; ") + ")"));

        // Take keeps the best; a model's name for it can be refused, and used.
        const auto namer = std::make_shared<MadeUp> (MadeUp::Kind::namer);
        setAdvisorMaker ([namer] { return namer; });
        view.decrypt (clip, rate, "reese");
        TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
        const auto best = view.getSearch()->getProgress().best;
        click (view.takeBounds().getCentre());
        const auto taken = ! best.empty() && alikeButLevel (SignalConsole::capture (synth), best.front().patch)
                           && synth.getPatchName() == "Node " + SignalConsole::addressText (best.front().address);
        TestUtils::runUntil ([&view] { return view.offeredName().name.isNotEmpty(); }, 5000);
        const auto offered = view.offeredName().name == "Rust Reese";
        view.useOfferedName (false);
        const auto refusedName = synth.getPatchName().startsWith ("Node ");
        view.decrypt (clip, rate, "reese");
        TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
        click (view.takeBounds().getCentre());
        TestUtils::runUntil ([&view] { return view.offeredName().name.isNotEmpty(); }, 5000);
        view.useOfferedName (true);
        const auto used = synth.getPatchName() == "Rust Reese" && synth.getMacroName (0) == "Grit";
        setAdvisorMaker (nullptr);
        check (taken && offered && refusedName && used,
               "decrypt: Take makes the best the synth's patch, named for its address; a name a model offers can be refused (the address stays) or used (the name and macros)");

        // Again: the search carried on from its best twelve, never ending further away than it began.
        {
            view.decrypt (clip, rate, "reese");
            const auto notYet = ! view.canGoAgain() && ! view.again();
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto first = view.getSearch()->getProgress().best.front().lock;
            const auto ready = view.canGoAgain() && view.getPasses() == 1;
            click (view.againBounds().getCentre());
            const auto going = view.getPasses() == 2 && view.getSearch() != nullptr;
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto second = view.getSearch()->getProgress().best.front().lock;
            view.again();
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto third = view.getSearch()->getProgress().best.front().lock;

            // From a candidate taken: the next search goes on from that one alone.
            // The fourth shown, or the last when fewer are: after two more passes there may be only two or three far enough apart.
            const auto shownNow = view.getSearch()->getProgress().best;
            const auto pick = torq::jmin (3, (int) shownNow.size() - 1);
            const auto picked = shownNow[(size_t) pick];
            view.setHovered (pick);
            view.take();
            const auto tookIt = alikeButLevel (SignalConsole::capture (synth), picked.patch) && view.canGoAgain();
            view.again();
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto fromPicked = view.getSearch()->getProgress().best.front().lock >= picked.lock - 0.01f && view.getPasses() == 4;
            auto allFromIt = true;

            for (auto& c : view.getSearch()->getProgress().best)
                allFromIt = allFromIt && c.from == picked.from;   // its line keeps its name


            // The chain: a link each time the nearest sounded different enough, oldest first, never falling; Play goes through it, and a double-click goes back.
            // The locks rise along it, but for a candidate picked to go on from, which may be a little further away.
            int falls = 0;

            for (int i = 1; i < view.getChainLength(); ++i)
                falls += view.chainLock (i) < view.chainLock (i - 1) ? 1 : 0;

            const auto rising = view.getChainLength() >= 2 && falls <= 1;
            torq::String chainLocks;

            for (int i = 0; i < view.getChainLength(); ++i)
                chainLocks << (i > 0 ? ", " : "") << torq::String (view.chainLock (i), 2);

            click (view.playChainBounds().getCentre());
            const auto playing = view.isPlayingChain();
            click (view.playChainBounds().getCentre());
            const auto stoppedPlaying = ! view.isPlayingChain();
            const auto length = view.getChainLength();
            const auto passesBefore = view.getPasses();
            click (view.chainBounds (length - 1).getCentre());
            const auto heardOnly = view.getPasses() == passesBefore && view.getChainLength() == length;
            view.goBackTo (0);
            const auto wentBack = view.getChainLength() == 1 && view.canGoAgain()
                                  && SignalConsole::addressOf (SignalConsole::capture (synth)) != before;
            view.again();
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto onFromIt = view.getPasses() == passesBefore + 1 && view.getSearch()->getProgress().best.front().lock >= view.chainLock (0) - 0.01f;
            torq::StringArray wrong;
            if (! rising)         wrong.add ("the locks along it fall " + torq::String (falls) + " times (" + chainLocks + ")");
            if (! playing)        wrong.add ("Play did not start");
            if (! stoppedPlaying) wrong.add ("Play did not stop");
            if (! heardOnly)      wrong.add ("a click on a step changed the chain or started a search");
            if (! wentBack)       wrong.add ("going back to the first left " + torq::String (view.getChainLength()) + " links or nothing on the keys");
            if (! onFromIt)       wrong.add ("Again from the first ended at " + torq::String (view.getSearch()->getProgress().best.front().lock, 2) + " %, the first is " + torq::String (view.chainLock (0), 2)
                                             + " %, passes " + torq::String (view.getPasses()) + " after " + torq::String (passesBefore));
            check (wrong.isEmpty(),
                   "decrypt: the chain gains a link when the nearest patch sounds different enough from the last (" + torq::String (length) + " here); Play goes through it and stops, a click only plays a step, "
                   "and going back to the first drops the later ones, puts it on the keys and lets Again go on from it" + (wrong.isEmpty() ? torq::String() : " (failed: " + wrong.joinIntoString ("; ") + ")"));
            view.stop();
            check (tookIt && fromPicked && allFromIt,
                   "decrypt: after Take, Again searches on from the candidate taken alone, and ends no further from the signal than it was");
            check (notYet && ready && going && second >= first && third >= second,
                   "decrypt: Again carries a finished search on from its best twelve, as often as asked, and never ends further from the signal (lock "
                       + torq::String (first, 1) + ", then " + torq::String (second, 1) + ", then " + torq::String (third, 1) + " %)");
        }

        // Again with a candidate on the keys, not taken: Stop still gives back the patch from before the first pass.
        {
            const auto patchBefore = SignalConsole::addressOf (SignalConsole::capture (synth));
            view.decrypt (clip, rate, "reese");
            TestUtils::runUntil ([&view] { return view.hasEnded() && view.candidateCentre (2) != view.candidateCentre (-1); }, 60000);
            click (view.candidateCentre (2), 2);
            const auto wasOnKeys = SignalConsole::addressOf (SignalConsole::capture (synth)) != patchBefore;
            view.again();
            view.stop();
            check (wasOnKeys && SignalConsole::addressOf (SignalConsole::capture (synth)) == patchBefore,
                   "decrypt: Again with a candidate on the keys but not taken, then Stop, gives back the patch the synth had before the search");
        }

        // The panel in each of its states, with what a model adds (three lines it tried, a name it offers): nothing is
        // drawn over anything else and nothing reaches past the panel's edge; after Take there is one question of a
        // name, the model's in it; and how each of the model's tries went is whole wherever it is shown.
        {
            const torq::StringArray triedLines { "tried \"Enable additive texture\": kept, lock 71 to 78 %",
                                                 "tried \"Broaden unison spread\": dropped, lock 70 % against 78 %",
                                                 "tried \"Adjust noise character and bring the second filter in under it\": dropped, lock 64 % against 78 %" };
            const torq::StringArray outcomes { "kept, lock 71 to 78 %", "dropped, lock 70 %", "dropped, lock 64 %" };
            Advisor::Name velvet, longest;
            velvet.name = "Velvet Hiss";
            velvet.category = WaveSynth::patchCategories()[3];
            longest.name = "A Very Long Name For A Patch Of This Kind";
            longest.category = WaveSynth::patchCategories()[3];
            const auto scratch = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypt-panel-" + torq::String (torq::Time::getMillisecondCounter()));
            EffectPresets::Store scratchPresets (scratch.getChildFile ("Presets"));
            DecryptedPatches::Store::use (&scratchPresets, scratch.getChildFile ("Synth Decrypted.xml"));
            torq::StringArray faults;
            int states = 0, blocksSeen = 0;

            const auto has = [&view] (const torq::String& what)
            {
                int n = 0;

                for (auto& [name, at] : view.panelBlocks())
                    n += name == what || name.startsWith (what + " \"") ? 1 : 0;

                return n;
            };

            const auto says = [&view] (const torq::String& what, const torq::String& words)
            {
                for (auto& [name, at] : view.panelBlocks())
                    if (name.startsWith (what + " \"") && name.contains (words))
                        return true;

                return false;
            };

            const auto look = [&] (const torq::String& state)
            {
                ++states;

                for (auto scale : { 0.7f, 1.0f, 1.6f })
                {
                    window->setSize (torq::roundToInt (WaveSynthEditor::designWidth * scale), torq::roundToInt (WaveSynthEditor::designHeight * scale));
                    const auto blocks = view.panelBlocks();
                    const auto inside = view.panelBounds().reduced (15.5f, 8.0f);
                    blocksSeen = torq::jmax (blocksSeen, (int) blocks.size());

                    if (blocks.size() < 12)
                        faults.addIfNotAlreadyThere (state + ": only " + torq::String ((int) blocks.size()) + " things in the panel");

                    for (size_t i = 0; i < blocks.size(); ++i)
                    {
                        if (blocks[i].second.isEmpty() || ! inside.contains (blocks[i].second))
                            faults.addIfNotAlreadyThere (state + ": " + blocks[i].first + " reaches outside the panel");

                        for (size_t j = i + 1; j < blocks.size(); ++j)
                            if (blocks[i].second.intersects (blocks[j].second))
                                faults.addIfNotAlreadyThere (state + ": " + blocks[i].first + " is over " + blocks[j].first);
                    }

                    // How each try shown went is whole: the last of the model's lines, as many as there is room for.
                    for (int n = 0; n < view.modelLinesShown(); ++n)
                        if (! says ("outcome " + torq::String (n + 1), "\"" + outcomes[outcomes.size() - view.modelLinesShown() + n] + "\""))
                            faults.addIfNotAlreadyThere (state + ": a try's outcome is not whole");

                    if (view.isNaming() && view.nameBoxBounds() != [&] { for (auto& [name, at] : view.panelBlocks()) if (name == "name box") return at.toNearestInt(); return torq::Rectangle<int>(); }())
                        faults.addIfNotAlreadyThere (state + ": the name box is not where the panel planned it");
                }

                window->setSize (WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
            };

            view.decrypt (clip, rate, "a recording with a long name 03");
            TestUtils::runUntil ([&view] { return view.getSearch() != nullptr && view.candidateCount() >= 5; }, 20000);
            look ("searching");
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            look ("ended");
            view.setTestModel (triedLines, {});
            look ("ended, the model's tries");
            const auto triedBefore = view.modelLinesShown();
            click (view.chainBounds (torq::jmax (0, view.getChainLength() - 2)).getCentre());
            look ("a step chosen");
            click (view.takeBounds().getCentre());
            look ("taken");
            view.setTestModel (triedLines, velvet);
            look ("taken, the model's tries and name");
            const auto triedAfter = view.modelLinesShown();
            const auto oneQuestion = view.isNaming() && has ("Use") == 1 && has ("No") == 0 && has ("name offered") == 1 && has ("KEEP IT") == 1
                                     && says ("name offered", "Velvet Hiss") && says ("name offered", "(" + velvet.category + ")");
            view.setTestModel (triedLines, longest);
            look ("taken, a long name offered");
            const auto categoryWhole = says ("name offered", "(" + longest.category + ")");
            view.typeName ("Cathedral Stack Pad");      // a factory patch's name: refused, with the reason
            view.saveName();
            look ("taken, a name refused");
            const auto refusedSaid = view.nameNote().isNotEmpty() && has ("name note") == 1;
            click (view.useNameBounds().getCentre());
            look ("taken, the model's name used");
            const auto usedName = view.isNaming() && view.nameTyped() == longest.name.substring (0, 40) && view.nameCategory() == longest.category
                                  && view.offeredName().name.isEmpty() && has ("Use") == 0;
            view.setTestModel (triedLines, velvet);
            view.notNow();
            look ("not now, a name offered");
            const auto afterNotNow = ! view.isNaming() && has ("Use") == 1 && has ("No") == 1 && has ("KEEP IT") == 0;
            click (view.refuseNameBounds().getCentre());
            const auto refusedGone = view.offeredName().name.isEmpty() && has ("Use") == 0;
            view.decrypt (clip, rate, "reese");
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            click (view.takeBounds().getCentre());
            view.typeName ("Panel Check");
            const auto saved = view.saveName();
            view.setTestModel (triedLines, {});
            look ("saved");
            DecryptedPatches::Store::use (nullptr, {});
            scratch.deleteRecursively();

            if (! oneQuestion)      faults.add ("after Take the model's name is not one line with Use in the name prompt");
            if (! categoryWhole)    faults.add ("a long name offered cut its category off");
            if (! refusedSaid)      faults.add ("a refused name's reason is not shown");
            if (! usedName)         faults.add ("Use did not put the model's name and category into the prompt");
            if (! afterNotNow)      faults.add ("after Not Now a name offered has not Use and No");
            if (! refusedGone)      faults.add ("No did not take the offer away");
            if (! saved)            faults.add ("the name was not saved");
            if (triedBefore != 3)   faults.add ("before Take only " + torq::String (triedBefore) + " of the model's three tries are shown");

            check (faults.isEmpty(),
                   "decrypt: in " + torq::String (states) + " states of the panel at 70 %, 100 % and 160 % (up to " + torq::String (blocksSeen) + " lines, bars and controls) nothing is over "
                   "anything else and nothing reaches outside the panel; the model's three tries show how each went in full (" + torq::String (triedBefore) + " of them before Take, "
                   + torq::String (triedAfter) + " with Take's name asked for); and after Take there is one question of a name, the model's a line in it with Use"
                   + (faults.isEmpty() ? torq::String() : " (failed: " + faults.joinIntoString ("; ") + ")"));
        }

        // Crowded text: the heading and its status never meet, the chain's hint fits its panel, and the lock labels on
        // the scope never print over each other, the one under the pointer always labelled.
        {
            view.decrypt (clip, rate, "reese");
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            auto apart = true, fits = true, unprinted = true, keyLabelled = true, under = false, ownRoom = true;
            float hint = 0.0f, room = 0.0f;
            int labelled = 0, candidates = 0, hits = 0;

            for (auto scale : { 0.7f, 1.0f, 1.6f })
            {
                window->setSize (torq::roundToInt (WaveSynthEditor::designWidth * scale), torq::roundToInt (WaveSynthEditor::designHeight * scale));
                apart = apart && ! view.headingBounds().isEmpty() && ! view.headingBounds().intersects (view.statusBounds())
                        && view.statusBounds().getWidth() <= view.panelTextWidth() + 0.5f;
                under = under || view.statusBounds().getY() > view.headingBounds().getY() + 4.0f;
                hint = view.chainHintWidth();
                room = view.panelTextWidth();
                fits = fits && view.getChainLength() > 0 && hint <= room;

                for (int h : { -2, 1, 7 })
                {
                    view.setHovered (h);
                    const auto labels = view.lockLabelBounds();
                    candidates = (int) labels.size();
                    labelled = 0;

                    for (size_t i = 0; i < labels.size(); ++i)
                    {
                        labelled += labels[i].isEmpty() ? 0 : 1;

                        for (size_t j = i + 1; j < labels.size(); ++j)
                            unprinted = unprinted && ! labels[i].intersects (labels[j]);
                    }

                    keyLabelled = keyLabelled && (torq::isPositiveAndBelow (h, (int) labels.size()) ? ! labels[(size_t) h].isEmpty() : labelled > 0);

                    // Each candidate has room of its own for its signature and the lock under it: every one labelled, none over another.
                    const auto rooms = view.candidateRooms();
                    ownRoom = ownRoom && labelled == candidates && rooms.size() == labels.size();

                    for (size_t i = 0; i < rooms.size(); ++i)
                    {
                        ownRoom = ownRoom && i < labels.size() && rooms[i].expanded (0.5f).contains (labels[i]);

                        for (size_t j = i + 1; j < rooms.size(); ++j)
                            ownRoom = ownRoom && ! rooms[i].intersects (rooms[j]);
                    }
                }
            }

            view.setHovered (-2);
            window->setSize (WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);

            // However close together they sit, a double-click on a candidate puts that one on the keys, not a neighbour.
            const auto& shownBest = view.getSearch()->getProgress().best;
            hits = 0;
            torq::StringArray missed;

            for (int i = 0; i < (int) shownBest.size(); ++i)
            {
                click (view.candidateCentre (i), 2);
                const auto hit = alikeButLevel (SignalConsole::capture (synth), shownBest[(size_t) i].patch);
                hits += hit ? 1 : 0;

                if (! hit)
                    missed.add (torq::String (i) + " (lock " + torq::String (shownBest[(size_t) i].lock, 1) + ", " + torq::String (view.candidateCentre (i).getDistanceFrom (view.candidateCentre (i == 0 ? 1 : i - 1)), 1)
                                + " points from its neighbour, the keys hold " + synth.getPatchName() + ")");
            }

            view.stop();
            const auto allHit = hits == (int) shownBest.size();
            check (apart && fits && unprinted && keyLabelled && allHit && ownRoom,
                   "decrypt: at 70 %, 100 % and 160 % the panel's heading and status never meet (the status " + torq::String (under ? "under" : "beside")
                       + " the heading here), the chain's hint fits (" + torq::String (hint, 0) + " of " + torq::String (room, 0) + " points), and no lock label on the scope "
                       "prints over another or over another candidate's signature, every candidate labelled (" + torq::String (labelled) + " of " + torq::String (candidates) + "); "
                       "a double-click on each candidate puts that one on the keys (" + torq::String (hits) + " of " + torq::String (candidates) + ")"
                       + (missed.isEmpty() ? torq::String() : " (missed: " + missed.joinIntoString ("; ") + ")"));
        }

        // The chain: a strip of tiles across the page and the same links as a path on the scope; links that differ enough
        // to hear, from a rough first match to the nearest; heard as they land when Audition is on.
        {
            const auto wasAudition = InstrumentKeys::getAudition();
            InstrumentKeys::setAudition (false);
            const auto playedBefore = view.linksPlayedAsTheyLanded();
            const auto bell = recordingOf ("Cold Bell", 57, 0.6, 1.5);     // its first looks are far from where it ends: a chain of several links
            view.decrypt (bell, rate, "bell");
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto silent = view.linksPlayedAsTheyLanded() == playedBefore;
            InstrumentKeys::setAudition (true);
            view.decrypt (bell, rate, "bell");
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            const auto length = view.getChainLength();
            const auto followed = view.linksPlayedAsTheyLanded() - playedBefore >= length && length >= 2;
            InstrumentKeys::setAudition (wasAudition);

            // Links differ by the threshold at least (the last may be nearer: the end always takes the last place), and the first is well under the last.
            auto apartEnough = true;
            torq::StringArray locks;

            for (int i = 0; i < length; ++i)
            {
                apartEnough = apartEnough && (i == 0 || i == length - 1 || view.chainMoved (i) >= linkApartDb);
                locks.add (torq::String (torq::roundToInt (view.chainLock (i))));
            }

            const auto farToNear = length >= 2 && view.chainLock (0) <= view.chainLock (length - 1) - 5.0f;

            // Every tile inside the strip, in order, and a node for each on the scope, at every size; with 20 links too.
            const auto placedAt = [&] (int links)
            {
                auto ok = view.getChainLength() == links && view.stripBounds().contains (view.playChainBounds()) && view.stripBounds().contains (view.signalTileBounds());

                for (auto scale : { 0.7f, 1.0f, 1.6f })
                {
                    window->setSize (torq::roundToInt (WaveSynthEditor::designWidth * scale), torq::roundToInt (WaveSynthEditor::designHeight * scale));

                    for (int i = 0; i < links; ++i)
                    {
                        const auto tile = view.chainBounds (i);
                        ok = ok && ! tile.isEmpty() && view.stripBounds().contains (tile) && tile.getWidth() >= 24.0f
                             && (i == 0 ? tile.getX() >= view.signalTileBounds().getRight() : tile.getX() >= view.chainBounds (i - 1).getRight())
                             && view.getLocalBounds().toFloat().contains (view.chainNode (i)) && ! view.stripBounds().contains (view.chainNode (i))
                             && (i == 0 || view.chainNode (i).getDistanceFrom (view.chainNode (i - 1)) > 8.0f);
                    }
                }

                window->setSize (WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
                return ok;
            };

            const auto tilesPlaced = placedAt (length);

            // A click on a tile or on its node plays that link, marks it and shows it in the panel; the signal's tile plays the signal.
            click (view.chainBounds (0).getCentre());
            const auto byTile = view.selectedStep() == 0 && view.heardStep() == 0 && view.stepChange (0).startsWith ("the first rough match");
            click (view.chainNode (length - 1));
            const auto byNode = view.selectedStep() == length - 1 && view.heardStep() == length - 1 && view.stepChange (length - 1).startsWith ("from step " + torq::String (length - 1));
            const auto said = view.stepChange (length - 1);
            click (view.signalTileBounds().getCentre());
            const auto signalHeard = view.heardStep() == -1;

            // Play marks the signal, then each link; a double-click on a node goes back to it: on the keys, the later links dropped, and Take keeps it.
            click (view.playChainBounds().getCentre());
            const auto playing = view.isPlayingChain() && view.heardStep() == -1;
            click (view.playChainBounds().getCentre());
            const auto stopped = ! view.isPlayingChain() && view.heardStep() == -2;
            click (view.chainNode (0), 2);
            const auto back = view.getChainLength() == 1 && view.keysStep() == 0 && view.selectedStep() == 0 && view.canGoAgain();
            const auto onKeysNow = SignalConsole::capture (synth);
            click (view.takeBounds().getCentre());
            const auto kept = alikeButLevel (SignalConsole::capture (synth), onKeysNow) && SignalConsole::addressOf (SignalConsole::capture (synth)) == SignalConsole::addressOf (onKeysNow);

            // Again's links follow on the same chain, each nearer than the one it went on from.
            view.again();
            TestUtils::runUntil ([&view] { return view.hasEnded(); }, 60000);
            auto appended = view.getChainLength() >= 1;

            for (int i = 1; i < view.getChainLength(); ++i)
                appended = appended && view.chainLock (i) > view.chainLock (i - 1);

            const auto afterAgain = view.getChainLength();
            view.addTestLinks (20 - view.getChainLength());
            const auto twenty = placedAt (20);
            view.stop();
            torq::StringArray chainFailed;
            if (! silent)                   chainFailed.add ("links were played as they landed with Audition off");
            if (! followed)                 chainFailed.add ("links were not played as they landed with Audition on");
            if (! apartEnough)              chainFailed.add ("two links were nearer than " + torq::String (linkApartDb, 1) + " dB in sound");
            if (! farToNear)                chainFailed.add ("the first link was not well under the last");
            if (! tilesPlaced || ! twenty)  chainFailed.add (torq::String ("a tile or a node was out of place") + (tilesPlaced ? " with 20 links" : ""));
            if (! byTile || ! byNode)       chainFailed.add ("a click on a tile or a node did not play, mark and show its link");
            if (! signalHeard)              chainFailed.add ("the signal's tile did not play the signal");
            if (! playing || ! stopped)     chainFailed.add ("Play did not mark the signal first, or did not stop");
            if (! back || ! kept)           chainFailed.add ("a double-click did not go back to the link, or Take did not keep it");
            if (! appended)                 chainFailed.add ("Again's links did not follow on, each nearer");
            check (chainFailed.isEmpty(),
                   "decrypt: the chain is a strip across the page (Play, the signal, a tile for each link) and a numbered path on the scope, every tile and node in place at "
                   "70 %, 100 % and 160 %, with 20 links too; its links run from a rough first match to the nearest (lock " + locks.joinIntoString (", ")
                       + " %), each " + torq::String (linkApartDb, 1) + " dB or more in sound from the one before; a click on a tile or node plays, marks and describes the link (\""
                       + said + "\"), a double-click goes back to it and Take keeps it, Again's links follow on (" + torq::String (afterAgain)
                       + " after it), and links are heard as they land only with Audition on"
                       + (chainFailed.isEmpty() ? torq::String() : " (failed: " + chainFailed.joinIntoString ("; ") + ")"));
        }

        // Until settled: the window's searches go on past 16 rounds while they come closer, and say when they no longer do.
        {
            Options settle;
            settle.untilSettled = true;
            settle.threads = 4;
            Search search (prepare (clip, rate), settle);
            const auto began = torq::Time::getMillisecondCounterHiRes();
            const auto end = search.runNow();
            const auto took = (torq::Time::getMillisecondCounterHiRes() - began) / 1000.0;
            Options fixed;
            fixed.threads = 4;
            Search plain (prepare (clip, rate), fixed);
            const auto sixteen = plain.runNow();
            check (end.finished && ! end.stopped && end.round >= 16 && end.round <= 64 && (end.noCloser || end.round == 64)
                       && sixteen.round == 16 && ! sixteen.noCloser && end.best.front().lock >= sixteen.best.front().lock,
                   "decrypt: a search until settled runs at least its 16 rounds, ends once six in a row come no closer (here after " + torq::String (end.round)
                       + " rounds and " + torq::String (took, 1) + " s, lock " + torq::String (end.best.front().lock, 1) + " % against "
                       + torq::String (sixteen.best.front().lock, 1) + " % at 16 rounds), and says so; a search of fixed rounds runs exactly 16");
        }

        // A sound dragged from inside the app (an open file in the Files panel): the app says it is one and hands over its audio.
        {
            view.stop();
            const torq::DragAndDropTarget::SourceDetails openFile ("openfile:0", nullptr, {}), other ("dockPanel:Files", nullptr, {});
            const auto unhooked = ! view.isInterestedInDragSource (openFile);
            SoundDrops::isSound = [] (const torq::var& d) { return d.toString() == "openfile:0"; };
            SoundDrops::soundOf = [&clip] (const torq::var&, double) -> std::optional<SoundDrops::Sound> { return SoundDrops::Sound { clip, rate, "Dropped", {}, {} }; };
            const auto wanted = view.isInterestedInDragSource (openFile) && ! view.isInterestedInDragSource (other);
            view.itemDropped (openFile);
            const auto searching = view.getSearch() != nullptr;
            view.stop();
            SoundDrops::isSound = nullptr;
            SoundDrops::soundOf = nullptr;
            InstrumentKeys::setAudition (auditionWas);
            check (unhooked && wanted && searching,
                   "decrypt: an open file dragged from the Files panel is taken and searched for, as a file from the Finder is; any other drag is not");
        }

        window->showView (0);
    }
}

namespace
{
    /** What a page holds once a search of a sound has ended: its target, its chain and its best. */
    struct Ended
    {
        int note = 0, held = 0, samples = 0, passes = 0, shownStep = 0, keysStep = 0;
        bool decays = false, playingChain = false;
        std::vector<torq::uint32> chain, twelve;
        torq::String heading;

        bool operator== (const Ended& o) const
        {
            return note == o.note && held == o.held && samples == o.samples && passes == o.passes && shownStep == o.shownStep && keysStep == o.keysStep
                   && decays == o.decays && playingChain == o.playingChain && chain == o.chain && twelve == o.twelve;
        }

        torq::String differsFrom (const Ended& o) const
        {
            torq::StringArray d;
            if (note != o.note || held != o.held || samples != o.samples || decays != o.decays) d.add ("the target");
            if (passes != o.passes)             d.add ("passes " + torq::String (passes) + " for " + torq::String (o.passes));
            if (shownStep != o.shownStep)       d.add ("a link still chosen");
            if (keysStep != o.keysStep)         d.add ("a link still on the keys");
            if (playingChain != o.playingChain) d.add ("the chain still playing");
            if (chain != o.chain)               d.add ("the chain (" + torq::String ((int) chain.size()) + " links for " + torq::String ((int) o.chain.size()) + ")");
            if (twelve != o.twelve)             d.add ("the best twelve");
            return d.joinIntoString (", ");
        }
    };

    Ended endedOf (DecryptView& view)
    {
        Ended e;
        const auto& t = view.getSearch()->getTarget();
        e.note = t.note;
        e.held = t.held;
        e.samples = t.audio.getNumSamples();
        e.decays = t.decays;
        e.passes = view.getPasses();
        e.shownStep = view.selectedStep();
        e.keysStep = view.keysStep();
        e.playingChain = view.isPlayingChain();

        for (int i = 0; i < view.getChainLength(); ++i)
            e.chain.push_back (view.chainAddress (i));

        for (auto& c : view.getSearch()->getProgress().best)
            e.twelve.push_back (c.address);

        return e;
    }

    /** A second, very different sound given to the page in every state a first sound can leave it in, by each way a
        sound arrives: the page must end as a fresh page given only the second sound does, and Stop must give back
        the patch from before the first sound (or the one taken). */
    void testSecondSound()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (false);
        const auto first = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
        const auto second = recordingOf ("Cold Bell", 69, 0.3, 0.9);

        // The second sound as a file, for the ways that read one (32-bit float, so it is the same sound).
        const auto file = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypt-second-" + torq::String (torq::Time::getMillisecondCounter()) + ".wav");
        {
            torq::WavAudioFormat wav;
            std::unique_ptr<torq::OutputStream> stream = std::make_unique<torq::FileOutputStream> (file);
            if (auto writer = wav.createWriterFor (stream, torq::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (32)
                                                               .withSampleFormat (torq::AudioFormatWriterOptions::SampleFormat::floatingPoint)))
                writer->writeFromAudioSampleBuffer (second, 0, second.getNumSamples());
        }

        struct Page
        {
            Page()
            {
                synth.setPlayConfigDetails (0, 2, rate, 512);
                synth.prepareToPlay (rate, 512);
                synth.loadPatch ("Cathedral Stack Pad");
                made.reset (synth.createEditorAndMakeActive());
                window = dynamic_cast<WaveSynthEditor*> (made.get());
                view = window != nullptr ? window->getDecryptView() : nullptr;

                if (view != nullptr)
                {
                    view->setMotion (false);
                    window->showView (2);
                }
            }

            Synth synth;
            std::unique_ptr<torq::AudioProcessorEditor> made;
            WaveSynthEditor* window = nullptr;
            DecryptView* view = nullptr;
        };

        const auto click = [] (DecryptView& view, torq::Point<float> at, int clicks = 1)
        {
            const auto event = torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), clicks, false);
            if (clicks == 2) view.mouseDoubleClick (event); else view.mouseDown (event);
        };

        const auto ended = [] (DecryptView& view) { TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000); };
        const auto candidates = [] (DecryptView& view) { TestUtils::runUntil ([&view] { return view.candidateCount() >= 5; }, 60000); };

        // A fresh page given only the second sound, from a patch: what every other page must end as.
        const auto freshFrom = [&] (const Patch* held, bool tablesOnly)
        {
            Page page;

            if (held != nullptr)
                SignalConsole::apply (page.synth, *held);

            if (tablesOnly)
                click (*page.view, page.view->tablesBounds().getCentre());

            page.view->decrypt (second, rate, "second");
            ended (*page.view);
            return endedOf (*page.view);
        };

        const auto fresh = freshFrom (nullptr, false);
        const auto again = freshFrom (nullptr, false);
        torq::StringArray wrong;

        if (! (fresh == again))
            wrong.add ("two fresh pages differ in " + again.differsFrom (fresh));

        struct State
        {
            torq::String name;
            std::function<void (Page&)> reach;
            int way = 0;                // 0 a clip given, 1 a file dropped, 2 a sound dragged from inside the app
            bool taken = false, tablesOnly = false;
        };

        const std::vector<State> states {
            { "a search just started", [&] (Page& p) { p.view->decrypt (first, rate, "first"); }, 1 },
            { "a search running with a candidate on the keys", [&] (Page& p) { p.view->decrypt (first, rate, "first"); candidates (*p.view); click (*p.view, p.view->candidateCentre (4), 2); }, 2 },
            { "a search running with an audition being rendered", [&] (Page& p) { p.view->decrypt (first, rate, "first"); candidates (*p.view); click (*p.view, p.view->candidateCentre (2)); }, 0 },
            { "a search ended", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); }, 1 },
            { "a link chosen", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); click (*p.view, p.view->chainBounds (0).getCentre()); }, 2 },
            { "a link gone back to, on the keys", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); click (*p.view, p.view->chainBounds (0).getCentre(), 2); }, 0 },
            { "the chain playing", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); click (*p.view, p.view->playChainBounds().getCentre()); }, 1 },
            { "after Stop", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); click (*p.view, p.view->stopBounds().getCentre()); }, 2 },
            { "after Again", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); p.view->again(); ended (*p.view); }, 0 },
            { "Again running", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); p.view->again(); }, 1 },
            { "after Take", [&] (Page& p) { p.view->decrypt (first, rate, "first"); ended (*p.view); click (*p.view, p.view->takeBounds().getCentre()); }, 2, true },
            { "Tables only from the factory on", [&] (Page& p) { click (*p.view, p.view->tablesBounds().getCentre()); p.view->decrypt (first, rate, "first"); ended (*p.view); }, 0, false, true },
        };

        const auto tablesFresh = freshFrom (nullptr, true);
        int same = 0;

        for (auto& state : states)
        {
            Page page;
            const auto before = SignalConsole::capture (page.synth);
            state.reach (page);
            const auto held = state.taken ? SignalConsole::capture (page.synth) : before;   // what Stop must give back
            const auto expected = state.taken ? freshFrom (&held, false) : state.tablesOnly ? tablesFresh : fresh;

            if (state.way == 1)
                page.view->filesDropped ({ file.getFullPathName() }, 0, 0);
            else if (state.way == 2)
            {
                SoundDrops::isSound = [] (const torq::var& d) { return d.toString() == "openfile:0"; };
                SoundDrops::soundOf = [&second] (const torq::var&, double) -> std::optional<SoundDrops::Sound> { return SoundDrops::Sound { second, rate, "second", {}, {} }; };
                page.view->itemDropped (torq::DragAndDropTarget::SourceDetails ("openfile:0", nullptr, {}));
                SoundDrops::isSound = nullptr;
                SoundDrops::soundOf = nullptr;
            }
            else
                page.view->decrypt (second, rate, "second");

            // At once: nothing of the first sound's chain, links or passes is left.
            const auto cleared = page.view->getPasses() == 1 && page.view->getChainLength() == 0 && page.view->selectedStep() == -1 && page.view->keysStep() == -1
                                 && ! page.view->isPlayingChain() && page.view->heardStep() == -2;
            ended (*page.view);
            TestUtils::runUntil ([] { return false; }, 300);   // a render made for the first sound, had it still been on its way, has arrived by now
            const auto got = endedOf (*page.view);
            const auto quiet = page.view->playsSinceSound() == 0;   // Audition is off: nothing was played, of the first sound least of all
            click (*page.view, page.view->stopBounds().getCentre());
            const auto givenBack = SignalConsole::addressOf (SignalConsole::capture (page.synth)) == SignalConsole::addressOf (held);

            if (got == expected && cleared && givenBack && quiet)
                ++same;
            else
                wrong.add (state.name + ": " + (got == expected ? torq::String() : "differs from a fresh page in " + got.differsFrom (expected) + "; ")
                           + (cleared ? "" : "the first sound's chain, links or passes were left when the second arrived; ")
                           + (quiet ? "" : torq::String (page.view->playsSinceSound()) + " sounds were played after the second arrived; ") + (givenBack ? "" : "Stop gave back another patch"));
        }

        // A second sound that can't be matched (silence): the page stays on the first, as it was, and says why.
        {
            Page page;
            page.view->decrypt (first, rate, "first");
            ended (*page.view);
            const auto was = endedOf (*page.view);
            torq::AudioBuffer<float> silence (2, 48000);
            silence.clear();
            const auto refused = ! page.view->decrypt (silence, rate, "nothing");

            if (! (refused && endedOf (*page.view) == was && page.view->refusal().contains ("nothing") && page.view->refusal().contains ("silent")))
                wrong.add ("a silent second sound: the page did not stay as it was and say why (it says \"" + page.view->refusal() + "\")");

            page.view->stop();
        }

        file.deleteFile();
        InstrumentKeys::setAudition (auditionWas);
        check (wrong.isEmpty(),
               "decrypt: a second, very different sound given to the page in " + torq::String ((int) states.size()) + " states (a search just started, running with a candidate on the keys "
               "or an audition being rendered, ended, a link chosen or gone back to, the chain playing, after Stop, after and during Again, after Take, Tables only on), as a clip, a "
               "dropped file and a sound dragged from inside the app, ends as a fresh page given only that sound does: the same target, chain (" + torq::String ((int) fresh.chain.size())
                   + " links) and best twelve, one pass, nothing chosen, and Stop gives back the patch from before the first sound, or the one taken (" + torq::String (same) + " of "
                   + torq::String ((int) states.size()) + " the same)" + (wrong.isEmpty() ? torq::String() : " (wrong: " + wrong.joinIntoString (" | ") + ")"));
    }
}

namespace
{
    /** Take, name, keep: the patch taken is saved under the name as one of the user's presets and listed under
        Decrypted; recalled, it is the same patch; it can be renamed and deleted; a name taken or empty is refused. */
    void testTakeAndName()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (false);
        const auto folder = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypted-" + torq::String (torq::Time::getMillisecondCounter()));
        const auto list = folder.getChildFile ("Synth Decrypted.xml");
        auto presets = std::make_unique<EffectPresets::Store> (folder.getChildFile ("Presets"));
        DecryptedPatches::Store::use (presets.get(), list);
        auto& store = DecryptedPatches::Store::shared;
        const torq::String key = BuiltInEffects::basicSynthId;
        torq::StringArray failed;

        {
            Synth synth;
            synth.setPlayConfigDetails (0, 2, rate, 512);
            synth.prepareToPlay (rate, 512);
            synth.loadPatch ("Cathedral Stack Pad");
            std::unique_ptr<torq::AudioProcessorEditor> made (synth.createEditorAndMakeActive());
            auto* window = dynamic_cast<WaveSynthEditor*> (made.get());
            auto& view = *window->getDecryptView();
            view.setMotion (false);
            window->showView (2);
            const auto click = [&view] (torq::Point<float> at)
            {
                view.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
            };
            const auto clip = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
            const auto takeOne = [&]
            {
                view.decrypt (clip, rate, "reese");
                TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000);
                click (view.takeBounds().getCentre());
            };

            // Take asks for a name, the Node name there; Not Now leaves the patch on the keys, unsaved.
            takeOne();
            const auto node = synth.getPatchName();
            if (! (view.isNaming() && node.startsWith ("Node ") && view.nameTyped() == node))
                failed.add ("Take did not ask for a name with the Node name in it");
            const auto unsaved = SignalConsole::addressOf (SignalConsole::capture (synth));
            click (view.notNowBounds().getCentre());
            if (view.isNaming() || ! store().names().isEmpty() || SignalConsole::addressOf (SignalConsole::capture (synth)) != unsaved || synth.getPatchName() != node)
                failed.add ("Not Now did not leave the patch on the keys, unsaved");

            // A name typed and saved: one of the user's presets, a Decrypted patch, and the synth's patch's name.
            takeOne();
            synth.setMacroName (0, "Grit");
            synth.setSampledTable (1, WaveTables::makeSampled (std::vector<float> ((size_t) (4 * WaveTables::Sampled::harmonics), 0.5f), 4, 110.0, "a table"));
            double trimmed = synth.getPresetValues().at ("ampLevel");   // not const: see the note where it is compared
            const auto guessed = view.nameCategory();
            const auto takenAt = view.getSearch()->getProgress().best.front().lock;
            view.typeName ("Night Reese");
            click (view.saveNameBounds().getCentre());
            const auto values = synth.getPresetValues();
            const auto texts = synth.getPresetTexts();
            if (! (! view.isNaming() && store().names() == torq::StringArray { "Night Reese" } && presets->getNames (key).contains ("Night Reese")
                   && synth.getPatchName() == "Night Reese" && view.nameNote().contains ("Night Reese")))
                failed.add ("a name saved did not make a preset and a Decrypted patch of that name");

            // Recalled from another patch: the same settings (the level trim among them), tables, macro names and name.
            synth.loadPatch ("Cold Bell");
            // Not const, and the store named in full: Microsoft's compiler stopped with an internal error in its
            // constant evaluator on "const auto x = store().load (...)", where store is a reference to a function.
            bool loadedIt = DecryptedPatches::Store::shared().load (synth, "night reese");
            double levelNow = synth.getPresetValues().at ("ampLevel");
            const bool sameLevel = std::memcmp (&levelNow, &trimmed, sizeof (double)) == 0;
            const auto recalled = loadedIt && synth.getPresetValues() == values && synth.getPresetTexts() == texts
                                  && sameLevel && synth.getMacroName (0) == "Grit"
                                  && synth.getSampledTable (1) != nullptr && synth.getSampledTable (1)->name == "a table" && synth.getPatchName() == "Night Reese";
            if (! recalled)
                failed.add ("the patch recalled is not the patch saved");

            // What the list keeps of it: the category guessed from the factory patch it grew from, the lock, the recording's name, the date.
            const auto kept = store().entry ("Night Reese");
            if (! (kept.has_value() && kept->category == guessed && kept->source == "reese" && kept->lock > 50.0f && torq::exactlyEqual (kept->lock, takenAt)
                   && (torq::Time::getCurrentTime() - kept->taken).inSeconds() < 120.0))
                failed.add ("the list did not keep the category guessed (" + guessed + "), the lock, the recording's name and the date");

            // A name taken asks before replacing; a factory patch's and an empty one are refused; Replace replaces, with the category chosen.
            const auto& categories = WaveSynth::patchCategories();
            const auto first = categories[0], second = categories[1], third = categories[2];
            takeOne();
            view.typeName ("night reese");
            const auto asked = ! view.saveName() && view.isAskingToReplace() && view.isNaming() && store().names().size() == 1;
            view.typeName ("Abyss Reese");
            const auto factoryRefused = ! view.saveName() && ! view.isAskingToReplace() && view.nameNote().contains ("factory");
            view.typeName ("  ");
            const auto emptyRefused = ! view.saveName() && view.nameNote().isNotEmpty() && view.isNaming();
            synth.setMacroName (0, "Grit");
            synth.setSampledTable (1, WaveTables::makeSampled (std::vector<float> ((size_t) (4 * WaveTables::Sampled::harmonics), 0.5f), 4, 110.0, "a table"));
            const auto takenAt2 = view.getSearch()->getProgress().best.front().lock;
            view.typeName ("Night Reese");
            view.chooseCategory (second);
            click (view.saveNameBounds().getCentre());     // asks
            const auto asksAgain = view.isAskingToReplace();
            click (view.saveNameBounds().getCentre());     // Replace
            if (! (asked && factoryRefused && emptyRefused && asksAgain && ! view.isNaming() && store().names().size() == 1 && store().entry ("Night Reese")->category == second))
                failed.add ("a taken, a factory or an empty name was not asked about or refused as it should be, or the category chosen was not kept");

            // Three more, in other categories and in none: the patch list's folder has a sub-menu for each category, then those with none.
            for (auto& [name, category] : std::vector<std::pair<torq::String, torq::String>> { { "Bell Thing", first }, { "Ash Lead", second }, { "Loose One", {} } })
            {
                takeOne();
                view.typeName (name);
                view.chooseCategory (category);
                view.saveName();
            }

            torq::StringArray folderOrder;

            for (auto& e : store().inFolderOrder())
                folderOrder.add (e.name);

            {
                auto ticked = false;
                const auto menu = WaveSynthEditor::decryptedMenu ("Night Reese", 100, 900, 901, ticked);
                torq::StringArray top, inSecond;
                torq::Array<int> ids;

                for (torq::PopupMenu::MenuItemIterator i (menu); i.next();)
                {
                    if (i.getItem().isSeparator)
                        continue;

                    top.add (i.getItem().text);

                    if (i.getItem().subMenu != nullptr)
                        for (torq::PopupMenu::MenuItemIterator j (*i.getItem().subMenu); j.next();)
                        {
                            ids.add (j.getItem().itemID);

                            if (i.getItem().text == second)
                                inSecond.add (j.getItem().text + (j.getItem().isTicked ? " (ticked)" : ""));
                        }
                    else if (i.getItem().itemID >= 100 && i.getItem().itemID < 900)
                        ids.add (i.getItem().itemID);
                }

                if (! (ticked && folderOrder == torq::StringArray { "Bell Thing", "Ash Lead", "Night Reese", "Loose One" } && top[0] == first && top[1] == second && top[2] == "Loose One"
                       && top[3].startsWith ("Rename") && top[4].startsWith ("Delete") && inSecond == torq::StringArray { "Ash Lead", "Night Reese (ticked)" }
                       && ids == torq::Array<int> { 100, 101, 102, 103 }))
                    failed.add ("the patch list's Decrypted folder is not by category, then those with none (" + top.joinIntoString (", ") + "; " + inSecond.joinIntoString (", ") + ")");
            }

            // The arrows, and the arrow keys, step through them in the folder's order.
            synth.loadPatch ("Cold Bell");
            synth.setBrowsingDecrypted (true);
            torq::StringArray stepped;

            for (int i = 0; i < 5; ++i)
                stepped.add (InstrumentKeys::stepSound (synth, window, 1));

            const auto steppedBack = InstrumentKeys::stepSound (synth, window, -1);
            if (! (stepped == torq::StringArray { "Bell Thing", "Ash Lead", "Night Reese", "Loose One", "Bell Thing" } && steppedBack == "Loose One" && synth.getPatchName() == "Loose One"))
                failed.add ("the arrows did not step through the Decrypted patches in the folder's order (" + stepped.joinIntoString (", ") + ", back to " + steppedBack + ")");

            // The Decrypted page: a row each, by name; a click puts one on the keys, a double-click loads it and shows the knobs.
            window->showView (3);
            auto& page = *window->getDecryptedView();
            const auto pageClick = [&page] (torq::Point<float> at, int clicks = 1, torq::ModifierKeys mods = {})
            {
                const auto event = torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, mods, 0.5f, 0, 0, 0, 0, &page, &page, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), clicks, false);
                if (clicks == 2) page.mouseDoubleClick (event); else page.mouseDown (event);
            };
            torq::StringArray listed;

            for (int i = 0; i < page.getNumRows(); ++i)
                listed.add (page.row (i).name + "/" + page.row (i).category);

            synth.loadPatch ("Cold Bell");
            pageClick (page.rowBounds (2).getCentre());
            const auto heardRow = synth.getPatchName() == "Loose One" && page.selected() == torq::StringArray { "Loose One" } && page.isVisible() && synth.isBrowsingDecrypted();
            pageClick (page.rowBounds (3).getCentre(), 2);
            const auto opened = synth.getPatchName() == "Night Reese" && ! page.isVisible() && synth.getMacroName (0) == "Grit";
            window->showView (3);
            page.select (0);
            page.step (1);
            const auto steppedRow = page.selected() == torq::StringArray { "Bell Thing" } && synth.getPatchName() == "Bell Thing";
            if (! (listed == torq::StringArray { "Ash Lead/" + second, "Bell Thing/" + first, "Loose One/", "Night Reese/" + second } && heardRow && opened && steppedRow))
                failed.add ("the Decrypted page did not list them, put a row clicked on the keys, open one double-clicked, or step (" + listed.joinIntoString (", ") + ")");

            // Sorted by a heading, and filtered.
            pageClick (page.headingBounds (DecryptedView::Column::category).getCentre());
            torq::StringArray byCategory;
            auto inOrder = page.sortedBy() == DecryptedView::Column::category;      // by category's name, those with none last
            for (int i = 0; i < page.getNumRows(); ++i)
            {
                byCategory.add (page.row (i).name + "/" + page.row (i).category);

                if (i > 0)
                {
                    const auto& a = page.row (i - 1).category;
                    const auto& b = page.row (i).category;
                    inOrder = inOrder && (b.isEmpty() || (a.isNotEmpty() && a.compareIgnoreCase (b) <= 0));
                }
            }
            page.setFilter ("bell");
            const auto filtered = page.getNumRows() == 1 && page.row (0).name == "Bell Thing";
            page.setFilter ({});
            page.sortBy (DecryptedView::Column::name);
            if (! (inOrder && byCategory.size() == 4 && filtered && page.getNumRows() == 4))
                failed.add ("the page did not sort by category or filter (" + byCategory.joinIntoString (", ") + ")");

            // Several rows selected and given a category at once; one given none.
            page.select (2);                                   // Loose One
            pageClick (page.rowBounds (0).getCentre(), 1, torq::ModifierKeys (torq::ModifierKeys::commandModifier));   // and Ash Lead
            const auto two = page.selected().size() == 2 && page.categoriseSelected (third) == 2 && store().entry ("Loose One")->category == third && store().entry ("Ash Lead")->category == third;
            page.select (1);
            const auto none = page.categoriseSelected ({}) == 1 && store().entry ("Bell Thing")->category.isEmpty() && page.categoriseSelected ("Not A Category") == 0;
            if (! (two && none))
                failed.add ("rows selected were not given a category together, or one could not be given none");

            // Rename on the page: an empty, a taken and a factory name refused; a new one renames it, and the synth's patch with it.
            store().load (synth, "Night Reese");
            page.select (3);
            const auto refusedNames = ! page.renameSelected ("") && ! page.renameSelected ("bell thing") && ! page.renameSelected ("Abyss Reese") && store().names().contains ("Night Reese");
            const auto renamed = page.renameSelected ("Dusk Reese") && store().names().contains ("Dusk Reese") && ! presets->getNames (key).contains ("Night Reese")
                                 && synth.getPatchName() == "Dusk Reese" && store().entry ("Dusk Reese")->category == second && torq::exactlyEqual (store().entry ("Dusk Reese")->lock, takenAt2);
            synth.loadPatch ("Cold Bell");
            bool renamedLoads = DecryptedPatches::Store::shared().load (synth, "Dusk Reese") && synth.getPatchName() == "Dusk Reese" && synth.getMacroName (0) == "Grit";
            const auto fromBrowser = ! window->renameDecrypted ("Dusk Reese", "ash lead") && window->renameDecrypted ("Dusk Reese", "Dusk Reese II") && window->renameDecrypted ("Dusk Reese II", "Dusk Reese");
            if (! (refusedNames && renamed && renamedLoads && fromBrowser))
                failed.add ("rename did not refuse an empty, taken or factory name, or did not rename and keep what the list holds");

            // The store read again, as after a restart: the same patches, categories, locks, recordings and dates, the same patch.
            const auto before = store().entries();
            auto again = std::make_unique<EffectPresets::Store> (folder.getChildFile ("Presets"));
            DecryptedPatches::Store::use (again.get(), list);
            synth.loadPatch ("Cold Bell");
            const auto after = store().entries();
            auto same = before.size() == after.size() && after.size() == 4;

            for (size_t i = 0; same && i < after.size(); ++i)
                same = before[i].name == after[i].name && before[i].category == after[i].category && before[i].source == after[i].source
                       && torq::exactlyEqual (before[i].lock, after[i].lock) && before[i].taken == after[i].taken;

            if (! (same && store().load (synth, "Dusk Reese") && synth.getMacroName (0) == "Grit" && synth.getSampledTable (1) != nullptr))
                failed.add ("the Decrypted patches did not survive the store being read again");

            // Delete on the page: gone from the list and from the presets; a preset deleted from the bar is no longer listed.
            page.refresh();
            page.select (1);    // Bell Thing
            pageClick (page.rowBounds (2).getCentre(), 1, torq::ModifierKeys (torq::ModifierKeys::shiftModifier));   // to Dusk Reese
            const auto deleted = page.selected().size() == 2 && page.deleteSelected() == 2 && store().names() == torq::StringArray { "Ash Lead", "Loose One" }
                                 && ! again->getNames (key).contains ("Dusk Reese") && page.getNumRows() == 2 && ! window->deleteDecrypted ("Dusk Reese");
            again->remove (key, "Ash Lead");
            if (! (deleted && store().names() == torq::StringArray { "Loose One" }))
                failed.add ("delete did not remove the patches, or a preset deleted from the bar was still listed");

            view.stop();
            DecryptedPatches::Store::use (nullptr, {});
        }

        folder.deleteRecursively();
        InstrumentKeys::setAudition (auditionWas);
        check (failed.isEmpty(),
               "decrypt: Take asks for a name with the Node name in it and a category guessed from the factory patch it grew from; Not Now leaves the patch on the keys unsaved; a name "
               "saves it as one of the user's presets and a Decrypted patch, with its category, lock, recording and date; recalled it is the same patch (settings, level trim, table, "
               "macro names, name); a taken name asks before replacing and a factory patch's or an empty one is refused; the patch list's Decrypted folder has them by category and the "
               "arrows step in that order; the Decrypted page lists them, puts a row clicked on the keys, opens one double-clicked, sorts, filters, gives several a category at once, "
               "renames (refusing an empty, taken or factory name) and deletes; the list survives the store being read again"
                   + (failed.isEmpty() ? torq::String() : " (failed: " + failed.joinIntoString ("; ") + ")"));
    }
}

void saveDecryptWindow (const torq::File& folder)
{
    folder.createDirectory();
    Theme::LookAndFeel look;
    torq::LookAndFeel::setDefaultLookAndFeel (&look);
    const torq::ScopeGuard clearLaf ([] { torq::LookAndFeel::setDefaultLookAndFeel (nullptr); });
    Theme::apply (Theme::make ("Dark", "Blue"));
    Synth synth;
    synth.setPlayConfigDetails (0, 2, rate, 512);
    synth.prepareToPlay (rate, 512);
    synth.loadPatch ("Cathedral Stack Pad");
    std::unique_ptr<torq::AudioProcessorEditor> made (synth.createEditorAndMakeActive());
    auto* window = dynamic_cast<WaveSynthEditor*> (made.get());

    if (window == nullptr || window->getDecryptView() == nullptr)
        return;

    auto& view = *window->getDecryptView();
    view.setMotion (false);
    window->showView (2);

    const auto save = [&] (const torq::String& name)
    {
        const auto image = window->createComponentSnapshot (window->getLocalBounds(), true, 2.0f);
        auto file = folder.getChildFile (name + ".png");
        file.deleteFile();
        torq::FileOutputStream out (file);
        torq::PNGImageFormat().writeImageToStream (image, out);
        std::cout << file.getFullPathName() << std::endl;
    };

    save ("decrypt-empty");

    // The user's own presets are left alone: what is saved here goes to a folder of its own.
    const auto scratch = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypt-pictures-" + torq::String (torq::Time::getMillisecondCounter()));
    EffectPresets::Store scratchPresets (scratch.getChildFile ("Presets"));
    DecryptedPatches::Store::use (&scratchPresets, scratch.getChildFile ("Synth Decrypted.xml"));
    window->showView (3);
    save ("decrypted-empty");
    window->showView (2);

    for (auto& [name, clip] : std::vector<std::pair<torq::String, torq::AudioBuffer<float>>> { { "reese", recordingOf ("Abyss Reese", 45, 0.8, 1.5) },
                                                                                               { "bell", recordingOf ("Cold Bell", 57, 0.6, 1.5) } })
    {
        view.decrypt (clip, rate, name);
        TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000);
        torq::StringArray locks;

        for (int i = 0; i < view.getChainLength(); ++i)
            locks.add (torq::String (view.chainLock (i), 1) + (i > 0 ? " (" + torq::String (view.chainMoved (i), 1) + " dB from the last)" : torq::String()));

        std::cout << name << ": " << view.getChainLength() << " links, lock " << locks.joinIntoString (", ") << std::endl;
        save ("decrypt-" + name + "-settled");
        const auto step = torq::jmax (0, view.getChainLength() - 2);
        const auto at = view.chainBounds (step).getCentre();
        view.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
        save ("decrypt-" + name + "-step");
        view.addTestLinks (20 - view.getChainLength());
        save ("decrypt-" + name + "-20-links");
        view.stop();
    }

    // Take: the name asked for; then two patches taken and named, and the patch list open on Decrypted.
    const auto clickAt = [&view] (torq::Point<float> at)
    {
        view.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
    };

    view.decrypt (recordingOf ("Cold Bell", 57, 0.6, 1.5), rate, "bell");
    TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000);
    clickAt (view.takeBounds().getCentre());
    view.typeName ("Glass Bell");
    view.saveName();
    view.decrypt (recordingOf ("Abyss Reese", 45, 0.8, 1.5), rate, "reese");
    TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000);
    {
        // What a model adds: three lines it tried, and after Take a name it offers, in the name's prompt.
        const torq::StringArray tried { "tried \"Enable additive texture\": kept, lock 71 to 78 %", "tried \"Broaden unison spread\": dropped, lock 70 % against 78 %",
                                        "tried \"Adjust noise character\": dropped, lock 64 % against 78 %" };
        Advisor::Name offered;
        offered.name = "Velvet Hiss";
        offered.category = WaveSynth::patchCategories()[3];
        view.setTestModel (tried, {});
        save ("decrypt-model-tried");
        clickAt (view.takeBounds().getCentre());
        save ("decrypt-name-prompt");
        view.setTestModel (tried, offered);
        save ("decrypt-name-prompt-model");
        window->setSize (WaveSynthEditor::designWidth * 7 / 10, WaveSynthEditor::designHeight * 7 / 10);
        save ("decrypt-name-prompt-model-70");
        window->setSize (WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
        clickAt (view.useNameBounds().getCentre());
        save ("decrypt-name-prompt-model-used");
        view.setTestModel (tried, offered);
        view.notNow();
        save ("decrypt-name-offered-after-not-now");
        view.useOfferedName (false);
        view.decrypt (recordingOf ("Abyss Reese", 45, 0.8, 1.5), rate, "reese");
        TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000);
        clickAt (view.takeBounds().getCentre());
    }

    view.typeName ("Night Reese");
    view.saveName();
    save ("decrypt-name-saved");

    // The Decrypted page: a dozen patches in several categories (ten more, made from factory patches for the picture), then one selected.
    {
        const auto& categories = WaveSynth::patchCategories();
        const std::vector<std::tuple<const char*, const char*, int, float, const char*, int>> more {
            { "Abyss Reese", "Low Tide", 1, 84.0f, "sub drone 03", 30 },        { "Warehouse Sub", "Cellar Floor", 0, 91.0f, "kick tail", 26 },
            { "Acid Corrosion", "Rust Line", 0, 78.0f, "303 take 2", 21 },      { "Concrete Pad", "Grey Morning", 3, 73.0f, "choir note", 19 },
            { "Black Pluck", "Koto Wire", 4, 88.0f, "koto", 15 },              { "Siren Burn", "Tower Call", 2, 69.0f, "alarm", 12 },
            { "Dub Chord Stab", "Smoke Stab", 5, 82.0f, "dub chord", 9 },       { "Bare Shiver", "Thin Air", -1, 64.0f, "wine glass", 6 },
            { "Abrasive Bray", "Horn Rasp", 2, 76.0f, "horn hit", 3 },            { "Cold Bell", "Frost Chime", -1, 93.0f, "music box", 1 },
        };

        for (auto& [factory, name, category, lock, source, daysAgo] : more)
        {
            synth.loadPatch (factory);
            DecryptedPatches::Entry facts;
            facts.category = category >= 0 && category < categories.size() ? categories[category] : torq::String();
            facts.lock = lock;
            facts.source = source;
            facts.taken = torq::Time::getCurrentTime() - torq::RelativeTime::days (daysAgo);
            DecryptedPatches::Store::shared().save (synth, name, false, facts);
        }

        window->ownPatchesChanged();
        window->showView (3);
        auto& page = *window->getDecryptedView();
        save ("decrypted-list");
        const auto at = page.rowBounds (4).getCentre();
        page.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &page, &page, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
        page.select (6, true);
        window->refresh();
        save ("decrypted-selected");
        page.sortBy (DecryptedView::Column::category);
        save ("decrypted-by-category");
    }

    // The patch list's Decrypted folder is a menu, which is not put up as a window here: it is printed, a category's patches in brackets.
    {
        auto ticked = false;
        const auto menu = WaveSynthEditor::decryptedMenu (synth.getPatchName(), 1, 900, 901, ticked);
        torq::StringArray items;

        for (torq::PopupMenu::MenuItemIterator i (menu); i.next();)
        {
            if (i.getItem().isSeparator)
            {
                items.add ("-");
                continue;
            }

            torq::StringArray inside;

            if (i.getItem().subMenu != nullptr)
                for (torq::PopupMenu::MenuItemIterator j (*i.getItem().subMenu); j.next();)
                    inside.add (j.getItem().text + (j.getItem().isTicked ? " (ticked)" : ""));

            items.add (i.getItem().text + (inside.isEmpty() ? torq::String (i.getItem().isTicked ? " (ticked)" : "") : " [" + inside.joinIntoString (", ") + "]"));
        }

        std::cout << "the patch list's Decrypted folder: " << items.joinIntoString (" | ") << std::endl;
    }

    DecryptedPatches::Store::use (nullptr, {});
    scratch.deleteRecursively();
}

namespace
{
    /** The synth's output as its audio thread makes it: blocks processed on a thread of their own, at the pace a
        sound card asks for them, and kept. What the page plays (the signal, a link, a candidate) is mixed in there. */
    struct Listener final : public torq::Thread
    {
        explicit Listener (Synth& s) : torq::Thread ("decrypt test audio"), synth (s)    { startThread(); }
        ~Listener() override                                                              { stopThread (2000); }

        void run() override
        {
            torq::AudioBuffer<float> block (2, 512);
            auto next = torq::Time::getMillisecondCounterHiRes();

            while (! threadShouldExit())
            {
                block.clear();
                torq::MidiBuffer midi;
                synth.processBlock (block, midi);
                {
                    const torq::ScopedLock sl (lock);
                    const auto* l = block.getReadPointer (0);
                    const auto* r = block.getReadPointer (1);

                    for (int i = 0; i < 512; ++i)
                        heard.push_back (0.5f * (l[i] + r[i]));
                }

                next += 512000.0 / rate;
                const auto wait = (int) (next - torq::Time::getMillisecondCounterHiRes());

                if (wait > 0)
                    torq::Thread::sleep (wait);
            }
        }

        size_t now() const                  { const torq::ScopedLock sl (lock); return heard.size(); }

        /** The loudest sample from a moment on. */
        float peakFrom (size_t from) const
        {
            const torq::ScopedLock sl (lock);
            float peak = 0.0f;

            for (auto i = from; i < heard.size(); ++i)
                peak = torq::jmax (peak, std::abs (heard[i]));

            return peak;
        }

        /** How like a sound what was heard from a moment on is, at its best within a fifth of a second: 1 the same. */
        float likeness (size_t from, const torq::AudioBuffer<float>& sound) const
        {
            const torq::ScopedLock sl (lock);
            const auto* s = sound.getReadPointer (0);
            const auto n = torq::jmin (sound.getNumSamples(), 24000);
            double energy = 0.0;

            for (int i = 0; i < n; ++i)
                energy += (double) s[i] * s[i];

            double best = 0.0;

            for (size_t lag = 0; lag < 9600 && from + lag + (size_t) n <= heard.size(); lag += 1)
            {
                double dot = 0.0, own = 0.0;

                for (int i = 0; i < n; i += 4)
                {
                    dot += (double) heard[from + lag + (size_t) i] * s[i];
                    own += (double) heard[from + lag + (size_t) i] * heard[from + lag + (size_t) i];
                }

                if (own > 1.0e-9)
                    best = torq::jmax (best, dot / std::sqrt (own * energy / 4.0));
            }

            return (float) best;
        }

        Synth& synth;
        mutable torq::CriticalSection lock;
        std::vector<float> heard;
    };

    /** A second sound, heard: after it is given to the page in each state a first sound leaves it in, with Audition on
        and the synth's audio running, its links are heard as they land, the middle of the scope plays the new signal
        (not the old one, not silence), and a link and a candidate clicked are heard. */
    void testSecondSoundHeard()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (true);
        const auto first = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
        const auto second = recordingOf ("Cold Bell", 69, 0.3, 0.9);
        const auto file = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypt-heard-" + torq::String (torq::Time::getMillisecondCounter()) + ".wav");
        {
            torq::WavAudioFormat wav;
            std::unique_ptr<torq::OutputStream> stream = std::make_unique<torq::FileOutputStream> (file);
            if (auto writer = wav.createWriterFor (stream, torq::AudioFormatWriterOptions{}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (32)
                                                               .withSampleFormat (torq::AudioFormatWriterOptions::SampleFormat::floatingPoint)))
                writer->writeFromAudioSampleBuffer (second, 0, second.getNumSamples());
        }

        const auto pump = [] (int ms) { TestUtils::runUntil ([] { return false; }, ms); };
        torq::StringArray wrong, figures;

        struct State
        {
            torq::String name;
            int way;        // 0 a clip given, 1 a file dropped, 2 a sound dragged from inside the app
            std::function<void (DecryptView&, const std::function<void (torq::Point<float>, int)>&)> reach;
        };

        const auto ended = [] (DecryptView& view) { TestUtils::runUntil ([&view] { return view.hasEnded(); }, 120000); };
        const auto candidates = [] (DecryptView& view) { TestUtils::runUntil ([&view] { return view.candidateCount() >= 5; }, 60000); };

        const std::vector<State> states {
            { "a search just started", 1, [&] (DecryptView& v, auto&) { v.decrypt (first, rate, "first"); } },
            { "running, a candidate on the keys", 2, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); candidates (v); click (v.candidateCentre (4), 2); } },
            { "running, an audition being rendered", 0, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); candidates (v); click (v.candidateCentre (2), 1); } },
            { "a search ended", 1, [&] (DecryptView& v, auto&) { v.decrypt (first, rate, "first"); ended (v); } },
            { "a link chosen", 2, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); ended (v); click (v.chainBounds (0).getCentre(), 1); } },
            { "a link gone back to", 0, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); ended (v); click (v.chainBounds (0).getCentre(), 2); } },
            { "the chain playing", 1, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); ended (v); click (v.playChainBounds().getCentre(), 1); pump (400); } },
            { "after Stop", 2, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); ended (v); click (v.stopBounds().getCentre(), 1); } },
            { "after Again", 0, [&] (DecryptView& v, auto&) { v.decrypt (first, rate, "first"); ended (v); v.again(); ended (v); } },
            { "Again running", 1, [&] (DecryptView& v, auto&) { v.decrypt (first, rate, "first"); ended (v); v.again(); } },
            { "after Take", 2, [&] (DecryptView& v, auto& click) { v.decrypt (first, rate, "first"); ended (v); click (v.takeBounds().getCentre(), 1); } },
        };

        for (auto& state : states)
        {
            Synth synth;
            synth.setPlayConfigDetails (0, 2, rate, 512);
            synth.prepareToPlay (rate, 512);
            synth.loadPatch ("Cathedral Stack Pad");
            std::unique_ptr<torq::AudioProcessorEditor> made (synth.createEditorAndMakeActive());
            auto* window = dynamic_cast<WaveSynthEditor*> (made.get());
            auto& view = *window->getDecryptView();
            view.setMotion (false);
            window->showView (2);
            const std::function<void (torq::Point<float>, int)> click = [&view] (torq::Point<float> at, int clicks)
            {
                const auto event = torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), clicks, false);
                if (clicks == 2) view.mouseDoubleClick (event); else view.mouseDown (event);
            };

            {
                Listener listener (synth);
                state.reach (view, click);
                pump (150);

                // The second sound arrives.
                const auto arrived = listener.now();

                if (state.way == 1)
                    view.filesDropped ({ file.getFullPathName() }, 0, 0);
                else if (state.way == 2)
                {
                    SoundDrops::isSound = [] (const torq::var& d) { return d.toString() == "openfile:0"; };
                    SoundDrops::soundOf = [&second] (const torq::var&, double) -> std::optional<SoundDrops::Sound> { return SoundDrops::Sound { second, rate, "second", {}, {} }; };
                    view.itemDropped (torq::DragAndDropTarget::SourceDetails ("openfile:0", nullptr, {}));
                    SoundDrops::isSound = nullptr;
                    SoundDrops::soundOf = nullptr;
                }
                else
                    view.decrypt (second, rate, "second");

                const auto isSecond = view.getSearch() != nullptr && view.getSearch()->getTarget().audio.getNumSamples() < 48000;
                ended (view);
                pump (1300);
                const auto landed = listener.peakFrom (arrived + 4800);          // links heard as they landed (the first tenth of a second may be the old sound's end)

                // The middle of the scope: the signal.
                pump (300);
                const auto atSignal = listener.now();
                click (view.candidateCentre (-1), 1);
                pump (1300);
                const auto& target = view.getSearch()->getTarget().audio;
                const auto signalPeak = listener.peakFrom (atSignal);
                const auto likeNew = listener.likeness (atSignal, target);

                // A link, then a candidate.
                const auto atLink = listener.now();
                click (view.chainBounds (0).getCentre(), 1);
                pump (1600);
                const auto linkPeak = listener.peakFrom (atLink);
                const auto atCandidate = listener.now();
                click (view.candidateCentre (0), 1);
                pump (1600);
                const auto candidatePeak = listener.peakFrom (atCandidate);

                figures.add (state.name + ": landing " + torq::String (landed, 2) + ", signal " + torq::String (signalPeak, 2) + " (like the new one " + torq::String (likeNew, 2)
                             + "), a link " + torq::String (linkPeak, 2) + ", a candidate " + torq::String (candidatePeak, 2));

                torq::StringArray silent;
                if (! isSecond)             silent.add ("the page is not on the second sound");
                if (landed < 0.1f)          silent.add ("no link was heard as it landed");
                if (signalPeak < 0.1f)      silent.add ("the signal was silent");
                else if (likeNew < 0.9f)    silent.add ("what the middle played was not the new signal (likeness " + torq::String (likeNew, 2) + ")");
                if (linkPeak < 0.1f)        silent.add ("a link clicked was silent");
                if (candidatePeak < 0.1f)   silent.add ("a candidate clicked was silent");

                if (! silent.isEmpty())
                    wrong.add (state.name + ": " + silent.joinIntoString (", "));

                view.stop();
            }
        }

        file.deleteFile();
        InstrumentKeys::setAudition (auditionWas);
        std::cout << "DECRYPT-HEARD " << figures.joinIntoString (" | ") << std::endl;
        check (wrong.isEmpty(),
               "decrypt: a second sound is heard: given to the page in " + torq::String ((int) states.size()) + " states with Audition on and the synth's audio running, its links are heard as they "
               "land, the middle of the scope plays the new signal (not the first, not silence), and a link and a candidate clicked are heard"
                   + (wrong.isEmpty() ? torq::String() : " (wrong: " + wrong.joinIntoString (" | ") + ")"));
    }
}

namespace
{
    /** The ways a second sound really arrives: a file of each kind the page takes, dropped; and what the app hands over
        for a sound dragged from inside it (longer than ten seconds, one or two channels, 44.1 or 96 kHz, or nothing).
        Each either starts a search of that sound, whose signal is then heard, or says why not. */
    void testSecondSoundRoutes()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (false);
        const auto first = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
        const auto folder = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-decrypt-routes-" + torq::String (torq::Time::getMillisecondCounter()));
        folder.createDirectory();

        // The bell at a rate, with so many channels, after some seconds of silence, in a file of some seconds.
        const auto bellAt = [] (double sampleRate, int channels, double silenceBefore, double seconds)
        {
            const auto bell = recordingOf ("Cold Bell", 69, 0.3, 0.9, sampleRate);
            torq::AudioBuffer<float> out (channels, (int) (seconds * sampleRate));
            out.clear();

            for (int ch = 0; ch < channels; ++ch)
                out.copyFrom (ch, (int) (silenceBefore * sampleRate), bell, torq::jmin (ch, bell.getNumChannels() - 1), 0,
                              torq::jmin (bell.getNumSamples(), out.getNumSamples() - (int) (silenceBefore * sampleRate)));

            return out;
        };

        const auto write = [&folder] (torq::AudioFormat& format, const torq::String& name, const torq::AudioBuffer<float>& audio, double sampleRate, int bits)
        {
            const auto file = folder.getChildFile (name);
            std::unique_ptr<torq::OutputStream> stream = std::make_unique<torq::FileOutputStream> (file);
            auto options = torq::AudioFormatWriterOptions{}.withSampleRate (sampleRate).withNumChannels (audio.getNumChannels()).withBitsPerSample (bits).withQualityOptionIndex (5);

            if (auto writer = format.createWriterFor (stream, options))
                writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());

            return file;
        };

        auto wav = std::make_unique<torq::WavAudioFormat>();
        auto aiff = std::make_unique<torq::AiffAudioFormat>();
        auto flac = std::make_unique<torq::FlacAudioFormat>();
        const auto plain = bellAt (48000.0, 2, 0.0, 0.9);
        const auto wavFile = write (*wav, "bell.wav", plain, 48000.0, 24);

        struct Dropped
        {
            torq::String what;
            torq::File file;
            bool taken;         // it must start a search; otherwise it must be refused, with the reason
        };

        std::vector<Dropped> files {
            { "wav", wavFile, true },
            { "aif", write (*aiff, "bell.aif", plain, 48000.0, 24), true },
            { "aiff", write (*aiff, "bell.aiff", plain, 48000.0, 16), true },
            { "flac", write (*flac, "bell.flac", plain, 48000.0, 24), true },
            { "wav at 44.1 kHz, one channel", write (*wav, "bell-441-mono.wav", bellAt (44100.0, 1, 0.0, 0.9), 44100.0, 16), true },
            { "wav at 96 kHz", write (*wav, "bell-96.wav", bellAt (96000.0, 2, 0.0, 0.9), 96000.0, 24), true },
            { "wav of 14 s, the note 3 s in", write (*wav, "bell-long.wav", bellAt (48000.0, 2, 3.0, 14.0), 48000.0, 16), true },
            { "wav of 14 s, the note 11 s in (past the ten seconds read)", write (*wav, "bell-late.wav", bellAt (48000.0, 2, 11.0, 14.0), 48000.0, 16), false },
        };

        if (const auto ffmpeg = Ffmpeg::find(); ffmpeg.existsAsFile())
        {
            const auto oggOut = folder.getChildFile ("bell.ogg");
            torq::ChildProcess enc;
            if (enc.start (torq::StringArray { ffmpeg.getFullPathName(), "-y", "-v", "error", "-i", wavFile.getFullPathName(),
                                               "-c:a", "vorbis", "-strict", "-2", "-b:a", "192k", oggOut.getFullPathName() })
                && enc.waitForProcessToFinish (20000) && oggOut.existsAsFile())
                files.push_back ({ "ogg", oggOut, true });
        }

        // The kinds the Mac reads: made from the wav by the system's converter, where it is there.
        if (torq::File ("/usr/bin/afconvert").existsAsFile())
            for (auto& [extension, arguments] : std::vector<std::pair<torq::String, torq::StringArray>> { { "m4a", { "-f", "m4af", "-d", "aac" } }, { "caf", { "-f", "caff", "-d", "LEI16" } } })
            {
                const auto out = folder.getChildFile ("bell." + extension);
                torq::ChildProcess convert;
                torq::StringArray command { "/usr/bin/afconvert" };
                command.addArray (arguments);
                command.add (wavFile.getFullPathName());
                command.add (out.getFullPathName());

                if (convert.start (command) && convert.waitForProcessToFinish (20000) && out.existsAsFile())
                    files.push_back ({ extension, out, true });
            }

        // An mp3 cannot be made here: a file that is not audio under that name, which must be refused.
        {
            const auto fake = folder.getChildFile ("not-audio.mp3");
            fake.replaceWithText ("this is not audio");
            files.push_back ({ "mp3 that is not audio", fake, false });
        }

        torq::StringArray wrong, took, refused;

        Synth synth;
        synth.setPlayConfigDetails (0, 2, rate, 512);
        synth.prepareToPlay (rate, 512);
        synth.loadPatch ("Cathedral Stack Pad");
        std::unique_ptr<torq::AudioProcessorEditor> made (synth.createEditorAndMakeActive());
        auto* window = dynamic_cast<WaveSynthEditor*> (made.get());
        auto& view = *window->getDecryptView();
        view.setMotion (false);
        window->showView (2);
        const auto click = [&view] (torq::Point<float> at)
        {
            view.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
        };

        {
            Listener listener (synth);

            // After the first sound is on the page: give it the second by `give`, and see that it took it and plays it, or refused it and says so.
            const auto tryOne = [&] (const torq::String& what, bool mustTake, const std::function<void()>& give)
            {
                view.decrypt (first, rate, "first");
                TestUtils::runUntil ([&view] { return view.candidateCount() >= 5; }, 60000);
                give();
                const auto& target = view.getSearch()->getTarget();
                const auto isBell = target.note == 69 && target.audio.getNumSamples() < 60000;

                if (isBell)
                {
                    TestUtils::runUntil ([] { return false; }, 200);
                    const auto at = listener.now();
                    click (view.candidateCentre (-1));
                    TestUtils::runUntil ([] { return false; }, 900);
                    const auto like = listener.likeness (at, target.audio);
                    took.add (what);

                    if (like < 0.9f || listener.peakFrom (at) < 0.1f)
                        wrong.add (what + ": taken, but its signal was not heard (peak " + torq::String (listener.peakFrom (at), 2) + ", likeness " + torq::String (like, 2) + ")");

                    if (! mustTake)
                        wrong.add (what + ": taken, though it should have been refused");
                }
                else
                {
                    refused.add (what + " (\"" + view.refusal() + "\")");

                    if (view.refusal().isEmpty())
                        wrong.add (what + ": not taken, and nothing said why");

                    if (mustTake)
                        wrong.add (what + ": refused (\"" + view.refusal() + "\")");
                }

                view.stop();
            };

            for (auto& f : files)
                tryOne ("a dropped " + f.what, f.taken, [&] { if (view.isInterestedInFileDrag ({ f.file.getFullPathName() })) view.filesDropped ({ f.file.getFullPathName() }, 0, 0); });

            // From inside the app: what its Files panel hands over for an open file, the first ten seconds at the file's rate and channels.
            const auto handOver = [&] (const torq::String& what, bool mustTake, std::optional<SoundDrops::Sound> sound)
            {
                tryOne ("dragged from inside the app, " + what, mustTake, [&]
                {
                    SoundDrops::isSound = [] (const torq::var& d) { return d.toString() == "openfile:0"; };
                    SoundDrops::soundOf = [&sound] (const torq::var&, double) { return sound; };
                    const torq::DragAndDropTarget::SourceDetails details ("openfile:0", nullptr, {});

                    if (view.isInterestedInDragSource (details))
                        view.itemDropped (details);

                    SoundDrops::isSound = nullptr;
                    SoundDrops::soundOf = nullptr;
                });
            };

            handOver ("two channels at 48 kHz", true, SoundDrops::Sound { bellAt (48000.0, 2, 0.0, 0.9), 48000.0, "bell", {}, {} });
            handOver ("one channel at 44.1 kHz", true, SoundDrops::Sound { bellAt (44100.0, 1, 0.0, 0.9), 44100.0, "bell", {}, {} });
            handOver ("two channels at 96 kHz", true, SoundDrops::Sound { bellAt (96000.0, 2, 0.0, 0.9), 96000.0, "bell", {}, {} });
            handOver ("the first ten seconds of a longer file, the note 3 s in", true, SoundDrops::Sound { bellAt (48000.0, 2, 3.0, 10.0), 48000.0, "bell", {}, {} });
            handOver ("ten seconds of silence (the note comes later)", false, SoundDrops::Sound { bellAt (48000.0, 2, 9.99, 10.0), 48000.0, "bell", {}, {} });
            handOver ("a file with no audio yet (nothing handed over)", false, std::nullopt);
        }

        folder.deleteRecursively();
        InstrumentKeys::setAudition (auditionWas);
        std::cout << "DECRYPT-ROUTES taken: " << took.joinIntoString ("; ") << " | refused: " << refused.joinIntoString ("; ") << std::endl;
        check (wrong.isEmpty(),
               "decrypt: a second sound by each real way in either starts a search whose signal is heard or says why not: " + torq::String (took.size()) + " taken and heard ("
                   + took.joinIntoString ("; ") + "), " + torq::String (refused.size()) + " refused with the reason (" + refused.joinIntoString ("; ") + ")"
                   + (wrong.isEmpty() ? torq::String() : " (wrong: " + wrong.joinIntoString (" | ") + ")"));
    }
}

namespace
{
    /** A model that does not answer, and does not give up when told to: for `blockMs` (or for ever, -1). */
    struct StuckModel final : public Advisor
    {
        explicit StuckModel (int ms) : blockMs (ms) {}

        Start start (const Brief&) override                    { stick(); return {}; }
        std::vector<Change> structure (const Brief&) override  { stick(); return {}; }
        Name name (const Brief&) override                      { stick(); return {}; }
        void cancel() override                                 { ++cancels; }

        void stick()
        {
            ++asked;
            release.wait (blockMs);
        }

        const int blockMs;
        std::atomic<int> asked { 0 }, cancels { 0 };
        torq::WaitableEvent release { true };
    };

    /** A server that takes a connection and a request and never answers. */
    struct SilentServer final : public torq::Thread
    {
        SilentServer() : torq::Thread ("decrypt test server")
        {
            for (port = 47311; port < 47411 && ! listener.createListener (port, "127.0.0.1"); ++port) {}
            startThread();
        }

        ~SilentServer() override
        {
            signalThreadShouldExit();
            listener.close();
            stopThread (2000);
        }

        void run() override
        {
            while (! threadShouldExit())
                if (auto* c = listener.waitForNextConnection())
                    held.add (c);       // kept open, never answered
        }

        int port = 0;
        torq::StreamingSocket listener;
        torq::OwnedArray<torq::StreamingSocket> held;
    };

    /** A model that is slow, down or hung never makes the page wait or go silent: a second and a third sound are
        taken at once and heard, auditions play while a name is being asked for, and the window closes at once. */
    void testModelStuck()
    {
        Theme::apply (Theme::make ("Dark", "Blue"));
        const auto auditionWas = InstrumentKeys::getAudition();
        InstrumentKeys::setAudition (true);
        torq::StringArray wrong, figures;
        const auto say = [&figures] (const torq::String& line) { figures.add (line); std::cout << "DECRYPT-MODEL " << line << std::endl; };
        const auto ms = [] (double from) { return torq::Time::getMillisecondCounterHiRes() - from; };

        // Ask Torq's own advisor, its server taking the request and never answering: told to give up, how long until it has.
        for (auto hears : { false, true })
        {
            SilentServer server;
            Ai::Settings settings;
            settings.enabled = true;
            settings.serverUrl = "http://127.0.0.1:" + torq::String (server.port) + "/v1";
            settings.model = "test";
            settings.hearClips = hears;
            const auto advisor = std::make_shared<Ai::DecryptAdvisor> (settings, torq::String());
            const auto clip = recordingOf ("Cold Bell", 69, 0.3, 0.9);
            torq::AudioBuffer<float> mono (1, clip.getNumSamples());
            mono.copyFrom (0, 0, clip, 0, 0, clip.getNumSamples());
            std::atomic<bool> done { false };
            std::thread asking ([&]
            {
                Advisor::Brief brief;
                brief.target = "a bell";
                brief.clip = &mono;
                advisor->start (brief);
                done = true;
            });
            TestUtils::runUntil ([] { return false; }, 700);
            const auto told = torq::Time::getMillisecondCounterHiRes();
            advisor->cancel();
            TestUtils::runUntil ([&done] { return done.load(); }, 6000);
            const auto took = ms (told);
            say (torq::String ("Ask Torq's advisor") + (hears ? ", hearing clips" : "") + ", its server silent: gave up " + (done ? torq::String (took, 0) + " ms after it was told to"
                                                                                                                                   : torq::String ("not within 6 s of being told to")));

            if (! done || took > 1500.0)
                wrong.add (torq::String ("Ask Torq's advisor") + (hears ? ", hearing clips," : "") + " did not give up when told to");

            server.signalThreadShouldExit();
            server.listener.close();
            server.held.clear();        // the request it may still have out ends
            asking.join();
        }

        // The page, its model stuck: for a minute, then for ever.
        const auto first = recordingOf ("Abyss Reese", 45, 0.8, 1.5);
        const auto second = recordingOf ("Cold Bell", 69, 0.3, 0.9);
        const auto third = recordingOf ("Black Pluck", 57, 0.4, 1.0);

        for (auto blockMs : { 60000, -1 })
        {
            const auto stuck = std::make_shared<StuckModel> (blockMs);
            setAdvisorMaker ([stuck] { return stuck; });
            const auto what = blockMs < 0 ? torq::String ("a model that never answers") : torq::String ("a model stuck for a minute");
            auto synth = std::make_unique<Synth>();
            synth->setPlayConfigDetails (0, 2, rate, 512);
            synth->prepareToPlay (rate, 512);
            synth->loadPatch ("Cathedral Stack Pad");
            std::unique_ptr<torq::AudioProcessorEditor> made (synth->createEditorAndMakeActive());
            auto* window = dynamic_cast<WaveSynthEditor*> (made.get());
            auto& view = *window->getDecryptView();
            view.setMotion (false);
            window->showView (2);
            const auto click = [&view] (torq::Point<float> at)
            {
                view.mouseDown (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 0.5f, 0, 0, 0, 0, &view, &view, torq::Time::getCurrentTime(), at, torq::Time::getCurrentTime(), 1, false));
            };
            torq::StringArray times;
            double slowest = 0.0, longestDrop = 0.0, closing = 0.0;

            {
                Listener listener (*synth);

                // How long until something is heard, from a moment in what was heard: milliseconds, or -1 if nothing within the limit.
                const auto heardAfter = [&] (size_t from, int limitMs)
                {
                    const auto began = torq::Time::getMillisecondCounterHiRes();
                    TestUtils::runUntil ([&] { return listener.peakFrom (from) > 0.1f; }, limitMs);
                    return listener.peakFrom (from) > 0.1f ? ms (began) : -1.0;
                };

                const auto note = [&] (const torq::String& name, double t)
                {
                    times.add (name + " " + (t < 0.0 ? torq::String ("never") : torq::String (t, 0) + " ms"));
                    slowest = t < 0.0 ? 1.0e9 : torq::jmax (slowest, t);
                };

                view.decrypt (first, rate, "first");
                TestUtils::runUntil ([&view] { return view.candidateCount() >= 5; }, 60000);

                for (auto* sound : { &second, &third })
                {
                    TestUtils::runUntil ([] { return false; }, 400);
                    const auto before = listener.now();
                    const auto began = torq::Time::getMillisecondCounterHiRes();
                    view.decrypt (*sound, rate, sound == &second ? "second" : "third");
                    const auto drop = ms (began);
                    longestDrop = torq::jmax (longestDrop, drop);
                    times.add (torq::String (sound == &second ? "the second" : "the third") + " sound taken in " + torq::String (drop, 0) + " ms");
                    note ("a link as it landed", heardAfter (before + 4800, 4000));
                    TestUtils::runUntil ([&view] { return view.candidateCount() >= 5 && view.getChainLength() > 0; }, 20000);
                    TestUtils::runUntil ([] { return false; }, 1200);
                    auto at = listener.now();
                    click (view.candidateCentre (-1));
                    note ("the signal", heardAfter (at, 3000));
                    TestUtils::runUntil ([] { return false; }, 1200);
                    at = listener.now();
                    click (view.chainBounds (0).getCentre());
                    note ("a link clicked", heardAfter (at, 3000));
                    TestUtils::runUntil ([] { return false; }, 1200);
                    at = listener.now();
                    click (view.candidateCentre (0));
                    note ("a candidate clicked", heardAfter (at, 3000));
                }

                // Take: a name is asked of the model, which does not answer; a candidate clicked is heard all the same.
                TestUtils::runUntil ([] { return false; }, 1200);
                click (view.takeBounds().getCentre());
                TestUtils::runUntil ([] { return false; }, 1200);
                const auto at = listener.now();
                click (view.candidateCentre (1));
                note ("a candidate clicked while a name is asked for", heardAfter (at, 3000));
            }

            // The window closed with the model's answers still awaited.
            {
                const auto began = torq::Time::getMillisecondCounterHiRes();
                made.reset();
                synth.reset();
                closing = ms (began);
            }

            say (what + ": " + times.joinIntoString (", ") + "; the window closed in " + torq::String (closing, 0) + " ms");

            if (longestDrop > 1000.0)   wrong.add (what + ": a new sound took " + torq::String (longestDrop, 0) + " ms to be taken (the page waited on the model)");
            if (slowest > 2000.0)       wrong.add (what + ": something was not heard within two seconds");
            if (closing > 1500.0)       wrong.add (what + ": the window took " + torq::String (closing, 0) + " ms to close");

            setAdvisorMaker (nullptr);

            if (blockMs > 0)
                stuck->release.signal();    // its calls end; one that never answers is left as it is
        }

        InstrumentKeys::setAudition (auditionWas);
        check (wrong.isEmpty(),
               "decrypt: a model that is slow, down or hung never makes the page wait or go silent: Ask Torq's advisor gives up when it is told to; with a model stuck for a minute and one "
               "that never answers, a second and a third sound are taken at once, their links, signal, a link and a candidate clicked are heard within two seconds, auditions play while a "
               "name is asked for, and the window closes at once" + (wrong.isEmpty() ? torq::String() : " (wrong: " + wrong.joinIntoString (" | ") + ")"));
    }
}

void runDecryptHeardTests()
{
    testDecryptVariety();
    testDecryptChords();
    testSecondSoundHeard();
    testSecondSoundRoutes();
    testModelStuck();
}

void runDecryptRepeatableTest()
{
    testRepeatable();
}

void runDecryptModelTests()
{
    testModelStuck();
}

void runDecryptWindowTests()
{
    testWindow();
    testSecondSound();
    testTakeAndName();
}

void runDecryptTests()
{
    testThreshold();
    testModel();
    testWindow();
    testSecondSound();
    testTakeAndName();
    testLevel();
    testDecay();
    testPrepare();
    testRepeatable();
    testStopAndLoad();
    testSearch();
}

int runDecryptEval (const torq::String& url, const torq::String& model, const torq::String& key)
{
    using namespace Decrypt;
    Ai::Settings settings;
    settings.enabled = true;
    settings.serverUrl = url;
    settings.model = model;
    double aloneLock = 0.0, helpedLock = 0.0, aloneSeconds = 0.0, helpedSeconds = 0.0;
    int n = 0, better = 0, worse = 0, kept = 0, proposed = 0, unfinished = 0;

    for (auto& c : simpleCases)
    {
        if (! isFactoryPatch (c.name))
            continue;

        const torq::String name (c.name);
        const auto target = prepare (recordingOf (name, c.note, 0.8, 1.5), rate);
        const auto run = [&] (std::shared_ptr<Advisor> advisor)
        {
            Options options;
            options.leaveOut.add (name);
            options.words = "a " + torq::String (c.category).toLowerCase();
            options.advisor = std::move (advisor);
            Search search (target, options);
            return search.runNow();
        };

        const auto alone = run (nullptr);
        const auto helped = run (std::make_shared<Ai::DecryptAdvisor> (settings, key));

        if (alone.best.empty() || helped.best.empty() || ! helped.finished)
        {
            ++unfinished;
            std::printf ("%-18s no result\n", name.toRawUTF8());
            continue;
        }

        ++n;
        const auto a = alone.best.front().lock, h = helped.best.front().lock;
        aloneLock += a; helpedLock += h; aloneSeconds += alone.seconds; helpedSeconds += helped.seconds;
        better += h > a + 0.05f ? 1 : 0;
        worse += h < a - 0.05f ? 1 : 0;

        for (auto& line : helped.model)
        {
            proposed += line.startsWith ("tried") ? 1 : 0;
            kept += line.contains (": kept") ? 1 : 0;
        }

        std::printf ("%-18s alone %5.1f %% (%4.1f s)  with the model %5.1f %% (%4.1f s), from %s\n", name.toRawUTF8(), a, alone.seconds, h, helped.seconds,
                     helped.best.front().from.toRawUTF8());

        for (auto& line : helped.model)
            std::printf ("    %s\n", line.toRawUTF8());
    }

    if (n > 0)
        std::printf ("DECRYPT-EVAL %d clips: mean lock %.1f %% alone, %.1f %% with the model; better on %d, worse on %d; %d of %d proposals kept; "
                     "mean time %.1f s alone, %.1f s with the model\n",
                     n, aloneLock / n, helpedLock / n, better, worse, kept, proposed, aloneSeconds / n, helpedSeconds / n);

    return unfinished == 0 ? 0 : 1;
}

int runDecryptMeasure()
{
    // The two sets of the search test, both ways, with their times: for tuning the search.
    for (auto settled : { false, true })
        for (auto* set : { &simpleCases, &complexCases })
        {
            const auto r = decryptSet (*set, settled, set == &simpleCases ? foundWithin : complexWithin);
            std::printf ("%s, %s: furthest %.2f dB, mean lock %.1f %%, %d of 10 within, at most %d rounds, mean %.1f s, longest %.1f s\n",
                         set == &simpleCases ? "simple" : "complex", settled ? "until settled" : "16 rounds", r.worst, r.meanLock, r.within,
                         r.mostRounds, r.meanSeconds, r.longest);

            for (auto& line : r.lines)
                std::printf ("    %s\n", line.toRawUTF8());
        }

    return 0;
}

int runDecryptFile (const torq::String& path)
{
    torq::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<torq::AudioFormatReader> reader (formats.createReaderFor (torq::File (path)));

    if (reader == nullptr)
    {
        std::cout << "can't read " << path << std::endl;
        return 1;
    }

    const auto length = (int) torq::jmin (reader->lengthInSamples, (torq::int64) (reader->sampleRate * 10.0));
    torq::AudioBuffer<float> audio ((int) torq::jmin (2u, reader->numChannels), length);
    reader->read (&audio, 0, length, 0, true, audio.getNumChannels() > 1);
    auto target = Decrypt::prepare (audio, reader->sampleRate);

    if (target.problem.isNotEmpty())
    {
        std::cout << "refused: " << target.problem << std::endl;
        return 1;
    }

    std::cout << Decrypt::describe (target) << std::endl;
    Decrypt::Options options;
    options.untilSettled = true;
    Decrypt::Search search (std::move (target), options);
    int shown = -1;
    const auto end = search.runNow ([&]
    {
        const auto p = search.getProgress();

        if (p.round != shown && ! p.best.empty())
        {
            shown = p.round;
            std::cout << "round " << p.round << ": lock " << torq::String (p.best.front().lock, 2) << " %, " << torq::String (p.best.front().distance.total, 2)
                      << " dB, from " << p.best.front().from << "  [" << p.stage << "]" << std::endl;
        }

        return false;
    });
    std::cout << "ended: " << end.stage << ", lock " << torq::String (end.best.front().lock, 2) << " %, " << torq::String (end.best.front().distance.total, 2)
              << " dB, " << torq::String (end.seconds, 1) << " s" << std::endl;
    return 0;
}
