#include <torq/TorqHeader.h>
#include "../Source/AudioEngine.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/InstrumentKeys.h"
#include "../Source/SwarmGuitar.h"
#include "../Source/SwarmGuitarEditor.h"
#include "../Source/Theme.h"
#include "TestUtils.h"
#include "SwarmGuitarTests.h"
#include "ClickCheck.h"

namespace
{
    using TestUtils::check;
    using Swarm = BuiltInEffects::SwarmGuitarProcessor;

    constexpr double rate = 48000.0;

    struct Event { double when; torq::MidiMessage message; };

    Event on (double when, int note, float velocity = 1.0f)   { return { when, torq::MidiMessage::noteOn (1, note, velocity) }; }
    Event off (double when, int note)                         { return { when, torq::MidiMessage::noteOff (1, note) }; }

    /** Plays the events for seconds in blocks of blockSize, from a fresh start. */
    torq::AudioBuffer<float> play (Swarm& guitar, const std::vector<Event>& events, double seconds, int blockSize = 512)
    {
        guitar.prepareToPlay (rate, blockSize);
        const auto total = (int) (seconds * rate);
        torq::AudioBuffer<float> out (2, total), block (2, blockSize);

        for (int at = 0; at < total; at += blockSize)
        {
            const auto n = torq::jmin (blockSize, total - at);
            torq::MidiBuffer midi;

            for (auto& e : events)
                if (const auto sample = (int) (e.when * rate); sample >= at && sample < at + n)
                    midi.addEvent (e.message, sample - at);

            block.setSize (2, n, false, false, true);
            guitar.processBlock (block, midi);

            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, at, block, ch, 0, n);
        }

        return out;
    }

    void set (Swarm& guitar, const torq::String& id, float plain)
    {
        for (auto* p : guitar.getParameters())
            if (auto* hosted = dynamic_cast<torq::AudioProcessorParameterWithID*> (p); hosted != nullptr && hosted->paramID == id)
            {
                if (auto* ranged = dynamic_cast<torq::RangedAudioParameter*> (p))
                    p->setValueNotifyingHost (ranged->convertTo0to1 (plain));

                return;
            }

        jassertfalse;
    }

    void defaults (Swarm& guitar)
    {
        for (auto* p : guitar.getParameters())
            p->setValueNotifyingHost (p->getDefaultValue());
    }

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int c = 0; c < a.getNumChannels(); ++c)
            if (std::memcmp (a.getReadPointer (c), b.getReadPointer (c), sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;

        return true;
    }

    /** The pitch of channel 0 over a stretch, from its autocorrelation's peak nearest the period expected. */
    double pitchOf (const torq::AudioBuffer<float>& audio, int from, int length, double expectedHz)
    {
        const auto* x = audio.getReadPointer (0) + from;
        const auto around = rate / expectedHz;

        auto correlation = [&] (int lag)
        {
            double sum = 0.0;

            for (int i = 0; i + lag < length; ++i)
                sum += (double) x[i] * x[i + lag];

            return sum;
        };

        int best = (int) around;
        double most = -1.0e30;

        for (int lag = (int) (around * 0.94); lag <= (int) (around * 1.06) + 1; ++lag)
            if (const auto c = correlation (lag); c > most)
            {
                most = c;
                best = lag;
            }

        const auto before = correlation (best - 1), after = correlation (best + 1);
        const auto shift = 0.5 * (before - after) / (before - 2.0 * most + after);
        return rate / (best + shift);
    }

    double centsOff (double hz, double wanted)     { return 1200.0 * std::log2 (hz / wanted); }

    float largestJump (const torq::AudioBuffer<float>& audio, int from, int length)
    {
        float jump = 0.0f;

        for (int c = 0; c < audio.getNumChannels(); ++c)
            for (int i = torq::jmax (1, from); i < from + length; ++i)
                jump = torq::jmax (jump, std::abs (audio.getSample (c, i) - audio.getSample (c, i - 1)));

        return jump;
    }

    float rms (const torq::AudioBuffer<float>& audio, double fromSeconds, double seconds)
    {
        return audio.getRMSLevel (0, (int) (fromSeconds * rate), (int) (seconds * rate));
    }

    /** How many times channel 0 rises through 0 over a stretch: a sawtooth's cycles. */
    int risings (const torq::AudioBuffer<float>& audio, double fromSeconds, double seconds)
    {
        const auto* x = audio.getReadPointer (0);
        int count = 0;

        for (auto i = torq::jmax (1, (int) (fromSeconds * rate)); i < (int) ((fromSeconds + seconds) * rate); ++i)
            count += x[i - 1] < 0.0f && x[i] >= 0.0f ? 1 : 0;

        return count;
    }

    /** How alike channel 0 is to itself a period later (1 the same, near 0 nothing alike): how much one pitch it is. */
    double periodicity (const torq::AudioBuffer<float>& audio, double fromSeconds, double seconds, double hz)
    {
        const auto* x = audio.getReadPointer (0) + (int) (fromSeconds * rate);
        const auto length = (int) (seconds * rate), lag = torq::roundToInt (rate / hz);
        double together = 0.0, alone = 0.0;

        for (int i = 0; i + lag < length; ++i)
        {
            together += (double) x[i] * x[i + lag];
            alone += (double) x[i] * x[i];
        }

        return alone > 0.0 ? together / alone : 0.0;
    }

    /** As it comes, then playing a swarm: no amp, one guitar, the filter wide open, no drift. */
    void swarm (Swarm& guitar)
    {
        defaults (guitar);
        set (guitar, "source", 1.0f);
        set (guitar, "amp", 2.0f);
        set (guitar, "layers", 1.0f);
        set (guitar, "drift", 0.0f);
        set (guitar, "detune", 0.0f);
        set (guitar, "cutoff", 18000.0f);
        set (guitar, "resonance", 0.0f);
        set (guitar, "filterEnv", 0.0f);
        set (guitar, "brightness", 100.0f);
    }
}

void runSwarmGuitarTests (AudioEngine& engine)
{

    torq::PluginDescription description;

    for (auto& d : BuiltInEffects::getDescriptions())
        if (d.fileOrIdentifier == BuiltInEffects::swarmGuitarId)
            description = d;

    torq::String error;
    auto instance = engine.pluginFormatManager.createPluginInstance (description, rate, 512, error);
    auto* guitar = dynamic_cast<Swarm*> (instance.get());

    check (guitar != nullptr && error.isEmpty() && description.isInstrument && description.numInputChannels == 0 && description.name == "StringSwarm"
               && guitar->acceptsMidi() && guitar->getTotalNumInputChannels() == 0 && guitar->getTotalNumOutputChannels() == 2
               && guitar->getParameters().size() == 29,
           "stringswarm: made from its description, an instrument with no audio input, a stereo output and 29 parameters");

    if (guitar == nullptr)
        return;

    // Every string on the played note: Three Octaves on six strings is two an octave down, three on the note and one an octave up.
    {
        torq::Array<int> three, low, unison;

        for (int s = 0; s < 6; ++s)
        {
            three.add (Swarm::octaveOf (2, s, 6));
            low.add (Swarm::octaveOf (1, s, 6));
            unison.add (Swarm::octaveOf (0, s, 6));
        }

        check (three == torq::Array<int> { -12, -12, 0, 0, 0, 12 } && low == torq::Array<int> { -12, -12, 0, 0, 0, 0 } && unison == torq::Array<int> { 0, 0, 0, 0, 0, 0 },
               "stringswarm: six strings tuned Unison are all on the note; Low Octave puts two an octave down; Three Octaves two down, three on the note and one up");
    }

    // In tune: one string, no amp, is at the note's pitch.
    {
        defaults (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "layers", 1.0f);
        set (*guitar, "detune", 0.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "amp", 2.0f);

        double worst = 0.0;
        torq::StringArray found;

        for (auto [note, hz] : { std::pair { 33, 55.0 }, std::pair { 45, 110.0 }, std::pair { 57, 220.0 }, std::pair { 69, 440.0 }, std::pair { 81, 880.0 } })
        {
            const auto out = play (*guitar, { on (0.0, note) }, 1.0);
            const auto cents = centsOff (pitchOf (out, (int) (0.3 * rate), (int) (0.5 * rate), hz), hz);
            worst = std::isfinite (cents) ? torq::jmax (worst, std::abs (cents)) : 1.0e9;
            found.add (torq::String (cents, 1));
        }

        check (worst < 3.0, "stringswarm: one string with no amp is in tune from A1 to A5, within " + torq::String (worst, 1) + " cents (" + found.joinIntoString (", ") + ")");
    }

    // As it comes: loud enough, not clipping, the two guitars apart in stereo; one guitar is in the middle.
    defaults (*guitar);
    const auto chord = std::vector<Event> { on (0.0, 38), on (0.0, 45), off (1.0, 38), off (1.0, 45) };
    const auto asItComes = play (*guitar, chord, 2.0);

    {
        const auto peak = torq::Decibels::gainToDecibels (asItComes.getMagnitude (0, asItComes.getNumSamples()));
        auto apart = false;

        for (int i = 0; i < asItComes.getNumSamples() && ! apart; ++i)
            apart = ! torq::exactlyEqual (asItComes.getSample (0, i), asItComes.getSample (1, i));

        set (*guitar, "layers", 1.0f);
        const auto one = play (*guitar, chord, 1.0);
        auto middle = true;

        for (int i = 0; i < one.getNumSamples(); ++i)
            middle = middle && torq::exactlyEqual (one.getSample (0, i), one.getSample (1, i));

        check (peak > -24.0f && peak < -1.0f && apart && middle && one.getMagnitude (0, one.getNumSamples()) > 0.05f,
               "stringswarm: as it comes, a D and A held a second peak at " + torq::String (peak, 1) + " dB, its two guitars different left and right; one guitar is the same on both");
    }

    // The same twice and at any block size, strummed again and again as well.
    {
        defaults (*guitar);
        set (*guitar, "strumRate", 9.0f);
        const auto a = play (*guitar, chord, 1.5), b = play (*guitar, chord, 1.5), small = play (*guitar, chord, 1.5, 64), odd = play (*guitar, chord, 1.5, 37);
        check (same (a, b) && same (a, small) && same (a, odd), "stringswarm: a part renders the same twice and in blocks of 512, 64 and 37, with Strum Rate on");
    }

    // Strum Rate keeps it going: with a short sustain, a held note has died away two seconds in unless it is strummed again.
    {
        defaults (*guitar);
        set (*guitar, "sustain", 0.3f);
        const auto once = play (*guitar, { on (0.0, 45) }, 3.0);
        set (*guitar, "strumRate", 8.0f);
        const auto again = play (*guitar, { on (0.0, 45) }, 3.0);
        const auto quiet = rms (once, 2.0, 1.0), loud = rms (again, 2.0, 1.0);
        check (loud > 0.02f && quiet < loud * 0.05f,
               "stringswarm: with a 0.3 s sustain a held note is at " + torq::String (quiet, 4) + " RMS two seconds in, and at " + torq::String (loud, 3) + " strummed 8 times a second");
    }

    // Let go, a note is damped over the release; held, it rings on.
    {
        defaults (*guitar);
        const auto held = play (*guitar, { on (0.0, 45) }, 2.0), let = play (*guitar, { on (0.0, 45), off (0.5, 45) }, 2.0);
        const auto ringing = rms (held, 1.2, 0.5), damped = rms (let, 1.2, 0.5);
        check (ringing > 0.02f && damped < ringing * 0.01f && guitar->getNumSounding() == 0,
               "stringswarm: a held note rings on (" + torq::String (ringing, 3) + " RMS after 1.2 s); let go at 0.5 s it is damped to " + torq::String (damped, 5) + " and its voice is free");
    }

    // Nothing stops dead: All Sound Off in the middle of a fuzzed chord moves the output no more a sample than
    // the playing did, and it is silent 100 ms on.
    {
        defaults (*guitar);
        const auto cut = play (*guitar, { on (0.0, 38), on (0.0, 45), on (0.0, 50), { 0.5, torq::MidiMessage::allSoundOff (1) } }, 1.0);
        const auto at = (int) (0.5 * rate);
        const auto playing = largestJump (cut, at - (int) (0.2 * rate), (int) (0.2 * rate)), stopping = largestJump (cut, at, (int) (0.1 * rate));
        const auto after = cut.getMagnitude (at + (int) (0.1 * rate), (int) (0.3 * rate));
        check (stopping <= playing && after < 1.0e-4f && guitar->getNumSounding() == 0,
               "stringswarm: All Sound Off in a fuzzed chord moves the output at most " + torq::String (stopping, 3) + " a sample (" + torq::String (playing, 3)
                   + " while it played) and leaves " + torq::String (after, 6) + " 100 ms on");
    }

    // Six notes at once: a seventh takes the oldest's place, which fades over 20 ms.
    {
        defaults (*guitar);
        std::vector<Event> notes;

        for (int i = 0; i < 7; ++i)
            notes.push_back (on (0.05 * i, 40 + i));

        play (*guitar, notes, 0.3 + 0.005);
        const auto fading = guitar->getNumSounding();
        const auto out = play (*guitar, notes, 0.5);
        const auto at = (int) (0.3 * rate);
        check (fading == 7 && guitar->getNumSounding() == 6 && largestJump (out, at, (int) (0.03 * rate)) <= largestJump (out, at - (int) (0.2 * rate), (int) (0.2 * rate)) * 1.5f,
               "stringswarm: a seventh note takes the oldest's place, seven sounding 5 ms on and six once it has faded, with no jump larger than the playing's");
    }

    // More strings beat more: six detuned strings through the fuzz move in level over a second far more than one string does.
    {
        auto wobble = [&] (float count)
        {
            defaults (*guitar);
            set (*guitar, "layers", 1.0f);
            set (*guitar, "tuning", 0.0f);
            set (*guitar, "amp", 2.0f);
            set (*guitar, "detune", 25.0f);
            set (*guitar, "strings", count);
            const auto out = play (*guitar, { on (0.0, 57) }, 2.0);
            float rise = 0.0f;

            // How far the level climbs from one 50 ms to the next: a lone string only dies away.
            for (int i = 0; i < 20; ++i)
                rise = torq::jmax (rise, rms (out, 0.55 + 0.05 * i, 0.05) / torq::jmax (1.0e-9f, rms (out, 0.5 + 0.05 * i, 0.05)));

            return rise;
        };

        const auto one = wobble (1.0f), six = wobble (6.0f);
        check (one <= 1.0f && six > 1.1f, "stringswarm: six strings up to 25 cents apart beat against each other, their level climbing by up to " + torq::String (six, 2)
                                              + " times from one 50 ms to the next; one string's only falls (" + torq::String (one, 3) + " at most)");
    }

    // The swarm: oscillators in place of the strings.
    {
        swarm (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "tuning", 0.0f);
        double worst = 0.0;

        for (int note = 33; note <= 81; note += 12)
        {
            const auto hz = 440.0 * std::pow (2.0, (note - 69) / 12.0);
            const auto out = play (*guitar, { on (0.0, note) }, 0.6);
            worst = torq::jmax (worst, std::abs (centsOff (pitchOf (out, (int) (0.2 * rate), (int) (0.3 * rate), hz), hz)));
        }

        check (worst < 3.0, "stringswarm: one swarm oscillator, no drift, is in tune from A1 to A5, within " + torq::String (worst, 2) + " cents");
    }

    {
        // Everything moving at once: glide, converging, drift, Strum Rate, the filter's envelope, three guitars through the fuzz.
        swarm (*guitar);
        set (*guitar, "amp", 0.0f);
        set (*guitar, "layers", 3.0f);
        set (*guitar, "strings", 8.0f);
        set (*guitar, "drift", 60.0f);
        set (*guitar, "glide", 300.0f);
        set (*guitar, "converge", 800.0f);
        set (*guitar, "spread", 200.0f);
        set (*guitar, "strumRate", 9.0f);
        set (*guitar, "strum", 6.0f);
        set (*guitar, "cutoff", 900.0f);
        set (*guitar, "resonance", 50.0f);
        set (*guitar, "filterEnv", 70.0f);
        set (*guitar, "decay", 150.0f);
        set (*guitar, "sustainLevel", 10.0f);
        const std::vector<Event> part { on (0.0, 40), on (0.3, 47), off (0.6, 40), on (0.7, 43), off (1.1, 47), off (1.3, 43) };
        const auto a = play (*guitar, part, 1.8), b = play (*guitar, part, 1.8), small = play (*guitar, part, 1.8, 64), odd = play (*guitar, part, 1.8, 37);
        check (same (a, b) && same (a, small) && same (a, odd) && a.getMagnitude (0, a.getNumSamples()) > 0.01f,
               "stringswarm: a swarm part (glide, converging, drift, Strum Rate, three fuzzed guitars) renders the same twice and in blocks of 512, 64 and 37");
    }

    {
        // Glide: a note an octave up starts from the last and gets there.
        swarm (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "glide", 1000.0f);
        set (*guitar, "release", 20.0f);
        const auto out = play (*guitar, { on (0.0, 45), off (0.4, 45), on (0.5, 57) }, 3.0);
        const auto before = risings (out, 0.2, 0.2), early = risings (out, 0.505, 0.05), late = risings (out, 2.6, 0.2);
        check (std::abs (before - 22) <= 1 && early <= 7 && std::abs (late - 44) <= 1,
               "stringswarm: Glide slides from A2 (" + torq::String (before) + " cycles in 0.2 s) towards A3: " + torq::String (early)
                   + " cycles in the 50 ms after the new note, " + torq::String (late) + " two seconds on");
    }

    {
        // Converge closes a wide fan to one pitch; below 0 it opens one pitch to the fan.
        const auto alike = [&] (float time, double at)
        {
            swarm (*guitar);
            set (*guitar, "strings", 8.0f);
            set (*guitar, "tuning", 0.0f);
            set (*guitar, "spread", 600.0f);
            set (*guitar, "converge", time);
            const auto out = play (*guitar, { on (0.0, 45) }, 2.5);
            return periodicity (out, at, at < 1.0 ? 0.05 : 0.2, 110.0);
        };

        const auto closingEarly = alike (300.0f, 0.02), closingLate = alike (300.0f, 2.2), openingEarly = alike (-300.0f, 0.02), openingLate = alike (-300.0f, 2.2);
        check (closingEarly < 0.85 && closingLate > 0.95 && openingEarly > 0.9 && openingLate < 0.6,
               "stringswarm: a 600-cent fan converging over 300 ms is one pitch 2 s on (alike a period later " + torq::String (closingEarly, 2) + " at first, "
                   + torq::String (closingLate, 2) + " then), and below 0 opens from one (" + torq::String (openingEarly, 2) + ", then " + torq::String (openingLate, 2) + ")");
    }

    {
        // Strum Rate fires the envelope again: a held note with nothing to sustain pulses.
        swarm (*guitar);
        set (*guitar, "strumRate", 8.0f);
        set (*guitar, "decay", 100.0f);
        set (*guitar, "sustainLevel", 0.0f);
        const auto out = play (*guitar, { on (0.0, 45) }, 1.3);
        const auto pulse = rms (out, 1.0, 0.02), between = rms (out, 1.1, 0.02);
        check (pulse > 0.02f && between < pulse * 0.1f, "stringswarm: Strum Rate at 8 /s fires a swarm's envelope again, " + torq::String (pulse, 3)
                                                             + " RMS as a pulse begins, " + torq::String (between, 4) + " 100 ms on");
    }

    {
        // Strum Sync: the pulses in note values at the session's tempo, from the note's start.
        struct Head final : torq::AudioPlayHead
        {
            torq::Optional<PositionInfo> getPosition() const override  { PositionInfo p; p.setBpm (90.0); return p; }
        } head;

        swarm (*guitar);
        set (*guitar, "strumRate", 3.0f);
        set (*guitar, "strumSync", 4.0f);
        set (*guitar, "decay", 60.0f);
        set (*guitar, "sustainLevel", 0.0f);
        guitar->setPlayHead (&head);
        const auto out = play (*guitar, { on (0.0, 45) }, 1.3);
        guitar->setPlayHead (nullptr);
        const auto sixteenth = 60.0 / 90.0 / 4.0;
        const auto pulse = rms (out, 6.0 * sixteenth, 0.015), between = rms (out, 6.6 * sixteenth, 0.015);
        check (pulse > 0.02f && between < pulse * 0.1f, "stringswarm: Strum Sync at 1/16 pulses every 16th at the session's 90 BPM, not Strum Rate's 3 /s ("
                                                             + torq::String (pulse, 3) + " RMS as the 7th begins, " + torq::String (between, 4) + " 60 % of the way to the 8th)");
    }

    {
        // Nothing stops dead: the attack from silence, a release, a steal and All Sound Off move the output no more than playing does.
        swarm (*guitar);
        set (*guitar, "strings", 8.0f);
        set (*guitar, "amp", 0.0f);
        set (*guitar, "attack", 0.0f);
        set (*guitar, "release", 20.0f);
        std::vector<Event> events;

        for (int i = 0; i < 7; ++i)
            events.push_back (on (0.2 * i, 40 + 3 * i));

        events.push_back (off (1.5, 40 + 18));
        events.push_back ({ 1.8, torq::MidiMessage::allSoundOff (1) });
        const auto out = play (*guitar, events, 2.2);
        const auto playing = largestJump (out, (int) (1.0 * rate), (int) (0.2 * rate));
        const auto starting = largestJump (out, 0, (int) (0.01 * rate)), stealing = largestJump (out, (int) (1.2 * rate), (int) (0.03 * rate));
        const auto releasing = largestJump (out, (int) (1.5 * rate), (int) (0.05 * rate)), stopping = largestJump (out, (int) (1.8 * rate), (int) (0.03 * rate));
        const auto after = out.getMagnitude ((int) (1.9 * rate), (int) (0.2 * rate));
        check (starting <= playing && stealing <= playing * 1.5f && releasing <= playing * 1.5f && stopping <= playing * 1.5f && after < 1.0e-4f
                   && guitar->getNumSounding() == 0,
               "stringswarm: a fuzzed swarm moves the output at most " + torq::String (playing, 3) + " a sample playing, " + torq::String (starting, 3) + " starting, "
                   + torq::String (stealing, 3) + " as a seventh note steals, " + torq::String (releasing, 3) + " let go and " + torq::String (stopping, 3)
                   + " at All Sound Off, then silence and every voice free");
    }

    {
        // The factory presets: at least 250, each in a category, named once, setting every parameter, and each at a level that sits.
        const auto& presets = EffectPresets::factory (BuiltInEffects::swarmGuitarId);
        torq::StringArray names, categories;
        auto whole = true;

        for (auto& p : presets)
        {
            names.addIfNotAlreadyThere (p.name);
            categories.addIfNotAlreadyThere (p.category);
            whole = whole && p.category.isNotEmpty() && (int) p.values.size() == guitar->getParameters().size();

            for (auto* param : guitar->getParameters())
                whole = whole && p.values.count (dynamic_cast<torq::AudioProcessorParameterWithID*> (param)->paramID) == 1;
        }

        check (presets.size() >= 250 && names.size() == (int) presets.size() && whole && categories.contains ("Swarm Sequences"),
               "stringswarm: " + torq::String ((int) presets.size()) + " factory presets in " + torq::String (categories.size()) + " categories ("
                   + categories.joinIntoString (", ") + "), each named once and setting every parameter");

        float loudest = -100.0f, quietest = 0.0f, worstRatio = 0.0f;
        torq::String loud, quiet, worstName;
        torq::StringArray clicks;

        // A part that strikes, restrikes, steals and lets go: a chord, then 16ths over it, then All Sound Off.
        std::vector<Event> part { on (0.0, 40, 0.9f), on (0.0, 47, 0.9f), off (0.9, 40), off (0.9, 47) };

        for (int i = 0; i < 12; ++i)
        {
            const auto n = std::array<int, 4> { 45, 48, 52, 43 }[(size_t) (i % 4)];
            part.push_back (on (1.0 + 0.125 * i, n, i % 4 == 0 ? 1.0f : 0.75f));
            part.push_back (off (1.0 + 0.125 * i + 0.1, n));
        }

        part.push_back ({ 2.6, torq::MidiMessage::allSoundOff (1) });

        for (auto& p : presets)
        {
            defaults (*guitar);
            guitar->setPresetValues (p.values);
            const auto out = play (*guitar, { on (0.0, 40, 0.9f), on (0.0, 47, 0.9f), off (2.0, 40), off (2.0, 47) }, 2.5);
            const auto peak = torq::Decibels::gainToDecibels (out.getMagnitude (0, out.getNumSamples()), -100.0f);

            if (peak > loudest) { loudest = peak; loud = p.name; }
            if (peak < quietest) { quietest = peak; quiet = p.name; }

            defaults (*guitar);
            guitar->setPresetValues (p.values);
            const auto played = play (*guitar, part, 2.8);
            const auto click = ClickCheck::worst (played, rate, 0.03f);

            if (click.ratio > worstRatio) { worstRatio = click.ratio; worstName = p.name + " at " + torq::String (click.seconds, 3) + " s"; }
            if (click.ratio > 4.0f) clicks.add (p.name + " " + torq::String (click.step, 3) + " at " + torq::String (click.seconds, 3) + " s, " + torq::String (click.ratio, 1) + " times");
        }

        check (clicks.isEmpty(), "stringswarm: no factory preset clicks through a chord, 16ths over it, restrikes, steals, releases and All Sound Off: no jump in one sample of 0.03 "
                                 "or more stands alone, four times the largest step in the 30 ms either side (the nearest, " + worstName + ", "
                                     + torq::String (worstRatio, 1) + " times)" + (clicks.isEmpty() ? torq::String() : " (" + clicks.joinIntoString ("; ").substring (0, 600) + ")"));

        check (loudest < -1.0f && quietest > -24.0f, "stringswarm: every factory preset plays a held E2 and B2 between -24 and -1 dB (the loudest " + loud + " at "
                                                         + torq::String (loudest, 1) + " dB, the quietest " + quiet + " at " + torq::String (quietest, 1) + " dB)");
    }

    // Velocity through the amp: Fuzz evens a soft note out to nearly a hard one's level, so Velocity (70 % as it
    // comes) sets each note's loudness after the amp; with no amp, velocity already sets it and Velocity changes nothing.
    {
        const auto peakDb = [] (float velocity, float sense, int amp)
        {
            Swarm g;
            set (g, "velocity", sense);
            set (g, "amp", (float) amp);
            const auto out = play (g, { on (0.0, 40, velocity) }, 1.0);
            return torq::Decibels::gainToDecibels (out.getMagnitude (0, out.getNumSamples()));
        };

        const auto fuzzFlat = peakDb (1.0f, 0.0f, 0) - peakDb (0.25f, 0.0f, 0);
        const auto fuzzSensed = peakDb (1.0f, 70.0f, 0) - peakDb (0.25f, 70.0f, 0);
        const auto crunchSensed = peakDb (1.0f, 70.0f, 1) - peakDb (0.25f, 70.0f, 1);
        const auto noneSoft = peakDb (0.25f, 0.0f, 2), noneSoftSensed = peakDb (0.25f, 70.0f, 2);
        check (fuzzFlat < 3.0f && fuzzSensed > fuzzFlat + 5.0f && crunchSensed > 5.0f && torq::exactlyEqual (noneSoft, noneSoftSensed),
               "stringswarm: a note at velocity 32 against one at 127 through the Fuzz amp is " + torq::String (fuzzSensed, 1) + " dB quieter with Velocity at 70 % ("
                   + torq::String (fuzzFlat, 1) + " dB at 0 %, as the fuzz evens it out), " + torq::String (crunchSensed, 1)
                   + " dB through Crunch, and with no amp Velocity changes nothing (velocity already sets the level)");
    }

    // Portamento in Strings mode: Poly glide, Legato slide/pull-off without re-plucking, Mono always-glide, MIDI CC 5/65, and block-size determinism.
    {
        // Strings Poly glide: A2 -> A3 over 600 ms starts near A2 and settles on A3, identical across block sizes 512, 64, and 37.
        defaults (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "layers", 1.0f);
        set (*guitar, "detune", 0.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "amp", 2.0f);
        set (*guitar, "sustain", 10.0f);
        set (*guitar, "release", 20.0f);
        set (*guitar, "glide", 600.0f);
        set (*guitar, "portamentoMode", 0.0f);

        const std::vector<Event> polyPart { on (0.0, 45), off (0.3, 45), on (0.4, 57), off (2.4, 57) };
        const auto a = play (*guitar, polyPart, 2.5);
        const auto small = play (*guitar, polyPart, 2.5, 64);
        const auto odd = play (*guitar, polyPart, 2.5, 37);
        const auto earlyHz = pitchOf (a, (int) (0.42 * rate), (int) (0.06 * rate), 125.0);
        const auto lateHz = pitchOf (a, (int) (1.8 * rate), (int) (0.3 * rate), 220.0);
        const auto click = ClickCheck::worst (a, rate, 0.03f);
        check (same (a, small) && same (a, odd) && earlyHz > 95.0 && earlyHz < 165.0 && std::abs (centsOff (lateHz, 220.0)) < 15.0 && click.ratio <= 4.0f,
               "stringswarm portamento (Strings Poly): glides from A2 (" + torq::String (earlyHz, 1) + " Hz early) to A3 (" + torq::String (lateHz, 1)
                   + " Hz settled), identical across block sizes 512/64/37, click ratio " + torq::String (click.ratio, 1));
    }

    {
        // Strings Legato: overlapping A2 -> A3 slides smoothly on a single voice without re-plucking, pull-off slides back to A2,
        // and detached notes start directly at target pitch.
        defaults (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "layers", 1.0f);
        set (*guitar, "detune", 0.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "amp", 2.0f);
        set (*guitar, "sustain", 12.0f);
        set (*guitar, "release", 20.0f);
        set (*guitar, "glide", 350.0f);
        set (*guitar, "portamentoMode", 1.0f);   // Legato

        const std::vector<Event> legatoPart { on (0.0, 45), on (0.3, 57), off (1.3, 57), off (2.5, 45) };
        const auto out = play (*guitar, legatoPart, 2.4);
        const auto voicesAtOverlap = guitar->getNumSounding();
        const auto lastAfterPullOff = guitar->getLastNote();
        const auto small = play (*guitar, legatoPart, 2.4, 64);
        const auto odd = play (*guitar, legatoPart, 2.4, 37);

        const auto upSettled = pitchOf (out, (int) (1.0 * rate), (int) (0.25 * rate), 220.0);
        const auto backSettled = pitchOf (out, (int) (2.05 * rate), (int) (0.25 * rate), 110.0);
        const auto click = ClickCheck::worst (out, rate, 0.03f);

        // Detached note in Legato starts straight on A3 without sliding from A2.
        const auto detached = play (*guitar, { on (0.0, 45), off (0.2, 45), on (0.4, 57) }, 1.0);
        const auto detachedEarly = pitchOf (detached, (int) (0.43 * rate), (int) (0.06 * rate), 220.0);

        check (voicesAtOverlap == 1 && lastAfterPullOff == 45 && same (out, small) && same (out, odd)
                   && std::abs (centsOff (upSettled, 220.0)) < 20.0 && std::abs (centsOff (backSettled, 110.0)) < 20.0
                   && std::abs (centsOff (detachedEarly, 220.0)) < 20.0 && click.ratio <= 4.0f,
               "stringswarm portamento (Strings Legato): single voice (" + torq::String (voicesAtOverlap) + "), slides to A3 (" + torq::String (upSettled, 1)
                   + " Hz), pulls off back to A2 (" + torq::String (backSettled, 1) + " Hz, lastNote=" + torq::String (lastAfterPullOff)
                   + "), detached starts on A3 (" + torq::String (detachedEarly, 1) + " Hz), deterministic 512/64/37, click ratio " + torq::String (click.ratio, 1));
    }

    {
        // Strings Mono: glides even on detached notes, single active voice.
        defaults (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "layers", 1.0f);
        set (*guitar, "detune", 0.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "amp", 2.0f);
        set (*guitar, "sustain", 10.0f);
        set (*guitar, "release", 20.0f);
        set (*guitar, "glide", 600.0f);
        set (*guitar, "portamentoMode", 2.0f);   // Mono

        const auto monoDetached = play (*guitar, { on (0.0, 45), off (0.2, 45), on (0.4, 57) }, 2.2);
        const auto monoEarly = pitchOf (monoDetached, (int) (0.42 * rate), (int) (0.06 * rate), 125.0);
        const auto monoLate = pitchOf (monoDetached, (int) (1.7 * rate), (int) (0.3 * rate), 220.0);
        check (guitar->getNumSounding() == 1 && monoEarly > 95.0 && monoEarly < 165.0 && std::abs (centsOff (monoLate, 220.0)) < 15.0,
               "stringswarm portamento (Strings Mono): detached note glides from A2 (" + torq::String (monoEarly, 1) + " Hz) to A3 ("
                   + torq::String (monoLate, 1) + " Hz) on 1 voice");
    }

    {
        // Swarm Legato & Mono + MIDI CC 65 (Portamento Off/On) and CC 5 (Portamento Time).
        swarm (*guitar);
        set (*guitar, "strings", 1.0f);
        set (*guitar, "tuning", 0.0f);
        set (*guitar, "glide", 500.0f);
        set (*guitar, "portamentoMode", 1.0f);   // Legato
        set (*guitar, "release", 20.0f);

        const std::vector<Event> swarmLegato { on (0.0, 45), on (0.3, 57), off (1.4, 57), off (2.5, 45) };
        const auto leg = play (*guitar, swarmLegato, 2.4);
        const auto legVoices = guitar->getNumSounding();
        const auto legSmall = play (*guitar, swarmLegato, 2.4, 64);
        const auto legOdd = play (*guitar, swarmLegato, 2.4, 37);
        const auto legUp = pitchOf (leg, (int) (1.1 * rate), (int) (0.2 * rate), 220.0);
        const auto legBack = pitchOf (leg, (int) (2.15 * rate), (int) (0.2 * rate), 110.0);

        // CC 65 = 0 disables glide; CC 65 = 127 + CC 5 enables glide even with Glide knob at 0.
        set (*guitar, "portamentoMode", 2.0f);   // Mono
        const auto ccOff = play (*guitar, { { 0.0, torq::MidiMessage::controllerEvent (1, 65, 0) }, on (0.0, 45), off (0.2, 45), on (0.3, 57) }, 0.8);
        const auto ccOffEarly = pitchOf (ccOff, (int) (0.32 * rate), (int) (0.06 * rate), 220.0);

        set (*guitar, "glide", 0.0f);
        const auto ccTime = play (*guitar, { { 0.0, torq::MidiMessage::controllerEvent (1, 65, 127) },
                                             { 0.0, torq::MidiMessage::controllerEvent (1, 5, 80) },
                                             on (0.0, 45), off (0.2, 45), on (0.3, 57) }, 2.6);
        const auto ccTimeEarly = risings (ccTime, 0.305, 0.05);
        const auto ccTimeLate = risings (ccTime, 2.3, 0.2);

        check (legVoices == 1 && same (leg, legSmall) && same (leg, legOdd)
                   && std::abs (centsOff (legUp, 220.0)) < 15.0 && std::abs (centsOff (legBack, 110.0)) < 15.0
                   && std::abs (centsOff (ccOffEarly, 220.0)) < 15.0
                   && ccTimeEarly >= 5 && ccTimeEarly <= 8 && std::abs (ccTimeLate - 44) <= 1,
               "stringswarm portamento (Swarm Legato/Mono + CC 5/65): Legato 1 voice up (" + torq::String (legUp, 1) + " Hz) and pull-off ("
                   + torq::String (legBack, 1) + " Hz), CC 65=0 instant (" + torq::String (ccOffEarly, 1) + " Hz), CC 5 glides ("
                   + torq::String (ccTimeEarly) + " cycles early -> " + torq::String (ccTimeLate) + " cycles in 0.2 s settled)");
    }

    // Its window: knobs in real units, the strings drawn with what each is tuned to, the guitars across the field.
    {
        // A new one, so no note has been played on it yet.
        Swarm fresh;
        fresh.prepareToPlay (rate, 512);
        std::unique_ptr<torq::AudioProcessorEditor> made (fresh.createEditorAndMakeActive());
        auto* window = dynamic_cast<SwarmGuitarEditor*> (made.get());
        const auto sized = window != nullptr && window->getWidth() == SwarmGuitarEditor::windowWidth && window->getHeight() == SwarmGuitarEditor::windowHeight;

        if (window != nullptr)
        {
            const auto text = [&] (const char* name) { auto* k = window->knob (name); return k != nullptr ? k->getValueText() : torq::String ("none"); };
            const auto readings = text ("Drive") == "70 %" && text ("Tone") == "4.50 kHz" && text ("Strings") == "6" && text ("Rate") == "Once"
                                       && text ("Sustain") == "6.00 s" && text ("Level") == "-12.0 dB" && text ("Guitars") == "2" && text ("Detune") == "+7 ct";
            const auto before = window->getStringsShown() == 6 && window->getGuitarsShown() == 2 && window->getStringLabel (0) == "oct down"
                                    && window->getStringLabel (3) == "note" && window->getStringLabel (5) == "oct up";

            // A D played: the strings are named, D1 for the low pair, D2 for the middle and D3 on top.
            torq::AudioBuffer<float> block (2, 512);
            torq::MidiBuffer midi;
            midi.addEvent (torq::MidiMessage::noteOn (1, 38, 1.0f), 0);
            fresh.processBlock (block, midi);
            midi.clear();

            for (int i = 0; i < 8; ++i)
                fresh.processBlock (block, midi);

            window->refreshNow();
            const auto named = window->getStringLabel (0) == "D1" && window->getStringLabel (2) == "D2" && window->getStringLabel (5) == "D3" && fresh.getStringLevel (0) > 0.0f;

            // Turning a knob sets its parameter; the pictures follow the parameters.
            window->knob ("Drive")->setNormalised (0.0f);
            set (fresh, "strings", 12.0f);
            set (fresh, "layers", 4.0f);
            set (fresh, "strumRate", 8.0f);
            window->refreshNow();
            const auto follows = fresh.parameterFor ("drive")->getValue() == 0.0f && window->getStringsShown() == 12 && window->getGuitarsShown() == 4
                                     && text ("Rate") == "8.0 /s" && text ("Drive") == "0 %";

            // The swarm chosen: the strings' knob counts oscillators, and the swarm's knobs read.
            // Glide stays enabled in both Strings and Swarm modes so portamento is always accessible.
            const auto glideEnabledInStrings = window->knob ("Glide") != nullptr && window->knob ("Glide")->isEnabled();
            set (fresh, "source", 1.0f);
            window->refreshNow();
            const auto swarmed = window->knob ("Oscillators") != nullptr && window->knob ("Strings") == nullptr && text ("Spread").contains ("30")
                                     && text ("Cutoff") == "5.00 kHz" && window->knob ("Glide")->isEnabled();
            set (fresh, "source", 0.0f);
            window->refreshNow();

            check (sized && readings && before && named && follows && glideEnabledInStrings && swarmed,
                   "stringswarm window: 900 by 690, its knobs reading 70 %, 4.50 kHz, 6 strings, Once, 6.00 s, -12.0 dB, 2 guitars and +7 ct as it comes; the strings "
                   "labelled by their place (oct down, note, oct up) and, once a D is played, D1, D2 and D3; a knob turned sets its parameter and 12 strings and 4 guitars are drawn when set; "
                   "with the swarm chosen its strings knob counts Oscillators and its swarm knobs read (30 ct, 5.00 kHz)");

            // Its presets row with everything an instrument's window adds (Audition, Loop, Stop and the pattern menu)
            // still leaves the preset menu room for a name: it was squeezed to "..." (fix log 87).
            int menuWidth = 0;

            if (auto* row = InstrumentKeys::presetsRow (*window))
            {
                row->showAudition (true, [] (bool) {});
                row->showAuditionLoop (false, [] (bool) {}, [] {});
                row->showPatterns ([] { return torq::StringArray { "Low Riff", "Octave Run" }; }, [] { return 0; }, [] (int) {});
                window->resized();

                for (auto* c : row->getChildren())
                    if (auto* menu = dynamic_cast<torq::ComboBox*> (c))
                        menuWidth = menu->getWidth();
            }

            check (menuWidth >= 180, "stringswarm window: with Audition, Loop, Stop and the pattern menu showing, the preset menu is " + torq::String (menuWidth)
                                         + " px wide, room for a name");
        }
        else
        {
            check (false, "stringswarm window: it has one of its own");
        }
    }

    defaults (*guitar);
}

void saveSwarmGuitarWindow (const torq::File& folder)
{
    Theme::LookAndFeel look;
    torq::LookAndFeel::setDefaultLookAndFeel (&look);
    const torq::ScopeGuard clearLaf ([] { torq::LookAndFeel::setDefaultLookAndFeel (nullptr); });
    BuiltInEffects::SwarmGuitarProcessor guitar;
    guitar.prepareToPlay (rate, 512);
    torq::AudioBuffer<float> block (2, 512);
    torq::MidiBuffer midi;
    midi.addEvent (torq::MidiMessage::noteOn (1, 38, 1.0f), 0);
    guitar.processBlock (block, midi);
    std::unique_ptr<torq::AudioProcessorEditor> made (guitar.createEditorAndMakeActive());

    if (auto* window = dynamic_cast<SwarmGuitarEditor*> (made.get()))
        window->showRinging (0.8f);

    for (auto theme : { "Dark", "Light" })
    {
        Theme::apply (Theme::make (theme, "Blue"));
        const auto image = made->createComponentSnapshot (made->getLocalBounds(), true, 2.0f);
        auto file = folder.getChildFile (torq::String ("swarm-") + theme + ".png");
        file.deleteFile();
        torq::FileOutputStream out (file);
        torq::PNGImageFormat().writeImageToStream (image, out);
        std::cout << file.getFullPathName() << std::endl;
    }
}
