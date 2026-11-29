#include "WaveSynth.h"
#include "WaveSynthEditor.h"
#include "SignalConsole.h"
#include "WaveSynthFavourites.h"
#include "DecryptPatches.h"
#include "PreviousName.h"

namespace WaveSynth
{
const juce::StringArray& sourceNames()
{
    static const juce::StringArray n { "None", "Amp Env", "Env 2", "Env 3", "Env 4", "LFO 1", "LFO 2", "Velocity", "Mod Wheel", "Aftertouch", "Key",
                                       "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Random", "LFO 3", "LFO 4" };
    return n;
}

namespace
{
    struct Destination { juce::String id, name; };

    const std::vector<Destination>& destinations()
    {
        static const std::vector<Destination> d = [] {
            std::vector<Destination> all;
            const auto add = [&all] (const juce::String& id, const juce::String& name) { all.push_back ({ id, name }); };

            const auto addOscillator = [&add] (int o)
            {
                const auto p = "osc" + juce::String (o), n = "Osc " + juce::String (o) + " ";
                add (p + "Position", n + "Position");
                add (p + "WarpAmount", n + "Warp");
                add (p + "Pitch", n + "Pitch");
                add (p + "Fine", n + "Fine");
                add (p + "Volume", n + "Level");
                add (p + "Pan", n + "Pan");
                add (p + "UnisonDetune", n + "Detune");
                add (p + "UnisonSpread", n + "Spread");
                add (p + "Route", n + "Filter Route");
            };

            for (int o = 1; o <= numFirstOscillators; ++o)
                addOscillator (o);

            add ("subLevel", "Sub Level");
            add ("noiseLevel", "Noise Level");
            add ("noiseColour", "Noise Colour");

            for (int f = 1; f <= 2; ++f)
            {
                const auto p = "filter" + juce::String (f), n = "Filter " + juce::String (f) + " ";
                add (p + "Cutoff", n + "Cutoff");
                add (p + "Resonance", n + "Resonance");
                add (p + "Drive", n + "Drive");
            }

            add ("ampLevel", "Amp Level");
            add ("ampPan", "Amp Pan");
            add ("lfo1Rate", "LFO 1 Rate");
            add ("lfo2Rate", "LFO 2 Rate");
            add ("fxDriveAmount", "Drive Amount");
            add ("fxChorusMix", "Chorus Mix");
            add ("fxPhaserMix", "Phaser Mix");
            add ("fxDelayMix", "Delay Mix");
            add ("fxDelayFeedback", "Delay Feedback");
            add ("fxReverbMix", "Reverb Mix");

            // Oscillators 4 to 9, after every earlier destination (sessions keep a slot's by its index).
            for (int o = numFirstOscillators + 1; o <= numOscillators; ++o)
                addOscillator (o);

            // LFOs 3 and 4's rates, after every earlier destination.
            for (int l = numFirstLfos + 1; l <= numLfos; ++l)
                add ("lfo" + juce::String (l) + "Rate", "LFO " + juce::String (l) + " Rate");

            // Each slot's depth: a slot can move another's.
            for (int s = 1; s <= numSlots; ++s)
                add ("mod" + juce::String (s) + "Amount", "Slot " + juce::String (s) + " Depth");

            jassert ((int) all.size() == numDestinations);
            return all;
        }();
        return d;
    }

    // Where each destination sits in the list (fixed by the order above).
    // Oscillators 1 to 3 first, then the rest of the first list, then oscillators 4 to 9.
    constexpr int oscDest (int o, int field)
    {
        return (o < numFirstOscillators ? o * 9 : numFirstDestinations + (o - numFirstOscillators) * 9) + field;   // fields: position, warp, pitch, fine, volume, pan, detune, spread, route
    }
    enum : int { dSubLevel = 27, dNoiseLevel, dNoiseColour, dF1Cutoff, dF1Res, dF1Drive, dF2Cutoff, dF2Res, dF2Drive, dAmpLevel, dAmpPan,
                 dLfo1Rate, dLfo2Rate, dFxDrive, dFxChorus, dFxPhaser, dFxDelayMix, dFxDelayFeedback, dFxReverb, dEndOfFirst };
    static_assert (dEndOfFirst == numFirstDestinations);
    /** Where the oscillators' destinations end: LFO 3 and 4's rates come after. */
    constexpr int dEndOfOscillators = numFirstDestinations + 9 * (numOscillators - numFirstOscillators), dLfo3Rate = dEndOfOscillators;
    /** An LFO's rate (0 to 3) as a destination. */
    constexpr int lfoRateDest (int l)    { return l < numFirstLfos ? dLfo1Rate + l : dLfo3Rate + (l - numFirstLfos); }
    enum : int { fPosition, fWarp, fPitch, fFine, fVolume, fPan, fDetune, fSpread, fRoute };
}

const juce::StringArray& destinationIds()
{
    static const juce::StringArray ids = [] { juce::StringArray a; for (auto& d : destinations()) a.add (d.id); return a; }();
    return ids;
}

const juce::StringArray& destinationNames()
{
    static const juce::StringArray names = [] { juce::StringArray a; for (auto& d : destinations()) a.add (d.name); return a; }();
    return names;
}

const std::vector<std::pair<int, juce::String>>& destinationSections()
{
    // In a slot's menu the destinations come after "None", so each index is one on.
    static const std::vector<std::pair<int, juce::String>> s { { 1, "Oscillator 1" }, { 10, "Oscillator 2" }, { 19, "Oscillator 3" }, { 28, "Sub and Noise" },
                                                                { 31, "Filters" }, { 37, "Amp" }, { 39, "LFOs" }, { 41, "Effects" },
                                                                { 47, "Oscillator 4" }, { 56, "Oscillator 5" }, { 65, "Oscillator 6" },
                                                                { 74, "Oscillator 7" }, { 83, "Oscillator 8" }, { 92, "Oscillator 9" },
                                                                { 101, "LFOs 3 and 4" }, { firstSlotDepth + 1, "Slot Depths" } };
    return s;
}

const juce::StringArray& warpNames()
{
    static const juce::StringArray n { "Off", "Sync", "Bend", "Squeeze", "Mirror", "FM", "Crush", "Fold" };
    return n;
}

const juce::StringArray& fmFromNames()
{
    static const juce::StringArray n { "Before", "Osc 1", "Osc 2", "Osc 3", "Osc 4", "Osc 5", "Osc 6", "Osc 7", "Osc 8", "Osc 9" };
    return n;
}

int oscillatorOf (const juce::String& id)
{
    if (! id.startsWith ("osc") || id.length() < 4)
        return 0;

    const auto digit = id[3] - '0';
    return digit >= 1 && digit <= numOscillators ? digit : 0;
}

bool isAddedWithNine (const juce::String& id)
{
    return oscillatorOf (id) > numFirstOscillators || id.endsWith ("FmFrom");
}

int destinationsWhenSaved (const juce::String& base64State)
{
    juce::MemoryBlock data;

    if (! data.fromBase64Encoding (base64State))
        return 0;

    const auto xml = juce::AudioProcessor::getXmlFromBinary (data.getData(), (int) data.getSize());

    if (xml == nullptr || ! PreviousName::hasTag (*xml, "TORQWAVE_BASIC_SYNTH"))
        return 0;

    if (! xml->hasAttribute ("osc4On"))   return numFirstDestinations;
    if (! xml->hasAttribute ("lfo3Rate")) return firstSlotDepth - (numLfos - numFirstLfos);
    return numDestinations;
}

float slotChoiceFrom (const juce::String& id, float normalised, int destinationsThen)
{
    if (! id.startsWith ("mod") || id.substring (3).getIntValue() < 1 || destinationsThen <= 0 || destinationsThen >= numDestinations)
        return normalised;

    // A choice's value is its index over the last index: the destinations follow None, and the sources before
    // LFOs 3 and 4 ended at Random.
    const auto from = [normalised] (int lastThen, int lastNow)
    {
        const auto index = juce::roundToInt (juce::jlimit (0.0f, 1.0f, normalised) * (float) lastThen);
        return (float) index / (float) lastNow;
    };

    if (id.endsWith ("Destination"))  return from (destinationsThen, numDestinations);
    if (id.endsWith ("Source"))       return from (random, numSources - 1);
    return normalised;
}

const juce::StringArray& filterNames()
{
    static const juce::StringArray n { "Off", "Ladder 24", "Ladder 12", "Ladder HP", "Ladder BP", "SVF Low", "SVF Band", "SVF High", "SVF Notch", "Comb" };
    return n;
}

const juce::StringArray& lfoShapeNames()
{
    static const juce::StringArray n { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Random", "Drift", "Steps", "Curve" };
    return n;
}

const juce::StringArray& divisionNames()
{
    static const juce::StringArray n { "8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/2 T", "1/4 D", "1/4", "1/4 T", "1/8 D", "1/8", "1/8 T",
                                       "1/16 D", "1/16", "1/16 T", "1/32", "1/64" };
    return n;
}

double divisionBeats (int i)
{
    static const double beats[] = { 32.0, 16.0, 8.0, 4.0, 2.0, 4.0 / 3.0, 1.5, 1.0, 2.0 / 3.0, 0.75, 0.5, 1.0 / 3.0, 0.375, 0.25, 1.0 / 6.0, 0.125, 0.0625 };
    return beats[juce::jlimit (0, (int) std::size (beats) - 1, i)];
}
}

//==============================================================================
namespace
{
    using namespace WaveSynth;

    constexpr float twoPiF = juce::MathConstants<float>::twoPi;

    /** A deterministic hash to a float in [-1, 1). */
    inline float hashNoise (juce::uint32 x) noexcept
    {
        x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
        return (float) (x >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }

    struct Rng
    {
        juce::uint32 state = 0x12345678u;
        float next() noexcept   { state = state * 1664525u + 1013904223u; return (float) (state >> 8) * (2.0f / 16777216.0f) - 1.0f; }
    };

    /** tanh, near enough (within 3 %, meeting 1 at |x| = 3) and a good deal cheaper. */
    inline float softClip (float x) noexcept
    {
        if (x <= -3.0f) return -1.0f;
        if (x >= 3.0f) return 1.0f;
        const auto x2 = x * x;
        return x * (27.0f + x2) / (27.0f + 9.0f * x2);
    }

    inline float fold (float x) noexcept
    {
        // A triangle fold: keeps within [-1, 1], reflecting at the edges.
        const auto f = x * 0.25f + 0.25f;
        return 4.0f * std::abs (f - std::floor (f + 0.5f)) - 1.0f;
    }

    inline void panGains (float pan, float& l, float& r) noexcept
    {
        // Equal power, -1 left to 1 right.
        const auto a = (juce::jlimit (-1.0f, 1.0f, pan) + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        l = std::cos (a) * juce::MathConstants<float>::sqrt2;
        r = std::sin (a) * juce::MathConstants<float>::sqrt2;
    }

    struct Ramp
    {
        float value = 0.0f, step = 0.0f;
        void to (float target, bool jump) noexcept   { if (jump) { value = target; step = 0.0f; } else step = (target - value) / (float) controlInterval; }
        float next() noexcept                         { value += step; return value; }
    };

    struct Envelope
    {
        enum Stage { idle, attack, decay, sustain, release };
        Stage stage = idle;
        float level = 0.0f, start = 0.0f, t = 0.0f;
        float ex = 1.0f;   // exp (-k t), kept by multiplying as t moves on, so a sample needs no exp
        float retriggerStep = 0.0f;   // struck again while the voice sounds: the attack's step at most (0: its own)

        /** Starts the attack from where the envelope is. With `leastStep` (the amp of a held sound struck
            again while it sounds), an attack quicker than that takes that long instead: an amp jumping in a
            millisecond over a sounding note clicks. */
        void trigger (float leastStep) noexcept
        {
            retriggerStep = leastStep;
            start = level; t = 0.0f; ex = 1.0f; stage = attack;
        }
        void releaseNow() noexcept                    { if (stage != idle) { start = level; t = 0.0f; ex = 1.0f; stage = release; } }
    };

    /** A stage's step and its curve: k = 0 is a straight line, k > 0 falls fast and settles (as an
        analogue envelope's exponential), k < 0 the other way. */
    struct Segment
    {
        float step = 1.0f, multiplier = 1.0f, scale = 1.0f;
        bool straight = true;

        void set (float s, float k) noexcept
        {
            step = s;
            straight = std::abs (k) < 0.01f;
            multiplier = straight ? 1.0f : std::exp (-k * s);
            scale = straight ? 1.0f : 1.0f / (1.0f - std::exp (-k));
        }

        /** The segment's progress after a step: 0 to 1, curved. */
        float advance (Envelope& e) const noexcept
        {
            e.t += step;
            e.ex *= multiplier;
            return straight ? e.t : (1.0f - e.ex) * scale;
        }
    };

    struct EnvelopeSettings
    {
        Segment attack, decay, release;
        float sustain = 1.0f;
    };

    inline void advance (Envelope& e, const EnvelopeSettings& s) noexcept
    {
        switch (e.stage)
        {
            case Envelope::idle: break;
            case Envelope::attack:
            {
                const auto c = e.retriggerStep > 0.0f && s.attack.step > e.retriggerStep ? (e.t += e.retriggerStep) : s.attack.advance (e);
                if (e.t >= 1.0f) { e.level = 1.0f; e.start = 1.0f; e.t = 0.0f; e.ex = 1.0f; e.stage = Envelope::decay; }
                else e.level = e.start + (1.0f - e.start) * c;
                break;
            }
            case Envelope::decay:
            {
                const auto c = s.decay.advance (e);
                if (e.t >= 1.0f) { e.level = s.sustain; e.stage = Envelope::sustain; }
                else e.level = s.sustain + (e.start - s.sustain) * (1.0f - c);
                break;
            }
            case Envelope::sustain:
                e.level += (s.sustain - e.level) * 0.002f;   // follows a moved Sustain smoothly
                break;
            case Envelope::release:
            {
                const auto c = s.release.advance (e);
                if (e.t >= 1.0f) { e.level = 0.0f; e.stage = Envelope::idle; }
                else e.level = e.start * (1.0f - c);
                break;
            }
        }
    }

    /** The ladder: four one-pole stages solved with their feedback in one step (topology-preserving),
        a soft clip where the feedback meets the input. */
    struct Ladder
    {
        float s1 = 0, s2 = 0, s3 = 0, s4 = 0;

        inline float process (float x, float g, float k, int type) noexcept
        {
            const auto G = g / (1.0f + g);
            const auto G2 = G * G;
            const auto sigma = (G2 * G * s1 + G2 * s2 + G * s3 + s4) / (1.0f + g);
            const auto y4est = (G2 * G2 * x + sigma) / (1.0f + k * G2 * G2);
            auto u = x - k * y4est;
            u = u / (1.0f + std::abs (u) * 0.25f);   // gentle limiting, keeps resonance musical when driven
            const auto stage = [G] (float in, float& s) { const auto v = (in - s) * G; const auto y = v + s; s = y + v; return y; };
            const auto y1 = stage (u, s1), y2 = stage (y1, s2), y3 = stage (y2, s3), y4 = stage (y3, s4);

            switch (type)
            {
                case 1:  return y2;                                              // 12 dB
                case 2:  return u - 4.0f * y1 + 6.0f * y2 - 4.0f * y3 + y4;      // high-pass 24
                case 3:  return 4.0f * (y2 - 2.0f * y3 + y4);                    // band-pass
                default: return y4;
            }
        }

        void clear() noexcept   { s1 = s2 = s3 = s4 = 0.0f; }
    };

    /** The state-variable filter (a trapezoidal SVF). */
    struct Svf
    {
        float ic1 = 0, ic2 = 0;

        inline float process (float x, float g, float k, int type) noexcept
        {
            const auto a1 = 1.0f / (1.0f + g * (g + k));
            const auto v3 = x - ic2;
            const auto v1 = a1 * ic1 + g * a1 * v3;
            const auto v2 = ic2 + g * v1;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;

            switch (type)
            {
                case 1:  return v1 * k;                    // band, peak at unity
                case 2:  return x - k * v1 - v2;           // high
                case 3:  return x - k * v1;                // notch
                default: return v2;                        // low
            }
        }

        void clear() noexcept   { ic1 = ic2 = 0.0f; }
    };

    /** A comb: a delay at the cutoff's period with feedback from the resonance. */
    struct Comb
    {
        std::vector<float> line;
        int write = 0;
        float damp = 0.0f;

        inline float process (float x, float period, float feedback) noexcept
        {
            const auto n = (int) line.size();
            if (n < 4) return x;
            auto readPos = (float) write - juce::jlimit (1.0f, (float) n - 2.0f, period);
            if (readPos < 0.0f) readPos += (float) n;
            if (readPos >= (float) n) readPos -= (float) n;   // a hair under 0 rounds up to n: that is the line's start
            const auto i = (int) readPos;
            const auto f = readPos - (float) i;
            const auto a = line[(size_t) i], b = line[(size_t) ((i + 1) % n)];
            const auto delayed = a + f * (b - a);
            damp += 0.5f * (delayed - damp);
            const auto y = x + feedback * damp;
            line[(size_t) write] = juce::jlimit (-4.0f, 4.0f, y);
            write = write + 1 == n ? 0 : write + 1;
            return y * (1.0f - 0.5f * std::abs (feedback));
        }

        void clear() noexcept   { std::fill (line.begin(), line.end(), 0.0f); damp = 0.0f; write = 0; }
    };

    struct FilterState
    {
        Ladder ladder;
        Svf svf;
        Comb comb;
        void clear() noexcept   { ladder.clear(); svf.clear(); comb.clear(); }
    };

    struct Unison
    {
        double phase = 0.0, increment = 0.0;
        Ramp gainL, gainR;
        int delay = 0;                     // samples until it starts (strum)
        float gate = 1.0f;                 // its fade-in after a strum's wait
        float drift = 0.0f, driftFrom = 0.0f, driftTo = 0.0f, driftT = 1.0f, driftStep = 0.0f;
        float last = 0.0f;                 // its last sample, for FM
        // The plucked string.
        float* line = nullptr;
        int lineSize = 0, write = 0, exciting = 0;
        float lowpass = 0.0f, period = 100.0f, excite = 0.0f;
        juce::uint32 noise = 1;
    };

    struct OscillatorState
    {
        std::array<Unison, maxUnison> unison;
        int level = 0;
        double warpRatio = 1.0;
    };
}

//==============================================================================
struct BuiltInEffects::BasicSynthProcessor::Engine
{
    explicit Engine (BasicSynthProcessor& p) : owner (p) {}

    BasicSynthProcessor& owner;

    //==========================================================================
    // The parameters it reads, found once by ID.
    struct OscParams
    {
        juce::AudioParameterBool* on;
        juce::AudioParameterChoice *table, *warp, *fmFrom;
        juce::AudioParameterFloat *phase, *unison, *strum, *drift;
        juce::AudioParameterBool* randomPhase;
        juce::AudioParameterBool* envOn;
        juce::AudioParameterFloat *envAttack, *envHold, *envDecay, *envSustain;
    };

    std::array<OscParams, numOscillators> oscP {};
    juce::AudioParameterChoice *subOctave = nullptr, *subShape = nullptr, *noiseType = nullptr, *routing = nullptr, *voiceMode = nullptr, *glideMode = nullptr;
    juce::AudioParameterBool* subDirect = nullptr;
    std::array<juce::AudioParameterChoice*, 2> filterType {};
    std::array<juce::AudioParameterFloat*, 2> keyTrack {};
    struct EnvParams { juce::AudioParameterFloat *attack, *decay, *sustain, *release, *curve; };
    std::array<EnvParams, numEnvelopes> envP {};
    juce::AudioParameterFloat *velocitySense = nullptr, *glideTime = nullptr, *bendRange = nullptr;
    struct LfoParams
    {
        juce::AudioParameterChoice *shape, *division, *mode;
        juce::AudioParameterBool* sync;
        juce::AudioParameterFloat *phase, *fade, *smooth;
        std::array<juce::AudioParameterFloat*, numSteps> steps;
    };
    std::array<LfoParams, numLfos> lfoP {};
    struct SlotParams { juce::AudioParameterChoice *source, *destination; juce::AudioParameterFloat* amount; };
    std::array<SlotParams, numSlots> slotP {};
    std::array<juce::AudioParameterFloat*, numMacros> macroP {};
    juce::AudioParameterBool *driveOn = nullptr, *chorusOn = nullptr, *phaserOn = nullptr, *delayOn = nullptr, *reverbOn = nullptr, *pingPong = nullptr;
    juce::AudioParameterChoice *driveType = nullptr, *delayDivision = nullptr;
    juce::AudioParameterFloat *driveTone = nullptr, *driveMix = nullptr, *chorusRate = nullptr, *chorusDepth = nullptr, *phaserRate = nullptr,
                              *phaserFeedback = nullptr, *delayTone = nullptr, *reverbSize = nullptr, *reverbDecay = nullptr, *reverbDamping = nullptr;
    std::array<juce::RangedAudioParameter*, numDestinations> destP {};
    juce::AudioParameterBool* arpOn = nullptr;
    juce::AudioParameterChoice *arpMode = nullptr, *arpDivision = nullptr, *sceneCount = nullptr;
    juce::AudioParameterFloat *arpOctaves = nullptr, *arpGate = nullptr, *arpSwing = nullptr, *evolve = nullptr;

    // Added in 0.24.0: 3-Band EQ, Multiband OTT, Frequency Shifter, Filter FM, Filter Feedback,
    // Sample Noise Pitch/KeyTrack, Secondary Warp (Osc 1-3), and Unison Chord — all off/0 by default.
    juce::AudioParameterBool *eqOn = nullptr, *compOn = nullptr, *freqShiftOn = nullptr, *noiseKeyTrack = nullptr;
    juce::AudioParameterFloat *eqLowGain = nullptr, *eqMidFreq = nullptr, *eqMidGain = nullptr, *eqMidQ = nullptr, *eqHighFreq = nullptr, *eqHighGain = nullptr;
    juce::AudioParameterFloat *compAmount = nullptr, *compGain = nullptr;
    juce::AudioParameterFloat *freqShiftHz = nullptr, *freqShiftMix = nullptr;
    juce::AudioParameterFloat *filter1FmAmount = nullptr, *filterFeedback = nullptr, *noisePitch = nullptr;
    juce::AudioParameterChoice *filter1FmSource = nullptr, *unisonChord = nullptr;
    std::array<juce::AudioParameterFloat*, numFirstOscillators> oscWarp2 {};

    struct ArpNote { int pitch = 60; float velocity = 0.8f; };
    std::vector<ArpNote> arpHeld, arpOrder, arpBase;
    int arpStep = 0, arpActivePitch = -1, arpOffCountdown = 0;
    double arpNextStep = 0.0;
    juce::uint32 arpRng = 0x5f3759dfu;
    juce::MidiBuffer arpOut;

    template <typename T> T* find (const juce::String& id)
    {
        auto* p = dynamic_cast<T*> (owner.parameter (id));
        jassert (p != nullptr);
        return p;
    }

    void bind()
    {
        for (int o = 0; o < numOscillators; ++o)
        {
            const auto n = "osc" + juce::String (o + 1);
            oscP[(size_t) o] = { find<juce::AudioParameterBool> (n + "On"), find<juce::AudioParameterChoice> (n + "Table"), find<juce::AudioParameterChoice> (n + "Warp"),
                                 find<juce::AudioParameterChoice> (n + "FmFrom"),
                                 find<juce::AudioParameterFloat> (n + "Phase"), find<juce::AudioParameterFloat> (n + "Unison"), find<juce::AudioParameterFloat> (n + "UnisonStrum"),
                                 find<juce::AudioParameterFloat> (n + "UnisonDrift"), find<juce::AudioParameterBool> (n + "RandomPhase"),
                                 find<juce::AudioParameterBool> (n + "EnvOn"), find<juce::AudioParameterFloat> (n + "EnvAttack"), find<juce::AudioParameterFloat> (n + "EnvHold"),
                                 find<juce::AudioParameterFloat> (n + "EnvDecay"), find<juce::AudioParameterFloat> (n + "EnvSustain") };
        }

        subOctave = find<juce::AudioParameterChoice> ("subOctave");
        subShape = find<juce::AudioParameterChoice> ("subShape");
        subDirect = find<juce::AudioParameterBool> ("subDirect");
        noiseType = find<juce::AudioParameterChoice> ("noiseType");
        routing = find<juce::AudioParameterChoice> ("filterRouting");

        for (int f = 0; f < 2; ++f)
        {
            filterType[(size_t) f] = find<juce::AudioParameterChoice> ("filter" + juce::String (f + 1) + "Type");
            keyTrack[(size_t) f] = find<juce::AudioParameterFloat> ("filter" + juce::String (f + 1) + "KeyTrack");
        }

        for (int e = 0; e < numEnvelopes; ++e)
        {
            const auto n = "env" + juce::String (e + 1);
            envP[(size_t) e] = { find<juce::AudioParameterFloat> (n + "Attack"), find<juce::AudioParameterFloat> (n + "Decay"), find<juce::AudioParameterFloat> (n + "Sustain"),
                                 find<juce::AudioParameterFloat> (n + "Release"), find<juce::AudioParameterFloat> (n + "Curve") };
        }

        velocitySense = find<juce::AudioParameterFloat> ("ampVelocity");
        voiceMode = find<juce::AudioParameterChoice> ("voiceMode");
        glideMode = find<juce::AudioParameterChoice> ("glideMode");
        glideTime = find<juce::AudioParameterFloat> ("glideTime");
        bendRange = find<juce::AudioParameterFloat> ("bendRange");

        for (int l = 0; l < numLfos; ++l)
        {
            const auto n = "lfo" + juce::String (l + 1);
            auto& p = lfoP[(size_t) l];
            p.shape = find<juce::AudioParameterChoice> (n + "Shape");
            p.division = find<juce::AudioParameterChoice> (n + "Division");
            p.mode = find<juce::AudioParameterChoice> (n + "Mode");
            p.sync = find<juce::AudioParameterBool> (n + "Sync");
            p.phase = find<juce::AudioParameterFloat> (n + "Phase");
            p.fade = find<juce::AudioParameterFloat> (n + "Fade");
            p.smooth = find<juce::AudioParameterFloat> (n + "Smooth");

            for (int s = 0; s < numSteps; ++s)
                p.steps[(size_t) s] = find<juce::AudioParameterFloat> (n + "Step" + juce::String (s + 1));
        }

        for (int s = 0; s < numSlots; ++s)
        {
            const auto n = "mod" + juce::String (s + 1);
            slotP[(size_t) s] = { find<juce::AudioParameterChoice> (n + "Source"), find<juce::AudioParameterChoice> (n + "Destination"), find<juce::AudioParameterFloat> (n + "Amount") };
        }

        for (int m = 0; m < numMacros; ++m)
            macroP[(size_t) m] = find<juce::AudioParameterFloat> ("macro" + juce::String (m + 1));

        driveOn = find<juce::AudioParameterBool> ("fxDriveOn");
        driveType = find<juce::AudioParameterChoice> ("fxDriveType");
        driveTone = find<juce::AudioParameterFloat> ("fxDriveTone");
        driveMix = find<juce::AudioParameterFloat> ("fxDriveMix");
        chorusOn = find<juce::AudioParameterBool> ("fxChorusOn");
        chorusRate = find<juce::AudioParameterFloat> ("fxChorusRate");
        chorusDepth = find<juce::AudioParameterFloat> ("fxChorusDepth");
        phaserOn = find<juce::AudioParameterBool> ("fxPhaserOn");
        phaserRate = find<juce::AudioParameterFloat> ("fxPhaserRate");
        phaserFeedback = find<juce::AudioParameterFloat> ("fxPhaserFeedback");
        delayOn = find<juce::AudioParameterBool> ("fxDelayOn");
        delayDivision = find<juce::AudioParameterChoice> ("fxDelayDivision");
        pingPong = find<juce::AudioParameterBool> ("fxDelayPingPong");
        delayTone = find<juce::AudioParameterFloat> ("fxDelayTone");
        reverbOn = find<juce::AudioParameterBool> ("fxReverbOn");
        reverbSize = find<juce::AudioParameterFloat> ("fxReverbSize");
        reverbDecay = find<juce::AudioParameterFloat> ("fxReverbDecay");
        reverbDamping = find<juce::AudioParameterFloat> ("fxReverbDamping");

        for (int d = 0; d < numDestinations; ++d)
            destP[(size_t) d] = owner.parameter (destinationIds()[d]);

        arpOn = find<juce::AudioParameterBool> ("arpOn");
        arpMode = find<juce::AudioParameterChoice> ("arpMode");
        arpDivision = find<juce::AudioParameterChoice> ("arpDivision");
        arpOctaves = find<juce::AudioParameterFloat> ("arpOctaves");
        arpGate = find<juce::AudioParameterFloat> ("arpGate");
        arpSwing = find<juce::AudioParameterFloat> ("arpSwing");
        evolve = find<juce::AudioParameterFloat> ("evolve");
        sceneCount = find<juce::AudioParameterChoice> ("sceneCount");

        eqOn = find<juce::AudioParameterBool> ("fxEqOn");
        eqLowGain = find<juce::AudioParameterFloat> ("fxEqLowGain");
        eqMidFreq = find<juce::AudioParameterFloat> ("fxEqMidFreq");
        eqMidGain = find<juce::AudioParameterFloat> ("fxEqMidGain");
        eqMidQ = find<juce::AudioParameterFloat> ("fxEqMidQ");
        eqHighFreq = find<juce::AudioParameterFloat> ("fxEqHighFreq");
        eqHighGain = find<juce::AudioParameterFloat> ("fxEqHighGain");
        compOn = find<juce::AudioParameterBool> ("fxCompOn");
        compAmount = find<juce::AudioParameterFloat> ("fxCompAmount");
        compGain = find<juce::AudioParameterFloat> ("fxCompGain");
        freqShiftOn = find<juce::AudioParameterBool> ("fxFreqShiftOn");
        freqShiftHz = find<juce::AudioParameterFloat> ("fxFreqShiftHz");
        freqShiftMix = find<juce::AudioParameterFloat> ("fxFreqShiftMix");
        filter1FmAmount = find<juce::AudioParameterFloat> ("filter1FmAmount");
        filter1FmSource = find<juce::AudioParameterChoice> ("filter1FmSource");
        filterFeedback = find<juce::AudioParameterFloat> ("filterFeedback");
        noisePitch = find<juce::AudioParameterFloat> ("noisePitch");
        noiseKeyTrack = find<juce::AudioParameterBool> ("noiseKeyTrack");
        for (int o = 0; o < numFirstOscillators; ++o)
            oscWarp2[(size_t) o] = find<juce::AudioParameterFloat> ("osc" + juce::String (o + 1) + "Warp2");
        unisonChord = find<juce::AudioParameterChoice> ("unisonChord");
    }

    //==========================================================================
    // What every voice shares, taken at each control tick.
    struct Shared
    {
        std::array<float, numDestinations> base {};    // normalised
        std::array<bool, numOscillators> on {};
        std::array<int, numOscillators> table {}, warp {}, unison {};
        std::array<int, numOscillators> fmFrom {};   // the oscillator (0 to 8) an FM warp takes
        std::array<bool, numOscillators> fmChosen {};   // FM From names it (not Before)
        // Named by an FM From and wanted by an oscillator that is heard (or by another such): worked out and
        // played even when off or at no level, its samples driving that FM and never heard themselves.
        std::array<bool, numOscillators> modulator {};
        // Oscillators 4 to 9 that are off: nothing of theirs is worked out or played (1 to 3 run as they always have).
        std::array<bool, numOscillators> idle {};
        int unisonPerNote = 1;   // the unison voices a note plays: each oscillator on or modulating, its unison
        std::array<float, numOscillators> strumSamples {}, drift {}, phase {};
        std::array<bool, numOscillators> randomPhase {};
        // Each oscillator's own level envelope, when it is on: the attack's step a sample, the hold in
        // samples, what the decay keeps of its way to the sustain level each sample, and that level.
        std::array<bool, numOscillators> levelEnv {};
        std::array<float, numOscillators> levelAttack {}, levelDecay {}, levelSustain {};
        std::array<int, numOscillators> levelHold {};
        int subOctave = 1, subShape = 0, noiseType = 0, routing = 0, voiceMode = 0, glideMode = 0;
        bool subDirect = false;
        std::array<int, 2> filterType {};
        std::array<float, 2> keyTrack {};
        std::array<EnvelopeSettings, numEnvelopes> env {};
        float velocitySense = 1.0f, glideSeconds = 0.0f, bendRange = 2.0f;
        struct Lfo { int shape = 0, mode = 0; bool sync = false; double beats = 1.0; float phase = 0.0f, fadeSamples = 0.0f, smooth = 0.0f; std::array<float, numSteps> steps {}; };
        std::array<Lfo, numLfos> lfo {};
        struct Slot { int source = 0, destination = -1; float amount = 0.0f; };
        std::array<Slot, numSlots> slots {};
        std::array<float, numMacros> macros {};
        bool anyModulation = false;
        float filter1FmAmount = 0.0f, filterFeedback = 0.0f, noisePitch = 0.0f;
        int filter1FmSource = 0, unisonChord = 0;
        bool noiseKeyTrack = false;
        std::array<float, numFirstOscillators> oscWarp2 {};
    };

    Shared shared;

    void readShared()
    {
        auto& s = shared;

        for (int o = 0; o < numOscillators; ++o)
        {
            const auto& p = oscP[(size_t) o];
            s.on[(size_t) o] = p.on->get();
            s.table[(size_t) o] = p.table->getIndex();
            s.warp[(size_t) o] = p.warp->getIndex();
            // Before: the one before it, 1 taking 3 as it always has; each of 4 to 9 the one before it.
            const auto from = p.fmFrom->getIndex();
            s.fmFrom[(size_t) o] = from > 0 ? from - 1 : o < numFirstOscillators ? (o + numFirstOscillators - 1) % numFirstOscillators : o - 1;
            s.fmChosen[(size_t) o] = from > 0;
            s.idle[(size_t) o] = o >= numFirstOscillators && ! s.on[(size_t) o];
            s.unison[(size_t) o] = juce::jlimit (1, maxUnison, juce::roundToInt (p.unison->get()));
            s.strumSamples[(size_t) o] = p.strum->get() * 0.001f * (float) rate;
            s.drift[(size_t) o] = p.drift->get() * 0.01f;
            s.phase[(size_t) o] = p.phase->get() * 0.01f;
            s.randomPhase[(size_t) o] = p.randomPhase->get();
            s.levelEnv[(size_t) o] = p.envOn->get();
            s.levelAttack[(size_t) o] = (float) (1.0 / (juce::jmax (minimumAttackSeconds, (double) p.envAttack->get() * 0.001) * rate));
            s.levelHold[(size_t) o] = (int) ((double) p.envHold->get() * 0.001 * rate);
            // The decay covers 99 % of the way to the sustain level in its time.
            s.levelDecay[(size_t) o] = (float) std::exp (-4.605170186 / (juce::jmax (0.001, (double) p.envDecay->get() * 0.001) * rate));
            s.levelSustain[(size_t) o] = p.envSustain->get() * 0.01f;
        }

        // The silent modulators: FM chosen by an oscillator that is on, or by one of these, two or more deep.
        s.modulator.fill (false);

        for (int depth = 0; depth < numOscillators; ++depth)
            for (int o = 0; o < numOscillators; ++o)
                if ((s.on[(size_t) o] || s.modulator[(size_t) o]) && s.fmChosen[(size_t) o] && s.warp[(size_t) o] == (int) Warp::fm)
                    s.modulator[(size_t) s.fmFrom[(size_t) o]] = true;

        s.unisonPerNote = 0;

        for (int o = 0; o < numOscillators; ++o)
        {
            if (s.modulator[(size_t) o])
                s.idle[(size_t) o] = false;

            if (s.on[(size_t) o] || s.modulator[(size_t) o])
                s.unisonPerNote += s.unison[(size_t) o];
        }

        // The destinations' settings: those of an idle oscillator are never read, so aren't worked out.
        for (int d = 0; d < numFirstDestinations; ++d)
            s.base[(size_t) d] = destP[(size_t) d]->getValue();

        for (int o = numFirstOscillators; o < numOscillators; ++o)
            if (! s.idle[(size_t) o])
                for (int f = 0; f < 9; ++f)
                    s.base[(size_t) oscDest (o, f)] = destP[(size_t) oscDest (o, f)]->getValue();

        for (int d = dEndOfOscillators; d < numDestinations; ++d)
            s.base[(size_t) d] = destP[(size_t) d]->getValue();

        // Patch Scenes / Evolve morph: off by default so existing patches remain bit-identical.
        if (sceneCount != nullptr && sceneCount->getIndex() > 0 && evolve != nullptr)
        {
            const juce::SpinLock::ScopedTryLockType sl (owner.sceneLock);
            if (sl.isLocked())
            {
                const int activeScenes = juce::jmin (BasicSynthProcessor::maxScenes, sceneCount->getIndex() + 1);
                int validCount = 0;
                std::array<int, BasicSynthProcessor::maxScenes> validIdx {};
                for (int i = 0; i < activeScenes; ++i)
                    if (owner.sceneCaptured[(size_t) i])
                        validIdx[(size_t) validCount++] = i;

                if (validCount >= 2)
                {
                    const auto pos = juce::jlimit (0.0f, 1.0f, evolve->get() * 0.01f) * (float) (validCount - 1);
                    const auto i0 = juce::jlimit (0, validCount - 2, (int) std::floor (pos));
                    const auto frac = pos - (float) i0;
                    const auto& a = owner.sceneValues[(size_t) validIdx[(size_t) i0]];
                    const auto& b = owner.sceneValues[(size_t) validIdx[(size_t) (i0 + 1)]];
                    for (int d = 0; d < numDestinations; ++d)
                        s.base[(size_t) d] = a[(size_t) d] + frac * (b[(size_t) d] - a[(size_t) d]);
                }
            }
        }

        s.subOctave = subOctave->getIndex() + 1;
        s.subShape = subShape->getIndex();
        s.subDirect = subDirect->get();
        s.noiseType = noiseType->getIndex();
        s.routing = routing->getIndex();

        for (int f = 0; f < 2; ++f)
        {
            s.filterType[(size_t) f] = filterType[(size_t) f]->getIndex();
            s.keyTrack[(size_t) f] = keyTrack[(size_t) f]->get() * 0.01f;
        }

        for (int e = 0; e < numEnvelopes; ++e)
        {
            const auto& p = envP[(size_t) e];
            auto& out = s.env[(size_t) e];
            // The amp's never jumps: 1.5 ms at least to rise or fall, 3 ms to release.
            const auto least = e == 0 ? minimumAttackSeconds : 0.0;
            const auto seconds = [&] (juce::AudioParameterFloat* t, double minimum) { return juce::jmax (minimum, (double) t->get() * 0.001); };
            const auto stepFor = [this] (double secs) { return secs <= 0.0 ? 1.0f : (float) (1.0 / (secs * rate)); };
            const auto k = p.curve->get() * 0.01f * 6.0f;
            out.attack.set (stepFor (seconds (p.attack, least)), k * 0.5f);
            out.decay.set (stepFor (seconds (p.decay, least)), k);
            out.release.set (stepFor (seconds (p.release, e == 0 ? 0.003 : 0.0)), k);
            out.sustain = p.sustain->get() * 0.01f;
        }

        s.velocitySense = velocitySense->get() * 0.01f;
        s.voiceMode = voiceMode->getIndex();
        s.glideMode = glideMode->getIndex();
        s.glideSeconds = glideTime->get() * 0.001f;
        s.bendRange = bendRange->get();

        for (int l = 0; l < numLfos; ++l)
        {
            const auto& p = lfoP[(size_t) l];
            auto& out = s.lfo[(size_t) l];
            out.shape = p.shape->getIndex();
            out.mode = p.mode->getIndex();
            out.sync = p.sync->get();
            out.beats = divisionBeats (p.division->getIndex());
            out.phase = p.phase->get() * 0.01f;
            out.fadeSamples = p.fade->get() * 0.001f * (float) rate;
            out.smooth = p.smooth->get() * 0.01f;

            for (int i = 0; i < numSteps; ++i)
                out.steps[(size_t) i] = p.steps[(size_t) i]->get() * 0.01f;
        }

        s.anyModulation = false;

        for (int i = 0; i < numSlots; ++i)
        {
            const auto& p = slotP[(size_t) i];
            auto& out = s.slots[(size_t) i];
            out.source = p.source->getIndex();
            out.destination = p.destination->getIndex() - 1;
            out.amount = p.amount->get() * 0.01f;
            s.anyModulation = s.anyModulation || (out.source != 0 && out.destination >= 0 && out.amount != 0.0f);
        }

        for (int m = 0; m < numMacros; ++m)
            s.macros[(size_t) m] = macroP[(size_t) m]->get() * 0.01f;

        s.filter1FmAmount = filter1FmAmount->get() * 0.01f;
        s.filter1FmSource = filter1FmSource->getIndex();
        s.filterFeedback = filterFeedback->get() * 0.01f;
        s.noisePitch = noisePitch->get();
        s.noiseKeyTrack = noiseKeyTrack->get();
        s.unisonChord = unisonChord->getIndex();
        for (int o = 0; o < numFirstOscillators; ++o)
            s.oscWarp2[(size_t) o] = oscWarp2[(size_t) o]->get() * 0.01f;
    }

    //==========================================================================
    struct Voice
    {
        // Where each oscillator's position and warp are now: they move toward their modulated values no
        // faster than the amp may rise, so an envelope that jumps (a note struck again) doesn't change the
        // wave between two samples. `settle` puts them there at once, for a voice starting from silence.
        std::array<float, numOscillators> positionNow {}, warpNow {};
        bool settle = true;
        bool active = false, fading = false, down = false, held = false;
        int note = -1;
        float velocity = 0.0f, randomValue = 0.0f;
        float velocityTarget = 0.0f, velocityStep = 0.0f;   // a legato slide's velocity, reached a tick at a time
        // The envelopes as the filters take them: the envelopes themselves, except just after a held note is
        // struck again while it sounds, when they rise toward them no faster than filterRise a tick (0: not now).
        std::array<float, numEnvelopes> toFilter {};
        float filterRise = 0.0f;
        juce::uint32 age = 0, serial = 0;
        double pitch = 60.0, target = 60.0, glidePerSample = 0.0;
        std::array<Envelope, numEnvelopes> env;
        std::array<double, numLfos> lfoPhase {};
        std::array<float, numLfos> lfoValue {}, lfoSmoothed {};
        juce::int64 sinceStart = 0;
        std::array<OscillatorState, numOscillators> osc;
        // Each oscillator's level envelope: rising (0), held (1) or falling to its sustain level (2).
        struct LevelEnvelope { int stage = 2, held = 0; float level = 1.0f; };
        std::array<LevelEnvelope, numOscillators> levelEnv;
        double subPhase = 0.0, subIncrement = 0.0;
        Rng noiseL, noiseR;
        float pinkL[3] {}, pinkR[3] {}, tiltL = 0, tiltR = 0, crackle = 0, holdL = 0, holdR = 0;
        double holdPhase = 0.0;
        std::array<std::array<FilterState, 2>, 2> filters;   // [filter][channel]
        float dcL = 0, dcR = 0, dcInL = 0, dcInR = 0;
        float fade = 1.0f, fadeStep = 0.0f;
        std::array<float, numDestinations> value {};       // its own settings this tick, normalised
        std::array<Ramp, numOscillators> oscGain, oscRoute;
        Ramp subGain, noiseGain, ampGain, panL, panR;
        std::array<Ramp, 2> cutoffG, resonance, drive;
        std::array<float, 2> combPeriod {};
        float noiseTilt = 0.0f;
        float fbkL = 0.0f, fbkR = 0.0f;
        double noiseSamplePhase = 0.0, noiseSampleInc = 1.0;
    };

    std::array<Voice, numVoices + numFadingVoices> voices;
    std::array<const WaveTables::Bank*, numOscillators> sampledBank {};   // each oscillator's own table, if it has one
    const WaveSynth::NoiseSample* noiseSamplePtr = nullptr;
    std::vector<float> stringMemory;
    juce::uint32 counter = 0, notesStarted = 0;
    double rate = 48000.0, bpm = 120.0;
    juce::int64 clock = 0, lastTick = -1;
    std::array<double, numLfos> globalLfoPhase {};
    std::array<float, numLfos> globalLfoValue {};

    // The controllers, at rest.
    float bend = 0.0f, wheel = 0.0f, channelPressure = 0.0f, volume = 1.0f, expression = 1.0f, ccPan = 0.5f, brightness = 1.0f, ccResonance = 0.0f;
    float brightnessTarget = 1.0f;                 // CC 74 as sent; brightness follows it (see controlSmoothingSeconds)
    std::array<float, numMacros> macrosNow {};     // the macros as the voices take them, following their parameters
    bool pedal = false;
    std::array<float, 128> polyPressure {};
    std::vector<int> heldNotes;   // for mono and legato: the keys down, oldest first
    int lastNote = -1;
    Ramp outGain;

    //==========================================================================
    void prepare (double sampleRate)
    {
        rate = sampleRate;
        // Each string's delay line holds a period of 20 Hz.
        const auto stringSize = (int) std::ceil (rate / 20.0) + 8;
        stringMemory.assign ((size_t) stringSize * maxUnison * numOscillators * voices.size(), 0.0f);
        const auto combSize = (int) std::ceil (rate / 20.0) + 8;
        size_t at = 0;

        for (auto& v : voices)
        {
            for (auto& o : v.osc)
                for (auto& u : o.unison)
                {
                    u.line = stringMemory.data() + at;
                    u.lineSize = stringSize;
                    at += (size_t) stringSize;
                }

            for (auto& f : v.filters)
                for (auto& ch : f)
                {
                    ch.comb.line.assign ((size_t) combSize, 0.0f);
                }
        }

        prepareEffects();
        reset();
    }

    void reset()
    {
        for (auto& v : voices)
        {
            v.active = v.fading = v.down = v.held = false;
            v.note = -1;
            // Everything else it carries, at rest too. A note starts its envelopes, ramps and each
            // oscillator's table level from where the last note left them, so what was played before
            // a reset made the next render differ by a few ten-thousandths of a dB.
            v.env = {};
            v.levelEnv = {};
            v.lfoPhase.fill (0.0);
            v.lfoValue.fill (0.0f);
            v.lfoSmoothed.fill (0.0f);
            v.positionNow.fill (0.0f);
            v.warpNow.fill (0.0f);
            v.settle = true;
            v.fade = 1.0f;
            v.fadeStep = 0.0f;
            v.velocity = v.randomValue = v.noiseTilt = 0.0f;
            v.age = v.serial = 0;
            v.pitch = v.target = 60.0;
            v.glidePerSample = v.subPhase = v.subIncrement = v.holdPhase = 0.0;
            v.sinceStart = 0;
            v.value.fill (0.0f);
            v.oscGain = {};
            v.oscRoute = {};
            v.subGain = v.noiseGain = v.ampGain = v.panL = v.panR = {};
            v.cutoffG = {};
            v.resonance = {};
            v.drive = {};
            v.combPeriod.fill (0.0f);
            v.dcL = v.dcR = v.dcInL = v.dcInR = 0.0f;
            v.fbkL = v.fbkR = 0.0f;
            v.noiseSamplePhase = 0.0;
            v.noiseSampleInc = 1.0;

            for (auto& o : v.osc)
            {
                o.level = 0;
                o.warpRatio = 1.0;

                for (auto& u : o.unison)
                {
                    const auto line = u.line;
                    const auto lineSize = u.lineSize;
                    u = {};
                    u.line = line;
                    u.lineSize = lineSize;
                }
            }
            for (auto& f : v.filters) for (auto& ch : f) ch.clear();
            for (auto& o : v.osc) for (auto& u : o.unison) if (u.line != nullptr) std::fill (u.line, u.line + u.lineSize, 0.0f);
        }

        bend = wheel = channelPressure = 0.0f;
        volume = expression = 1.0f;
        ccPan = 0.5f;
        brightness = brightnessTarget = 1.0f;
        ccResonance = 0.0f;
        pedal = false;
        polyPressure.fill (0.0f);
        heldNotes.clear();
        heldNotes.reserve (128);
        lastNote = -1;
        clock = 0;
        lastTick = -1;
        counter = notesStarted = 0;
        globalLfoPhase.fill (0.0);
        globalLfoValue.fill (0.0f);
        outGain.to (1.0f, true);
        arpHeld.clear();
        arpHeld.reserve (128);
        arpOrder.clear();
        arpOrder.reserve (512);
        arpBase.clear();
        arpBase.reserve (128);
        arpOut.ensureSize (4096);
        arpStep = 0;
        arpActivePitch = -1;
        arpOffCountdown = 0;
        arpNextStep = 0.0;
        arpRng = 0x5f3759dfu;
        resetEffects();
    }

    int sounding() const
    {
        return (int) std::count_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.active && ! v.fading; });
    }

    //==========================================================================
    // Notes.
    Voice* freeVoice()
    {
        for (auto& v : voices)
            if (! v.active)
                return &v;

        // Every slot busy, most of them fading: the fade nearest its end is cut (nearly silent by now).
        Voice* quietest = nullptr;

        for (auto& v : voices)
            if (v.fading && (quietest == nullptr || v.fade < quietest->fade))
                quietest = &v;

        return quietest != nullptr ? quietest : &voices[0];
    }

    void fadeOut (Voice& v)
    {
        if (! v.active || v.fading)
            return;

        v.fading = true;
        v.fadeStep = (float) (1.0 / (fadeSeconds * rate));
        v.down = v.held = false;
    }

    void startFresh (Voice& v, int note, float velocity)
    {
        v.settle = true;
        v.active = true;
        v.fading = false;
        v.fade = 1.0f;
        v.fadeStep = 0.0f;
        v.sinceStart = 0;
        v.fbkL = v.fbkR = 0.0f;
        v.noiseSamplePhase = 0.0;
        v.serial = ++notesStarted;
        v.randomValue = hashNoise (v.serial * 7919u + 17u);

        for (auto& e : v.env)
            e = {};

        for (auto& f : v.filters)
            for (auto& ch : f)
                ch.clear();

        v.dcL = v.dcR = v.dcInL = v.dcInR = 0.0f;
        v.noiseL.state = 0x9e3779b9u ^ (v.serial * 2654435761u);
        v.noiseR.state = 0x7f4a7c15u ^ (v.serial * 40503u);
        // The noise's colouring starts from nothing too, so the same note renders the same whatever the voice played before.
        std::fill (std::begin (v.pinkL), std::end (v.pinkL), 0.0f);
        std::fill (std::begin (v.pinkR), std::end (v.pinkR), 0.0f);
        v.tiltL = v.tiltR = v.crackle = v.holdL = v.holdR = 0.0f;
        v.lfoSmoothed.fill (0.0f);

        // Each oscillator's unison voices: their start phases, fixed or spread at random (the same
        // every time the song plays from its start).
        for (int o = 0; o < numOscillators; ++o)
            for (int u = 0; u < maxUnison; ++u)
            {
                auto& un = v.osc[(size_t) o].unison[(size_t) u];
                const auto seed = v.serial * 977u + (juce::uint32) (o * 31 + u * 7);
                un.phase = shared.randomPhase[(size_t) o] ? (double) (hashNoise (seed) * 0.5f + 0.5f) : (double) shared.phase[(size_t) o];
                un.drift = un.driftFrom = un.driftTo = 0.0f;
                un.driftT = 1.0f;
                un.last = 0.0f;
                un.lowpass = 0.0f;
                un.excite = 0.0f;
                un.exciting = 0;
                un.write = 0;
                un.noise = seed | 1u;

                if (un.line != nullptr && shared.table[(size_t) o] == (int) WaveTables::Table::string)
                    std::fill (un.line, un.line + un.lineSize, 0.0f);
            }

        v.subPhase = 0.0;
        v.holdPhase = 0.0;
        v.pitch = v.target = note;

        // Glide in poly mode, set to Always: from the last note played.
        if (shared.glideMode == 1 && shared.glideSeconds > 0.0f && lastNote >= 0)
            v.pitch = lastNote;

        trigger (v, note, velocity, true);
    }

    /** Starts (or starts again) a voice's note: envelopes from where they are, LFOs set to restart,
        strings plucked and each unison voice's strum wait set. */
    void trigger (Voice& v, int note, float velocity, bool fresh)
    {
        v.note = note;
        v.velocity = v.velocityTarget = velocity;
        v.velocityStep = 0.0f;
        v.down = true;
        v.held = false;
        v.age = ++counter;
        v.target = note;
        setGlide (v);

        // A held sound (its amp sustains) struck again while it sounds: the amp, and what the envelopes do to
        // the filters, rise from where they are over at least retriggerSeconds, as the amp opening at once or a
        // filter envelope opening a resonant filter over a sounding note clicks. Pitch, wave, FM, warp and the
        // oscillators' levels start as they always did, and a one-shot (no sustain: a drum, a hit) is left
        // alone, its strike being its sound; so is a fresh note, or one struck after silence.
        const auto ramp = ! fresh && v.env[0].level > 0.0f && shared.env[0].sustain > 0.0f;
        const auto leastStep = (float) (1.0 / (retriggerSeconds * rate));
        v.filterRise = ramp ? leastStep * (float) controlInterval : 0.0f;

        for (int e = 0; e < numEnvelopes; ++e)
        {
            v.toFilter[(size_t) e] = v.env[(size_t) e].level;
            v.env[(size_t) e].trigger (e == 0 && ramp ? leastStep : 0.0f);
        }

        for (int l = 0; l < numLfos; ++l)
            if (fresh || shared.lfo[(size_t) l].mode != 0)
                v.lfoPhase[(size_t) l] = shared.lfo[(size_t) l].phase;

        v.sinceStart = 0;
        if (fresh)
        {
            v.fbkL = v.fbkR = 0.0f;
            v.noiseSamplePhase = 0.0;
        }

        // The oscillators' level envelopes start again: from nothing on a fresh note, from where they are
        // otherwise. One that is off waits at full level, so switching it on in a note falls from there.
        for (int o = 0; o < numOscillators; ++o)
        {
            auto& e = v.levelEnv[(size_t) o];
            e = shared.levelEnv[(size_t) o] ? Voice::LevelEnvelope { 0, 0, fresh ? 0.0f : e.level } : Voice::LevelEnvelope();
        }

        for (int o = 0; o < numOscillators; ++o)
        {
            const auto n = shared.unison[(size_t) o];

            for (int u = 0; u < maxUnison; ++u)
            {
                auto& un = v.osc[(size_t) o].unison[(size_t) u];
                const auto wait = n > 1 ? juce::roundToInt (shared.strumSamples[(size_t) o] * (float) u / (float) (n - 1)) : 0;
                const auto string = shared.table[(size_t) o] == (int) WaveTables::Table::string;

                // A string is plucked again after its wait, ringing on meanwhile. A wave waits only on a
                // fresh note, silent until then, and fades in when it starts; a sounding one carries on.
                if (string)
                {
                    un.delay = wait;
                    if (wait == 0) un.exciting = -1;
                }
                else
                {
                    un.delay = fresh ? wait : 0;
                    if (fresh && wait > 0) un.gate = 0.0f;
                }
            }
        }

        computeVoice (v, fresh);
    }

    void setGlide (Voice& v)
    {
        if (shared.glideSeconds > 0.0f && std::abs (v.target - v.pitch) > 1.0e-6)
            v.glidePerSample = std::abs (v.target - v.pitch) / juce::jmax (1.0, (double) shared.glideSeconds * rate);
        else
        {
            v.pitch = v.target;
            v.glidePerSample = 0.0;
        }
    }

    Voice* monoVoice()
    {
        Voice* newest = nullptr;

        for (auto& v : voices)
            if (v.active && ! v.fading && (newest == nullptr || v.age > newest->age))
                newest = &v;

        return newest;
    }

    void noteOn (int note, float velocity)
    {
        const auto mode = shared.voiceMode;   // 0 poly, 1 mono, 2 legato

        if (mode != 0)
        {
            const auto wasHeld = ! heldNotes.empty();
            heldNotes.erase (std::remove (heldNotes.begin(), heldNotes.end(), note), heldNotes.end());
            heldNotes.push_back (note);

            if (auto* v = monoVoice())
            {
                // Legato with a key still down: slide there, the envelopes going on.
                if (mode == 2 && wasHeld && v->down)
                {
                    v->note = note;
                    v->target = note;
                    v->age = ++counter;
                    setGlide (*v);

                    // Its velocity comes in over the glide, so what velocity moves slides too.
                    const auto ticks = juce::jmax (1.0, juce::jmax ((double) shared.glideSeconds, velocityGlideSeconds) * rate / controlInterval);
                    v->velocityTarget = velocity;
                    v->velocityStep = (float) ((velocity - v->velocity) / ticks);
                }
                else
                {
                    // Struck again: it glides from where it was only when set to Always, or over a held key.
                    trigger (*v, note, velocity, false);

                    if (! (shared.glideMode == 1 || wasHeld))
                    {
                        v->pitch = v->target;
                        v->glidePerSample = 0.0;
                        computeVoice (*v, false);
                    }
                }

                // Any other voice (left from poly mode) goes.
                for (auto& other : voices)
                    if (&other != v)
                        fadeOut (other);

                lastNote = note;
                return;
            }

            startFresh (*freeVoice(), note, velocity);
            lastNote = note;
            return;
        }

        // Poly: the voice already playing the note, struck again in place.
        for (auto& v : voices)
            if (v.active && ! v.fading && v.note == note)
            {
                trigger (v, note, velocity, false);
                lastNote = note;
                return;
            }

        // All sixteen sounding, or as many as the patch's unison allows (see unisonBudget): the oldest (one
        // released first, if any) fades out to make room, over the 4 ms a voice taken always has.
        const auto limit = juce::jlimit (1, numVoices, unisonBudget / juce::jmax (1, shared.unisonPerNote));

        for (auto playing = sounding(); playing >= limit; --playing)
        {
            Voice* oldest = nullptr;

            for (auto& v : voices)
                if (v.active && ! v.fading)
                {
                    const auto releasing = v.env[0].stage == Envelope::release;
                    const auto oldestReleasing = oldest != nullptr && oldest->env[0].stage == Envelope::release;

                    if (oldest == nullptr || (releasing && ! oldestReleasing) || (releasing == oldestReleasing && v.age < oldest->age))
                        oldest = &v;
                }

            if (oldest == nullptr)
                break;

            fadeOut (*oldest);
        }

        startFresh (*freeVoice(), note, velocity);
        lastNote = note;
    }

    void noteOff (int note)
    {
        if (shared.voiceMode != 0)
        {
            heldNotes.erase (std::remove (heldNotes.begin(), heldNotes.end(), note), heldNotes.end());

            if (auto* v = monoVoice(); v != nullptr && v->note == note && v->down)
            {
                if (! heldNotes.empty())
                {
                    // Back to the key still held, as a monosynth does: sliding in legato, struck in mono.
                    const auto back = heldNotes.back();

                    if (shared.voiceMode == 2)
                    {
                        v->note = back;
                        v->target = back;
                        setGlide (*v);
                    }
                    else
                        trigger (*v, back, v->velocity, false);
                }
                else
                {
                    release (*v);
                }
            }
        }

        // Every voice still holding this note lets go. In poly that is the note's own voices. In mono
        // and legato it is whatever the one voice above did not cover: a voice struck while the patch
        // was still poly (the patch was changed with keys down, or mid-phrase) has no place in the
        // held keys, and went on sounding for ever when this stopped at the mono voice.
        for (auto& v : voices)
            if (v.active && ! v.fading && v.note == note && v.down)
                release (v);
    }

    void release (Voice& v)
    {
        v.down = false;

        if (pedal)
        {
            v.held = true;
            return;
        }

        for (auto& e : v.env)
            e.releaseNow();
    }

    void allOff (bool sound)
    {
        heldNotes.clear();

        for (auto& v : voices)
        {
            if (sound)
                fadeOut (v);
            else if (v.active && ! v.fading)
            {
                v.held = false;
                v.down = false;
                for (auto& e : v.env) e.releaseNow();
            }
        }
    }

    void controller (const juce::MidiMessage& m)
    {
        if (m.isPitchWheel())
        {
            bend = (float) (m.getPitchWheelValue() - 8192) / 8192.0f;
            return;
        }

        if (m.isChannelPressure())
        {
            channelPressure = (float) m.getChannelPressureValue() / 127.0f;
            return;
        }

        if (m.isAftertouch())
        {
            polyPressure[(size_t) juce::jlimit (0, 127, m.getNoteNumber())] = (float) m.getAfterTouchValue() / 127.0f;
            return;
        }

        if (! m.isController())
            return;

        const auto v = (float) m.getControllerValue() / 127.0f;

        switch (m.getControllerNumber())
        {
            case 1:  wheel = v; break;
            case 7:  volume = v; break;
            case 10: ccPan = v; break;
            case 11: expression = v; break;
            case 71: ccResonance = v; break;
            case 74:
                brightnessTarget = v;
                if (std::none_of (voices.begin(), voices.end(), [] (const Voice& x) { return x.active; }))
                    brightness = v;   // nothing to sweep: taken at once, so a note starting with it starts there
                break;
            case 64:
                pedal = m.getControllerValue() >= 64;
                if (! pedal)
                    for (auto& voice : voices)
                        if (std::exchange (voice.held, false))
                            for (auto& e : voice.env) e.releaseNow();
                break;
            case 121:
                bend = wheel = channelPressure = 0.0f;
                volume = expression = brightness = brightnessTarget = 1.0f;
                ccPan = 0.5f;
                ccResonance = 0.0f;
                polyPressure.fill (0.0f);
                pedal = false;
                for (auto& voice : voices)
                    if (std::exchange (voice.held, false))
                        for (auto& e : voice.env) e.releaseNow();
                break;
            default: break;
        }
    }

    //==========================================================================
    // Modulation.
    static float lfoShape (int shape, double phase, const std::array<float, numSteps>& steps) noexcept
    {
        const auto p = (float) (phase - std::floor (phase));
        const auto cycle = (juce::uint32) (juce::int64) std::floor (phase);

        switch (shape)
        {
            case 0: return std::sin (twoPiF * p);
            case 1: return p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
            case 2: return 2.0f * p - 1.0f;
            case 3: return 1.0f - 2.0f * p;
            case 4: return p < 0.5f ? 1.0f : -1.0f;
            case 5: return hashNoise (cycle * 2654435761u + 11u);
            case 6:
            {
                const auto a = hashNoise (cycle * 2654435761u + 11u), b = hashNoise ((cycle + 1) * 2654435761u + 11u);
                const auto t = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * p);
                return a + (b - a) * t;
            }
            case 7: return steps[(size_t) juce::jlimit (0, numSteps - 1, (int) (p * numSteps))];
            case 8: // Smooth 16-point MSEG Catmull-Rom curve through steps
            {
                const auto pos = p * (float) numSteps;
                const auto i1 = juce::jlimit (0, numSteps - 1, (int) std::floor (pos));
                const auto t = pos - std::floor (pos);
                const auto p0 = steps[(size_t) ((i1 + numSteps - 1) % numSteps)];
                const auto p1 = steps[(size_t) i1];
                const auto p2 = steps[(size_t) ((i1 + 1) % numSteps)];
                const auto p3 = steps[(size_t) ((i1 + 2) % numSteps)];
                const auto t2 = t * t, t3 = t2 * t;
                const auto v = 0.5f * ((2.0f * p1) + (-p0 + p2) * t
                                       + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
                return juce::jlimit (-1.0f, 1.0f, v);
            }
            default: return steps[(size_t) juce::jlimit (0, numSteps - 1, (int) (p * numSteps))];
        }
    }

    double lfoHz (int l, float rateNormalised) const
    {
        const auto& s = shared.lfo[(size_t) l];

        if (s.sync)
            return bpm / 60.0 / s.beats;

        return destP[(size_t) lfoRateDest (l)]->convertFrom0to1 (rateNormalised);
    }

    float sourceValue (const Voice* v, int source) const noexcept
    {
        switch (source)
        {
            case env1: case env2: case env3: case env4: return v != nullptr ? v->env[(size_t) (source - env1)].level : 0.0f;
            case lfo1: case lfo2: case lfo3: case lfo4: return v != nullptr ? v->lfoValue[(size_t) lfoOf (source)] : globalLfoValue[(size_t) lfoOf (source)];
            case velocity:   return v != nullptr ? v->velocity : 0.0f;
            case modWheel:   return wheel;
            case aftertouch: return juce::jmax (channelPressure, v != nullptr && v->note >= 0 ? polyPressure[(size_t) v->note] : 0.0f);
            case key:        return v != nullptr ? juce::jlimit (-1.0f, 1.0f, (float) (v->note - 60) / 60.0f) : 0.0f;
            case macro1: case macro2: case macro3: case macro4: return shared.macros[(size_t) (source - macro1)];
            case WaveSynth::random:     return v != nullptr ? v->randomValue : 0.0f;
            default:         return 0.0f;
        }
    }

    void modulate (const Voice* v, std::array<float, numDestinations>& value) const noexcept
    {
        // The settings, each kept in range after the modulation below; those of an idle oscillator are
        // never read, so are left as they are.
        const auto inUse = [this] (auto&& each)
        {
            for (int d = 0; d < numFirstDestinations; ++d)
                each (d);

            for (int o = numFirstOscillators; o < numOscillators; ++o)
                if (! shared.idle[(size_t) o])
                    for (int f = 0; f < 9; ++f)
                        each (oscDest (o, f));

            for (int d = dEndOfOscillators; d < numDestinations; ++d)
                each (d);
        };

        inUse ([&] (int d) { value[(size_t) d] = shared.base[(size_t) d]; });

        if (shared.anyModulation)
        {
            const auto reach = [&] (const auto& slot, float amount)
            {
                const auto toFilter = v != nullptr && slot.source >= env1 && slot.source <= env4
                                      && slot.destination >= dF1Cutoff && slot.destination <= dF2Drive;
                value[(size_t) slot.destination] += amount * (toFilter ? v->toFilter[(size_t) (slot.source - env1)] : sourceValue (v, slot.source));
            };

            // The slots moving another slot's depth first, each at its own depth (one level: a depth slot's
            // own depth moved by another is left as its knob has it).
            bool depthMoved = false;

            for (auto& slot : shared.slots)
                if (slot.source != 0 && slot.destination >= firstSlotDepth && slot.destination < numDestinations)
                {
                    reach (slot, slot.amount);
                    depthMoved = true;
                }

            // Then the rest, each at its depth as moved (its knob's own where nothing moves it).
            for (int i = 0; i < numSlots; ++i)
            {
                const auto& slot = shared.slots[(size_t) i];

                if (slot.source == 0 || slot.destination < 0 || slot.destination >= firstSlotDepth)
                    continue;

                auto amount = slot.amount;
                const auto d = firstSlotDepth + i;

                if (depthMoved && ! juce::exactlyEqual (value[(size_t) d], shared.base[(size_t) d]))
                    amount = plain (d, juce::jlimit (0.0f, 1.0f, value[(size_t) d])) * 0.01f;

                reach (slot, amount);
            }
        }

        // Cutoff (CC 74) takes both filters down as far as eight octaves; Resonance (CC 71) up toward the most.
        if (brightness < 1.0f || ccResonance > 0.0f)
            for (auto [c, r] : { std::pair { dF1Cutoff, dF1Res }, std::pair { dF2Cutoff, dF2Res } })
            {
                value[(size_t) c] -= (1.0f - brightness) * 0.8f;
                value[(size_t) r] += ccResonance * (1.0f - value[(size_t) r]);
            }

        inUse ([&] (int d) { value[(size_t) d] = juce::jlimit (0.0f, 1.0f, value[(size_t) d]); });
    }

    /** A destination of an idle oscillator, whose settings aren't worked out. */
    bool idleDestination (int d) const noexcept
    {
        return d >= numFirstDestinations && d < dEndOfOscillators && shared.idle[(size_t) (numFirstOscillators + (d - numFirstDestinations) / 9)];
    }

    float plain (int d, float normalised) const   { return destP[(size_t) d]->convertFrom0to1 (normalised); }

    /** A voice's settings for the next 16 samples: modulation, pitches, gains and filters, each
        ramped from where it was (or set at once for a note just started). */
    void computeVoice (Voice& v, bool jump)
    {
        // The LFOs first (their rates may be modulated: by last tick's values).
        for (int l = 0; l < numLfos; ++l)
        {
            const auto& s = shared.lfo[(size_t) l];
            double phase;

            if (s.mode == 0)
                phase = globalLfoPhase[(size_t) l];
            else
            {
                phase = v.lfoPhase[(size_t) l];
                if (s.mode == 2) phase = juce::jmin (phase, (double) s.phase + 0.999999);   // once through, then holds
            }

            auto out = lfoShape (s.shape, phase, s.steps);

            if (s.shape == 7 && s.smooth > 0.0f)
            {
                const auto c = 1.0f - s.smooth * 0.97f;
                v.lfoSmoothed[(size_t) l] += c * (out - v.lfoSmoothed[(size_t) l]);
                out = v.lfoSmoothed[(size_t) l];
            }
            else
                v.lfoSmoothed[(size_t) l] = out;

            if (s.fadeSamples > 0.0f)
                out *= juce::jmin (1.0f, (float) v.sinceStart / s.fadeSamples);

            v.lfoValue[(size_t) l] = out;
        }

        modulate (&v, v.value);
        const auto& value = v.value;

        // Pitch: the glide's, the bend's, each oscillator's own, each unison voice's detune and drift.
        const auto bendSemis = bend * shared.bendRange;

        for (int o = 0; o < numOscillators; ++o)
        {
            // An oscillator of 4 to 9 that is off, and has faded out, is left as it is.
            if (auto& gain = v.oscGain[(size_t) o]; shared.idle[(size_t) o] && (jump || std::abs (gain.value) < 1.0e-6f))
            {
                gain.value = gain.step = 0.0f;
                continue;
            }

            auto& os = v.osc[(size_t) o];
            const auto n = shared.unison[(size_t) o];
            // The Pitch knob steps in semitones; modulation moves it smoothly between them (a vibrato of less
            // than a semitone, a slide), so only a value nothing modulates is read in steps.
            const auto pitchAt = (size_t) oscDest (o, fPitch);
            const auto semis = juce::exactlyEqual (value[pitchAt], shared.base[pitchAt]) ? plain ((int) pitchAt, value[pitchAt]) : -24.0f + 48.0f * value[pitchAt];
            const auto cents = plain (oscDest (o, fFine), value[(size_t) oscDest (o, fFine)]);
            const auto detune = plain (oscDest (o, fDetune), value[(size_t) oscDest (o, fDetune)]);
            const auto spread = value[(size_t) oscDest (o, fSpread)];
            const auto pan = plain (oscDest (o, fPan), value[(size_t) oscDest (o, fPan)]) * 0.01f;
            const auto warpAmount = value[(size_t) oscDest (o, fWarp)];
            const auto unisonGain = 1.0f / std::sqrt ((float) n);
            const auto drift = shared.drift[(size_t) o];
            const auto string = shared.table[(size_t) o] == (int) WaveTables::Table::string;
            os.warpRatio = shared.warp[(size_t) o] == (int) Warp::sync ? 1.0 + warpAmount * 7.0 : 1.0;

            for (int u = 0; u < n; ++u)
            {
                auto& un = os.unison[(size_t) u];
                const auto position = n > 1 ? (float) u / (float) (n - 1) * 2.0f - 1.0f : 0.0f;

                // Drift: a slow wander to a new pitch every quarter to half second, its own for each voice.
                if (drift > 0.0f)
                {
                    if (un.driftT >= 1.0f)
                    {
                        un.driftFrom = un.drift;
                        const auto seed = v.serial * 131u + (juce::uint32) (o * 17 + u) * 7u + (juce::uint32) (v.sinceStart >> 12);
                        un.driftTo = hashNoise (seed);
                        un.driftT = 0.0f;
                        un.driftStep = (float) controlInterval / (float) (rate * (0.25 + 0.25 * (hashNoise (seed ^ 0x55u) * 0.5 + 0.5)));
                    }

                    un.driftT = juce::jmin (1.0f, un.driftT + un.driftStep);
                    const auto smooth = un.driftT * un.driftT * (3.0f - 2.0f * un.driftT);
                    un.drift = un.driftFrom + (un.driftTo - un.driftFrom) * smooth;
                }
                else
                    un.drift = 0.0f;

                const auto voiceCents = cents + position * detune + un.drift * drift * 25.0f;
                double chordSemis = 0.0;
                if (shared.unisonChord > 0 && n > 1)
                {
                    static constexpr int chords[8][4] = {
                        { 0, 12,  0, 12 }, // Octave
                        { 0,  7, 12,  7 }, // Fifth
                        { 0,  4,  7, 12 }, // Major
                        { 0,  3,  7, 12 }, // Minor
                        { 0,  2,  7, 12 }, // Sus2
                        { 0,  5,  7, 12 }, // Sus4
                        { 0,  3,  7, 10 }, // Min7
                        { 0,  4,  7, 11 }  // Maj7
                    };
                    chordSemis = (double) chords[juce::jlimit (0, 7, shared.unisonChord - 1)][u & 3];
                }
                const auto note = v.pitch + semis + chordSemis + bendSemis + voiceCents / 100.0;
                const auto hz = 440.0 * std::exp2 ((note - 69.0) / 12.0);
                un.increment = hz / rate;
                un.period = (float) juce::jlimit (2.0, (double) un.lineSize - 4.0, rate / hz);

                float l, r;
                panGains (pan + position * spread, l, r);
                un.gainL.to (l * unisonGain * (string ? 1.6f : 1.0f), jump);
                un.gainR.to (r * unisonGain * (string ? 1.6f : 1.0f), jump);
            }

            os.level = WaveTables::levelFor (os.unison[0].increment * os.warpRatio * (1.0 + detune / 1200.0));
            const auto oscOn = shared.on[(size_t) o];
            const auto oscVolume = value[(size_t) oscDest (o, fVolume)];
            v.oscGain[(size_t) o].to (oscOn ? oscVolume * oscVolume : 0.0f, jump);
            v.oscRoute[(size_t) o].to (value[(size_t) oscDest (o, fRoute)], jump);
        }

        v.subIncrement = 440.0 * std::exp2 ((v.pitch + bendSemis - 69.0) / 12.0 - shared.subOctave) / rate;
        const auto sub = value[(size_t) dSubLevel], noise = value[(size_t) dNoiseLevel];
        v.subGain.to (sub * sub, jump);
        v.noiseGain.to (noise * noise * 0.5f, jump);
        v.noiseTilt = plain (dNoiseColour, value[(size_t) dNoiseColour]) * 0.01f;
        if (noiseSamplePtr != nullptr && ! noiseSamplePtr->samples.empty())
        {
            const double semisShift = (double) shared.noisePitch + (shared.noiseKeyTrack ? (v.pitch - 60.0) : 0.0);
            v.noiseSampleInc = (noiseSamplePtr->sampleRate / rate) * std::exp2 (semisShift / 12.0);
        }

        // The filters: cutoff with key tracking (from middle C), resonance and drive.
        for (int f = 0; f < 2; ++f)
        {
            const auto base = f == 0 ? dF1Cutoff : dF2Cutoff;
            auto hz = plain (base, value[(size_t) base]) * std::exp2 ((float) (v.pitch - 60.0) / 12.0f * shared.keyTrack[(size_t) f]);
            hz = juce::jlimit (16.0f, (float) (rate * 0.45), hz);
            v.cutoffG[(size_t) f].to (std::tan (juce::MathConstants<float>::pi * hz / (float) rate), jump);
            v.combPeriod[(size_t) f] = (float) (rate / hz);
            v.resonance[(size_t) f].to (value[(size_t) base + 1], jump);
            v.drive[(size_t) f].to (juce::Decibels::decibelsToGain (value[(size_t) base + 2] * 24.0f), jump);
        }

        // The amp: level (dB), velocity, pan with the controller's.
        const auto levelDb = plain (dAmpLevel, value[(size_t) dAmpLevel]);
        const auto velocityGain = 1.0f - shared.velocitySense + shared.velocitySense * v.velocity;
        v.ampGain.to (juce::Decibels::decibelsToGain (levelDb, -100.0f) * velocityGain, jump);
        float l, r;
        panGains (plain (dAmpPan, value[(size_t) dAmpPan]) * 0.01f + (ccPan - 0.5f) * 2.0f, l, r);
        v.panL.to (l, jump);
        v.panR.to (r, jump);
    }

    //==========================================================================
    // Rendering.
    inline float oscillatorSample (Voice& v, int o, Unison& un, int warp, float warpAmount, float position, const WaveTables::Level& level) noexcept
    {
        auto phase = un.phase;

        // Optional secondary formant/bend phase warp (Osc 1-3, off when 0 for bit-identity)
        if (o < numFirstOscillators && shared.oscWarp2[(size_t) o] > 0.0f)
        {
            const auto w2 = shared.oscWarp2[(size_t) o];
            const auto w = 0.5f - 0.45f * w2;
            const auto p = (float) phase;
            phase = p < w ? (double) (p * 0.5f / w) : (double) (0.5f + (p - w) * 0.5f / (1.0f - w));
        }

        switch ((Warp) warp)
        {
            case Warp::sync:    phase = phase * v.osc[(size_t) o].warpRatio; phase -= std::floor (phase); break;
            case Warp::bend:
            {
                const auto q = (float) phase * 2.0f - 1.0f, k = warpAmount * 6.0f;
                phase = (double) ((q * (1.0f + k) / (1.0f + k * std::abs (q))) * 0.5f + 0.5f);
                break;
            }
            case Warp::squeeze:
            {
                const auto w = 0.5f - 0.47f * warpAmount;
                const auto p = (float) phase;
                phase = p < w ? (double) (p * 0.5f / w) : (double) (0.5f + (p - w) * 0.5f / (1.0f - w));
                break;
            }
            case Warp::mirror:
            {
                const auto p = (float) phase;
                const auto m = p < 0.5f ? p * 2.0f : (1.0f - p) * 2.0f;
                phase = (double) (p + warpAmount * (m - p));
                break;
            }
            case Warp::fm:
            {
                const auto& from = v.osc[(size_t) shared.fmFrom[(size_t) o]].unison[(size_t) (&un - v.osc[(size_t) o].unison.data())];
                phase += (double) (warpAmount * 1.5f * from.last);
                phase -= std::floor (phase);
                break;
            }
            case Warp::off: case Warp::crush: case Warp::fold: break;
        }

        auto s = WaveTables::read (level, position, phase);

        if (warp == (int) Warp::crush && warpAmount > 0.0f)
        {
            const auto steps = std::exp2 (8.0f - warpAmount * 7.0f);
            s = std::round (s * steps) / steps;
        }
        else if (warp == (int) Warp::fold && warpAmount > 0.0f)
            s = fold (s * (1.0f + warpAmount * 5.0f));

        return s;
    }

    inline float stringSample (Unison& un, float bright, float decayAmount) noexcept
    {
        // Karplus-Strong: a burst of noise into a delay line a period long, round and round
        // through a low-pass that loses a little each time.
        if (un.exciting == -1)
        {
            un.exciting = juce::jmax (2, (int) un.period);
            un.excite = 0.0f;
        }

        float in = 0.0f;

        if (un.exciting > 0)
        {
            un.noise = un.noise * 1664525u + 1013904223u;
            const auto white = (float) (un.noise >> 8) * (2.0f / 16777216.0f) - 1.0f;
            un.excite += (0.15f + 0.85f * bright) * (white - un.excite);
            in = un.excite * 0.8f;
            --un.exciting;
        }

        const auto c = 0.12f + 0.88f * bright;
        // The low-pass delays the loop by about (1 - c) / c samples: taken off the line, so it stays in tune.
        const auto d = juce::jlimit (1.0f, (float) un.lineSize - 3.0f, un.period - (1.0f - c) / c);
        auto read = (float) un.write - d;
        if (read < 0.0f) read += (float) un.lineSize;
        if (read >= (float) un.lineSize) read -= (float) un.lineSize;   // a hair under 0 rounds up to the size
        const auto i = (int) read;
        const auto f = read - (float) i;
        const auto a = un.line[i], b = un.line[i + 1 == un.lineSize ? 0 : i + 1];
        const auto y = a + f * (b - a);
        un.lowpass += c * (y - un.lowpass);
        un.line[un.write] = in + decayAmount * un.lowpass;
        un.write = un.write + 1 == un.lineSize ? 0 : un.write + 1;
        return un.lowpass;
    }

    inline float filterSample (FilterState& st, int type, float x, float g, float res, float drive, float period) noexcept
    {
        if (type == (int) FilterType::off)
            return x;

        // Drive: up to 24 dB into a soft clip, then back down by half of it so it thickens more than
        // it gets louder. `drive` is that gain (1 for none), ramped.
        if (drive > 1.001f)
            x = softClip (x * drive) / std::sqrt (drive);

        switch ((FilterType) type)
        {
            case FilterType::ladder24: case FilterType::ladder12: case FilterType::ladderHigh: case FilterType::ladderBand:
            {
                const auto k = res * 4.1f;
                const auto mode = type - (int) FilterType::ladder24;
                return st.ladder.process (x * (mode <= 1 ? 1.0f + 0.6f * k : 1.0f), g, k, mode);
            }
            case FilterType::svfLow: case FilterType::svfBand: case FilterType::svfHigh: case FilterType::svfNotch:
            {
                const auto k = 2.0f - 1.97f * res;   // damping: 2 (none) down to a sharp peak
                return st.svf.process (x, g, k, type - (int) FilterType::svfLow);
            }
            case FilterType::comb:
                return st.comb.process (x, period, res * 0.97f);
            case FilterType::off:
            default:
                return x;
        }
    }

    void renderVoice (Voice& v, float* outL, float* outR, int count)
    {
        const auto& s = shared;
        const auto serial = s.routing == 0;
        std::array<const WaveTables::Level*, numOscillators> levels {};
        std::array<float, numOscillators> positions {}, warpAmounts {}, decays {};
        // The oscillators this block plays, in order: all but those of 4 to 9 that are off and faded out
        // (a gain ramp only changes at a tick, so this holds for the block).
        std::array<int, numOscillators> playing {};
        int numPlaying = 0;

        for (int o = 0; o < numOscillators; ++o)
            if (! (s.idle[(size_t) o] && v.oscGain[(size_t) o].value == 0.0f && v.oscGain[(size_t) o].step == 0.0f))
                playing[(size_t) numPlaying++] = o;

        for (int k = 0; k < numPlaying; ++k)
        {
            const auto o = playing[(size_t) k];

            const auto* own = s.table[(size_t) o] == (int) WaveTables::Table::sampled ? sampledBank[(size_t) o] : nullptr;
            levels[(size_t) o] = &(own != nullptr ? *own : WaveTables::get ((WaveTables::Table) s.table[(size_t) o])).levels[(size_t) v.osc[(size_t) o].level];
            positions[(size_t) o] = v.value[(size_t) oscDest (o, fPosition)];
            warpAmounts[(size_t) o] = v.value[(size_t) oscDest (o, fWarp)];

            if (v.settle)
            {
                v.positionNow[(size_t) o] = positions[(size_t) o];
                v.warpNow[(size_t) o] = warpAmounts[(size_t) o];
            }
            // A string's warp is how long it rings: 0.15 s up to 15 s to fall 60 dB.
            const auto t60 = 0.15f * std::pow (100.0f, warpAmounts[(size_t) o]);
            const auto hz = (float) (v.osc[(size_t) o].unison[0].increment * rate);
            decays[(size_t) o] = std::pow (10.0f, -3.0f / juce::jmax (0.01f, t60 * juce::jmax (1.0f, hz)));
        }

        v.settle = false;
        const auto slew = (float) (1.0 / (minimumAttackSeconds * rate));
        const auto& subTable = WaveTables::get (s.subShape == 2 ? WaveTables::Table::sub : WaveTables::Table::analog);
        const auto subPosition = s.subShape == 0 ? 0.0f : s.subShape == 1 ? 1.0f / 3.0f : 1.0f;
        const auto& subLevel = subTable.levels[(size_t) WaveTables::levelFor (v.subIncrement)];
        auto& e = v.env;

        for (int i = 0; i < count; ++i)
        {
            for (int k = 0; k < numEnvelopes; ++k)
                advance (e[(size_t) k], s.env[(size_t) k]);

            float f1L = 0, f1R = 0, f2L = 0, f2R = 0, directL = 0, directR = 0;

            for (int k = 0; k < numPlaying; ++k)
            {
                const auto o = playing[(size_t) k];
                auto gain = v.oscGain[(size_t) o].next();
                const auto route = v.oscRoute[(size_t) o].next();
                auto& os = v.osc[(size_t) o];
                const auto n = s.unison[(size_t) o];

                if (s.levelEnv[(size_t) o])
                {
                    auto& le = v.levelEnv[(size_t) o];

                    if (le.stage == 0)
                    {
                        le.level += s.levelAttack[(size_t) o];
                        if (le.level >= 1.0f) { le.level = 1.0f; le.stage = 1; le.held = 0; }
                    }
                    else if (le.stage == 1)
                    {
                        if (++le.held >= s.levelHold[(size_t) o]) le.stage = 2;
                    }
                    else
                        le.level = s.levelSustain[(size_t) o] + (le.level - s.levelSustain[(size_t) o]) * s.levelDecay[(size_t) o];
                }

                if (gain <= 0.0f && v.oscGain[(size_t) o].step == 0.0f)
                {
                    if (! s.modulator[(size_t) o])
                    {
                        for (int u = 0; u < n; ++u) { os.unison[(size_t) u].gainL.next(); os.unison[(size_t) u].gainR.next(); }
                        continue;
                    }

                    gain = 0.0f;   // a silent modulator: played for the FM that takes it, and mixed at nothing
                }

                if (s.levelEnv[(size_t) o])
                    gain *= v.levelEnv[(size_t) o].level;

                const auto string = s.table[(size_t) o] == (int) WaveTables::Table::string;
                float sumL = 0.0f, sumR = 0.0f;
                const auto position = v.positionNow[(size_t) o] += juce::jlimit (-slew, slew, positions[(size_t) o] - v.positionNow[(size_t) o]);
                const auto warpAmount = v.warpNow[(size_t) o] += juce::jlimit (-slew, slew, warpAmounts[(size_t) o] - v.warpNow[(size_t) o]);

                for (int u = 0; u < n; ++u)
                {
                    auto& un = os.unison[(size_t) u];
                    const auto gl = un.gainL.next(), gr = un.gainR.next();

                    float x;

                    if (string)
                    {
                        if (un.delay > 0 && --un.delay == 0)
                            un.exciting = -1;

                        x = stringSample (un, position, decays[(size_t) o]);
                    }
                    else if (un.delay > 0)
                    {
                        --un.delay;
                        un.phase += un.increment;
                        un.phase -= std::floor (un.phase);
                        continue;
                    }
                    else
                    {
                        x = oscillatorSample (v, o, un, s.warp[(size_t) o], warpAmount, position, *levels[(size_t) o]);
                        un.phase += un.increment;
                        un.phase -= std::floor (un.phase);
                    }

                    if (un.gate < 1.0f)
                    {
                        un.gate = juce::jmin (1.0f, un.gate + (float) (1.0 / (minimumAttackSeconds * rate)));
                        x *= un.gate;
                    }

                    un.last = x;
                    sumL += x * gl;
                    sumR += x * gr;
                }

                sumL *= gain;
                sumR *= gain;
                f1L += sumL * (1.0f - route);
                f1R += sumR * (1.0f - route);
                f2L += sumL * route;
                f2R += sumR * route;
            }

            // The sub, after the oscillators' unison: one voice, centred.
            if (const auto sub = v.subGain.next(); sub > 0.0f || v.subGain.step != 0.0f)
            {
                const auto x = WaveTables::read (subLevel, subPosition, v.subPhase) * sub;
                v.subPhase += v.subIncrement;
                v.subPhase -= std::floor (v.subPhase);
                if (s.subDirect) { directL += x; directR += x; }
                else { f1L += x; f1R += x; }
            }
            else
            {
                v.subPhase += v.subIncrement;
                v.subPhase -= std::floor (v.subPhase);
            }

            // Noise: optional pitch-tracked mono noise sample, or white/pink/crackle/digital tilted dark or bright.
            if (const auto noise = v.noiseGain.next(); noise > 0.0f || v.noiseGain.step != 0.0f)
            {
                float nl = 0.0f, nr = 0.0f;

                if (noiseSamplePtr != nullptr && ! noiseSamplePtr->samples.empty())
                {
                    const auto& ns = noiseSamplePtr->samples;
                    const auto len = (int) ns.size();
                    if (v.noiseSamplePhase >= (double) len)
                        v.noiseSamplePhase = std::fmod (v.noiseSamplePhase, (double) len);
                    const int i0 = juce::jlimit (0, len - 1, (int) v.noiseSamplePhase);
                    const int i1 = (i0 + 1 < len) ? i0 + 1 : 0;
                    const float frac = (float) (v.noiseSamplePhase - (double) i0);
                    const float smp = ns[(size_t) i0] + frac * (ns[(size_t) i1] - ns[(size_t) i0]);
                    v.noiseSamplePhase += v.noiseSampleInc;
                    nl = nr = smp * 0.75f;
                }
                else
                {
                    nl = v.noiseL.next();
                    nr = v.noiseR.next();

                    switch (s.noiseType)
                    {
                        case 1:
                            v.pinkL[0] = 0.99765f * v.pinkL[0] + nl * 0.0990460f; v.pinkL[1] = 0.96300f * v.pinkL[1] + nl * 0.2965164f; v.pinkL[2] = 0.57000f * v.pinkL[2] + nl * 1.0526913f;
                            v.pinkR[0] = 0.99765f * v.pinkR[0] + nr * 0.0990460f; v.pinkR[1] = 0.96300f * v.pinkR[1] + nr * 0.2965164f; v.pinkR[2] = 0.57000f * v.pinkR[2] + nr * 1.0526913f;
                            nl = (v.pinkL[0] + v.pinkL[1] + v.pinkL[2] + nl * 0.1848f) * 0.25f;
                            nr = (v.pinkR[0] + v.pinkR[1] + v.pinkR[2] + nr * 0.1848f) * 0.25f;
                            break;
                        case 2:
                            v.crackle *= 0.995f;
                            if (std::abs (nl) > 0.996f) v.crackle = nl > 0.0f ? 1.0f : -1.0f;
                            nl = v.crackle * (0.5f + 0.5f * nr);
                            nr = v.crackle * (0.5f - 0.5f * nr);
                            break;
                        case 3:
                            v.holdPhase += v.subIncrement * 8.0 * std::exp2 (2.0 * v.noiseTilt);
                            if (v.holdPhase >= 1.0) { v.holdPhase -= std::floor (v.holdPhase); v.holdL = nl; v.holdR = nr; }
                            nl = v.holdL;
                            nr = v.holdR;
                            break;
                        default: break;
                    }
                }

                if (s.noiseType != 3 && noiseSamplePtr == nullptr)
                {
                    v.tiltL += 0.15f * (nl - v.tiltL);
                    v.tiltR += 0.15f * (nr - v.tiltR);
                    const auto t = v.noiseTilt;
                    nl = t < 0.0f ? nl + (v.tiltL - nl) * -t : nl + (nl - v.tiltL - nl) * t * 0.85f;
                    nr = t < 0.0f ? nr + (v.tiltR - nr) * -t : nr + (nr - v.tiltR - nr) * t * 0.85f;
                }

                const auto route = v.value[(size_t) oscDest (0, fRoute)];   // follows oscillator 1's route
                f1L += nl * noise * (1.0f - route); f1R += nr * noise * (1.0f - route);
                f2L += nl * noise * route;          f2R += nr * noise * route;
            }

            // The filters, in series (filter 2 after filter 1, sources routed to 2 joining there) or side by side.
            auto g1 = v.cutoffG[0].next();
            const auto g2 = v.cutoffG[1].next();
            const auto r1 = v.resonance[0].next(), r2 = v.resonance[1].next();
            const auto d1 = v.drive[0].next(), d2 = v.drive[1].next();

            // Optional audio-rate Filter 1 cutoff FM & post-filter feedback loop (0 = exact bypass)
            if (s.filter1FmAmount > 0.0f)
            {
                const int fmOsc = juce::jlimit (0, numFirstOscillators - 1, s.filter1FmSource);
                const float fmSig = v.osc[(size_t) fmOsc].unison[0].last;
                g1 = juce::jlimit (0.0008f, 6.0f, g1 * std::exp2 (fmSig * s.filter1FmAmount * 1.4f));
            }
            if (s.filterFeedback > 0.0f)
            {
                f1L += std::tanh (v.fbkL * 1.6f) * s.filterFeedback * 0.72f;
                f1R += std::tanh (v.fbkR * 1.6f) * s.filterFeedback * 0.72f;
            }

            auto& fs = v.filters;
            float l, r;

            if (serial)
            {
                const auto f1OutL = filterSample (fs[0][0], s.filterType[0], f1L, g1, r1, d1, v.combPeriod[0]);
                const auto f1OutR = filterSample (fs[0][1], s.filterType[0], f1R, g1, r1, d1, v.combPeriod[0]);
                if (s.filterFeedback > 0.0f) { v.fbkL = f1OutL; v.fbkR = f1OutR; }
                l = filterSample (fs[1][0], s.filterType[1], f1OutL + f2L, g2, r2, d2, v.combPeriod[1]);
                r = filterSample (fs[1][1], s.filterType[1], f1OutR + f2R, g2, r2, d2, v.combPeriod[1]);
            }
            else
            {
                const auto f1OutL = filterSample (fs[0][0], s.filterType[0], f1L, g1, r1, d1, v.combPeriod[0]);
                const auto f1OutR = filterSample (fs[0][1], s.filterType[0], f1R, g1, r1, d1, v.combPeriod[0]);
                if (s.filterFeedback > 0.0f) { v.fbkL = f1OutL; v.fbkR = f1OutR; }
                l = f1OutL + filterSample (fs[1][0], s.filterType[1], f2L, g2, r2, d2, v.combPeriod[1]);
                r = f1OutR + filterSample (fs[1][1], s.filterType[1], f2R, g2, r2, d2, v.combPeriod[1]);
            }

            l += directL;
            r += directR;

            // A DC blocker (about 8 Hz), for drive and asymmetric waves; before the amp, so a voice
            // faded or released to nothing ends at exactly nothing, its blocker's tail with it.
            const auto coefficient = 1.0f - (float) (50.0 / rate);
            const auto yl = l - v.dcInL + coefficient * v.dcL;
            const auto yr = r - v.dcInR + coefficient * v.dcR;
            v.dcInL = l; v.dcInR = r; v.dcL = yl; v.dcR = yr;

            // The amp, its pan, and the fade of a voice taken or silenced.
            const auto amp = e[0].level * v.ampGain.next();
            const auto pl = v.panL.next(), pr = v.panR.next();
            auto fade = 1.0f;

            if (v.fading)
            {
                v.fade = juce::jmax (0.0f, v.fade - v.fadeStep);
                fade = v.fade;
            }

            outL[i] += yl * amp * pl * fade;
            outR[i] += yr * amp * pr * fade;

            ++v.sinceStart;

            if ((v.fading && v.fade <= 0.0f) || e[0].stage == Envelope::idle)
            {
                v.active = v.fading = false;
                v.note = -1;
                return;
            }
        }
    }

    //==========================================================================
    /** The control tick: the shared settings read again, the LFOs moved on, every voice's
        settings worked out afresh, and the readings for the window. */
    void tick()
    {
        readShared();

        // CC 74 and the macros follow a move over a few tens of milliseconds while notes sound, so their steps
        // don't step the filters (a comb's delay jumping crackles); with nothing sounding they are taken at once.
        {
            const auto quiet = std::none_of (voices.begin(), voices.end(), [] (const Voice& v) { return v.active; });
            const auto k = (float) (1.0 - std::exp (-controlInterval / (controlSmoothingSeconds * rate)));
            const auto follow = [quiet, k] (float& now, float target)
            {
                now = quiet || std::abs (target - now) < 1.0e-4f ? target : now + k * (target - now);
            };

            follow (brightness, brightnessTarget);

            for (int m = 0; m < numMacros; ++m)
            {
                follow (macrosNow[(size_t) m], shared.macros[(size_t) m]);
                shared.macros[(size_t) m] = macrosNow[(size_t) m];
            }
        }

        // A free-running LFO's rate takes the sources every voice shares (the macros, the wheel, pressure
        // and the free-running LFOs themselves, a tick behind); a retriggered LFO's rate is each voice's own.
        std::array<float, numDestinations> global;
        modulate (nullptr, global);

        for (int l = 0; l < numLfos; ++l)
        {
            const auto hz = lfoHz (l, global[(size_t) lfoRateDest (l)]);
            globalLfoPhase[(size_t) l] += hz * controlInterval / rate;
            globalLfoValue[(size_t) l] = lfoShape (shared.lfo[(size_t) l].shape, globalLfoPhase[(size_t) l] + shared.lfo[(size_t) l].phase, shared.lfo[(size_t) l].steps);
        }

        Voice* newest = nullptr;

        for (auto& v : voices)
        {
            if (! v.active)
                continue;

            // Glide moves the pitch on a tick at a time.
            if (v.glidePerSample > 0.0)
            {
                const auto step = v.glidePerSample * controlInterval;
                v.pitch = v.pitch < v.target ? juce::jmin (v.target, v.pitch + step) : juce::jmax (v.target, v.pitch - step);
                if (juce::exactlyEqual (v.pitch, v.target)) v.glidePerSample = 0.0;
            }

            for (int l = 0; l < numLfos; ++l)
                v.lfoPhase[(size_t) l] += lfoHz (l, v.value[(size_t) lfoRateDest (l)]) * controlInterval / rate;

            if (v.filterRise > 0.0f)
            {
                auto rising = false;

                for (int e = 0; e < numEnvelopes; ++e)
                {
                    auto& f = v.toFilter[(size_t) e];
                    const auto level = v.env[(size_t) e].level;
                    if (level > f + v.filterRise) { f += v.filterRise; rising = true; }
                    else f = level;
                }

                if (! rising)
                    v.filterRise = 0.0f;
            }
            else
            {
                for (int e = 0; e < numEnvelopes; ++e)
                    v.toFilter[(size_t) e] = v.env[(size_t) e].level;
            }

            if (v.velocityStep != 0.0f)
            {
                v.velocity += v.velocityStep;

                if (v.velocityStep > 0.0f ? v.velocity >= v.velocityTarget : v.velocity <= v.velocityTarget)
                {
                    v.velocity = v.velocityTarget;
                    v.velocityStep = 0.0f;
                }
            }

            computeVoice (v, false);

            if (! v.fading && (newest == nullptr || v.age > newest->age))
                newest = &v;
        }

        // The effects follow the global sources (the newest voice's envelopes and LFOs).
        modulate (newest, fxValue);
        setEffects();

        for (int d = 0; d < numDestinations; ++d)
            owner.readings.destination[(size_t) d].store (newest != nullptr && ! idleDestination (d) ? newest->value[(size_t) d] : (d >= dFxDrive && d < dEndOfFirst ? fxValue[(size_t) d] : -1.0f), std::memory_order_relaxed);

        for (int l = 0; l < numLfos; ++l)
            owner.readings.lfo[(size_t) l].store (newest != nullptr ? newest->lfoValue[(size_t) l] : globalLfoValue[(size_t) l], std::memory_order_relaxed);

        for (int k = 0; k < numEnvelopes; ++k)
            owner.readings.envelope[(size_t) k].store (newest != nullptr ? newest->env[(size_t) k].level : 0.0f, std::memory_order_relaxed);

        owner.readings.sounding.store (sounding(), std::memory_order_relaxed);
        outGain.to (volume * volume * expression * expression, false);
    }

    //==========================================================================
    // The effects.
    std::array<float, numDestinations> fxValue {};
    Ramp driveMixRamp, chorusMixRamp, phaserMixRamp, delayMixRamp, reverbMixRamp;
    Modulation::DelayCore chorus;
    Modulation::PhaserCore phaser;
    RoomReverb::Core reverb;
    RoomReverb::Settings reverbSettings;
    std::vector<float> delayL, delayR;
    int delayWrite = 0;
    float delaySamples = 0.0f, delayLowL = 0.0f, delayLowR = 0.0f, driveLowL = 0.0f, driveLowR = 0.0f, driveDcL = 0, driveDcR = 0, driveDcInL = 0, driveDcInR = 0;
    float crushHoldL = 0.0f, crushHoldR = 0.0f, crushPhase = 0.0f;
    bool chorusLive = false, phaserLive = false, reverbLive = false;

    // Tier 2 FX state: 3-Band RBJ EQ, 3-Band Multiband OTT Dynamics, and 8th-order Hilbert SSB Frequency Shifter
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
        void reset() noexcept { z1 = z2 = 0.0f; }
        inline float process (float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void setLowShelf (double sr, double hz, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit (20.0, sr * 0.45, hz) / sr;
            const double cw = std::cos (w0), sw = std::sin (w0);
            const double alpha = sw * 0.70710678;
            const double twoSqrtA = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) + (A - 1.0) * cw + twoSqrtA;
            b0 = (float) (A * ((A + 1.0) - (A - 1.0) * cw + twoSqrtA) / a0);
            b1 = (float) (2.0 * A * ((A - 1.0) - (A + 1.0) * cw) / a0);
            b2 = (float) (A * ((A + 1.0) - (A - 1.0) * cw - twoSqrtA) / a0);
            a1 = (float) (-2.0 * ((A - 1.0) + (A + 1.0) * cw) / a0);
            a2 = (float) (((A + 1.0) + (A - 1.0) * cw - twoSqrtA) / a0);
        }
        void setHighShelf (double sr, double hz, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit (20.0, sr * 0.45, hz) / sr;
            const double cw = std::cos (w0), sw = std::sin (w0);
            const double alpha = sw * 0.70710678;
            const double twoSqrtA = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * cw + twoSqrtA;
            b0 = (float) (A * ((A + 1.0) + (A - 1.0) * cw + twoSqrtA) / a0);
            b1 = (float) (-2.0 * A * ((A - 1.0) + (A + 1.0) * cw) / a0);
            b2 = (float) (A * ((A + 1.0) + (A - 1.0) * cw - twoSqrtA) / a0);
            a1 = (float) (2.0 * ((A - 1.0) - (A + 1.0) * cw) / a0);
            a2 = (float) (((A + 1.0) - (A - 1.0) * cw - twoSqrtA) / a0);
        }
        void setPeak (double sr, double hz, double q, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w0 = juce::MathConstants<double>::twoPi * juce::jlimit (20.0, sr * 0.45, hz) / sr;
            const double cw = std::cos (w0), sw = std::sin (w0);
            const double alpha = sw / (2.0 * juce::jlimit (0.2, 12.0, q));
            const double a0 = 1.0 + alpha / A;
            b0 = (float) ((1.0 + alpha * A) / a0);
            b1 = (float) ((-2.0 * cw) / a0);
            b2 = (float) ((1.0 - alpha * A) / a0);
            a1 = (float) ((-2.0 * cw) / a0);
            a2 = (float) ((1.0 - alpha / A) / a0);
        }
    };
    std::array<std::array<Biquad, 3>, 2> eqBands {}; // [ch][low/mid/high]

    // 3-Band OTT crossover & envelope state (180 Hz / 2500 Hz)
    std::array<float, 2> ottLp1 {}, ottLp2 {};
    std::array<float, 3> ottEnv { 1e-4f, 1e-4f, 1e-4f };

    // Hilbert SSB Frequency Shifter state (Olli Niemitalo 8th-order allpass pair)
    struct Allpass2
    {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        void reset() noexcept { x1 = x2 = y1 = y2 = 0.0; }
        inline double process (double x, double a2) noexcept
        {
            const double y = a2 * (x + y2) - x2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
        }
    };
    std::array<std::array<Allpass2, 4>, 2> fsApA {}, fsApB {};
    std::array<double, 2> fsDelayB {};
    double fsPhase = 0.0;

    void prepareEffects()
    {
        chorus.prepare (rate, 2);
        phaser.prepare (rate, 2);
        reverb.prepare (rate);
        delayL.assign ((size_t) (rate * 4.0) + 4, 0.0f);
        delayR.assign (delayL.size(), 0.0f);
    }

    void resetEffects()
    {
        chorus.reset();
        phaser.reset();
        reverb.reset();
        std::fill (delayL.begin(), delayL.end(), 0.0f);
        std::fill (delayR.begin(), delayR.end(), 0.0f);
        delayWrite = 0;
        delaySamples = -1.0f;
        delayLowL = delayLowR = driveLowL = driveLowR = driveDcL = driveDcR = driveDcInL = driveDcInR = 0.0f;
        crushHoldL = crushHoldR = crushPhase = 0.0f;
        for (auto* r : { &driveMixRamp, &chorusMixRamp, &phaserMixRamp, &delayMixRamp, &reverbMixRamp }) r->to (0.0f, true);
        chorusLive = phaserLive = reverbLive = false;
        reverbSettings = {};
        reverbSettings.mixPercent = -1.0;
        for (auto& ch : eqBands) for (auto& b : ch) b.reset();
        ottLp1 = {}; ottLp2 = {}; ottEnv = { 1e-4f, 1e-4f, 1e-4f };
        for (auto& ch : fsApA) for (auto& a : ch) a.reset();
        for (auto& ch : fsApB) for (auto& a : ch) a.reset();
        fsDelayB = {};
        fsPhase = 0.0;
    }

    float fxPlain (int d) const   { return plain (d, fxValue[(size_t) d]); }

    void setEffects()
    {
        // Each effect's mix ramps to 0 when it is switched off, so switching never clicks.
        driveMixRamp.to (driveOn->get() ? driveMix->get() * 0.01f : 0.0f, false);
        chorusMixRamp.to (chorusOn->get() ? fxPlain (dFxChorus) * 0.01f : 0.0f, false);
        phaserMixRamp.to (phaserOn->get() ? fxPlain (dFxPhaser) * 0.01f : 0.0f, false);
        delayMixRamp.to (delayOn->get() ? fxPlain (dFxDelayMix) * 0.01f : 0.0f, false);
        reverbMixRamp.to (reverbOn->get() ? fxPlain (dFxReverb) * 0.01f : 0.0f, false);

        if (chorusOn->get() || chorusLive)
        {
            Modulation::Delay d;
            d.rateHz = chorusRate->get();
            d.delayMs = 8.0;
            d.depthMs = chorusDepth->get() * 0.01 * 12.0;
            d.feedback = 0.0;
            d.mixPercent = 100.0;   // wet only: mixed here
            d.spreadDegrees = 120.0;
            chorus.set (d);
        }

        if (phaserOn->get() || phaserLive)
        {
            Modulation::Phaser p;
            p.rateHz = phaserRate->get();
            p.lowHz = 200.0;
            p.highHz = juce::jmin (6000.0, rate * 0.4);
            p.stages = 8;
            p.feedback = phaserFeedback->get() * 0.01 * 0.9;
            p.mixPercent = 100.0;
            p.spreadDegrees = 90.0;
            phaser.set (p);
        }

        if (reverbOn->get() || reverbLive)
        {
            RoomReverb::Settings r;
            r.preDelayMs = 12.0;
            r.decaySeconds = reverbDecay->get();
            r.sizePercent = 50.0 + reverbSize->get();
            r.dampingPercent = reverbDamping->get();
            r.widthPercent = 100.0;
            r.mixPercent = 100.0;

            if (! juce::exactlyEqual (r.decaySeconds, reverbSettings.decaySeconds) || ! juce::exactlyEqual (r.sizePercent, reverbSettings.sizePercent)
                || ! juce::exactlyEqual (r.dampingPercent, reverbSettings.dampingPercent) || reverbSettings.mixPercent < 0.0)
            {
                reverbSettings = r;
                reverb.set (r);
            }
        }

        const auto target = (float) (divisionBeats (delayDivision->getIndex()) * 60.0 / bpm * rate);
        delayTarget = juce::jlimit (1.0f, (float) delayL.size() - 4.0f, target);
        delaySamples = delaySamples < 0.0f ? delayTarget : delaySamples;   // the line's length at most, from the first block

        if (eqOn->get())
        {
            const double lg = eqLowGain->get(), mf = eqMidFreq->get(), mg = eqMidGain->get(), mq = eqMidQ->get();
            const double hf = eqHighFreq->get(), hg = eqHighGain->get();
            for (int ch = 0; ch < 2; ++ch)
            {
                eqBands[(size_t) ch][0].setLowShelf (rate, 120.0, lg);
                eqBands[(size_t) ch][1].setPeak (rate, mf, mq, mg);
                eqBands[(size_t) ch][2].setHighShelf (rate, hf, hg);
            }
        }
    }

    float delayTarget = 1.0f;

    static float saturate (int type, float x) noexcept
    {
        switch (type)
        {
            case 1:  return juce::jlimit (-1.0f, 1.0f, x);                                      // hard
            case 2:  return x >= 0.0f ? std::tanh (x) : std::tanh (x * 0.6f) / 0.6f * 0.8f;    // tube: uneven halves
            case 3:  { const auto y = std::tanh (x * 3.0f + 0.35f * std::abs (x)); return y; }  // fuzz: gated, rectified edge
            case 4:  return fold (x);
            default: return std::tanh (x);                                                     // soft
        }
    }

    void renderEffects (float* l, float* r, int n)
    {
        // Drive.
        if (driveMixRamp.value > 0.0f || driveMixRamp.step != 0.0f)
        {
            const auto type = driveType->getIndex();
            const auto amount = fxValue[(size_t) dFxDrive];
            const auto gain = juce::Decibels::decibelsToGain (amount * 36.0f);
            const auto makeup = 1.0f / (1.0f + amount * 1.2f);
            const auto tone = 1.0f - std::exp (-twoPiF * driveTone->get() / (float) rate);
            const auto crush = type == 5;
            const auto crushRate = 1.0f - amount * 0.94f;
            const auto crushSteps = std::exp2 (12.0f - amount * 9.0f);

            for (int i = 0; i < n; ++i)
            {
                const auto mix = driveMixRamp.next();
                float wl, wr;

                if (crush)
                {
                    crushPhase += crushRate;
                    if (crushPhase >= 1.0f) { crushPhase -= 1.0f; crushHoldL = l[i]; crushHoldR = r[i]; }
                    wl = std::round (crushHoldL * crushSteps) / crushSteps;
                    wr = std::round (crushHoldR * crushSteps) / crushSteps;
                }
                else
                {
                    wl = saturate (type, l[i] * gain) * makeup;
                    wr = saturate (type, r[i] * gain) * makeup;
                }

                driveLowL += tone * (wl - driveLowL);
                driveLowR += tone * (wr - driveLowR);
                // Its own DC blocker: the uneven curves leave an offset.
                const auto c = 1.0f - (float) (60.0 / rate);
                const auto yl = driveLowL - driveDcInL + c * driveDcL, yr = driveLowR - driveDcInR + c * driveDcR;
                driveDcInL = driveLowL; driveDcInR = driveLowR; driveDcL = yl; driveDcR = yr;
                l[i] += mix * (yl - l[i]);
                r[i] += mix * (yr - r[i]);
            }
        }

        const auto wetPass = [this, n, l, r] (Ramp& mixRamp, auto&& process)
        {
            float* wet[] = { scratch.data(), scratch.data() + controlInterval };
            std::copy (l, l + n, wet[0]);
            std::copy (r, r + n, wet[1]);
            process (wet);

            for (int i = 0; i < n; ++i)
            {
                const auto mix = mixRamp.next();
                l[i] += mix * (wet[0][i] - l[i]);
                r[i] += mix * (wet[1][i] - r[i]);
            }
        };

        // Chorus and phaser: wet against dry.
        chorusLive = chorusMixRamp.value > 0.0f || chorusMixRamp.step != 0.0f;
        if (chorusLive)
            wetPass (chorusMixRamp, [this, n] (float** w) { chorus.process (w, 2, n); });

        phaserLive = phaserMixRamp.value > 0.0f || phaserMixRamp.step != 0.0f;
        if (phaserLive)
            wetPass (phaserMixRamp, [this, n] (float** w) { phaser.process (w, 2, n); });

        // Delay: tempo-synced, its feedback darkened, ping-pong across the sides; added to the dry sound.
        if (delayMixRamp.value > 0.0f || delayMixRamp.step != 0.0f)
        {
            const auto size = (int) delayL.size();
            const auto feedback = fxPlain (dFxDelayFeedback) * 0.01f * 0.95f;
            const auto tone = 1.0f - std::exp (-twoPiF * delayTone->get() / (float) rate);
            const auto ping = pingPong->get();

            for (int i = 0; i < n; ++i)
            {
                const auto mix = delayMixRamp.next();
                delaySamples += 0.001f * (delayTarget - delaySamples);   // a tempo change glides rather than jumps
                auto read = (float) delayWrite - delaySamples;
                if (read < 0.0f) read += (float) size;
                if (read >= (float) size) read -= (float) size;   // a hair under 0 rounds up to the size
                const auto j = (int) read;
                const auto f = read - (float) j;
                const auto j2 = j + 1 == size ? 0 : j + 1;
                const auto dl = delayL[(size_t) j] + f * (delayL[(size_t) j2] - delayL[(size_t) j]);
                const auto dr = delayR[(size_t) j] + f * (delayR[(size_t) j2] - delayR[(size_t) j]);
                delayLowL += tone * (dl - delayLowL);
                delayLowR += tone * (dr - delayLowR);

                if (ping)
                {
                    delayL[(size_t) delayWrite] = (l[i] + r[i]) * 0.5f + feedback * delayLowR;
                    delayR[(size_t) delayWrite] = feedback * delayLowL;
                }
                else
                {
                    delayL[(size_t) delayWrite] = l[i] + feedback * delayLowL;
                    delayR[(size_t) delayWrite] = r[i] + feedback * delayLowR;
                }

                delayWrite = delayWrite + 1 == size ? 0 : delayWrite + 1;
                l[i] += mix * dl;
                r[i] += mix * dr;
            }
        }

        // Reverb: added to the dry sound.
        reverbLive = reverbMixRamp.value > 0.0f || reverbMixRamp.step != 0.0f;
        if (reverbLive)
        {
            float* wet[] = { scratch.data(), scratch.data() + controlInterval };
            std::copy (l, l + n, wet[0]);
            std::copy (r, r + n, wet[1]);
            reverb.process (wet, 2, n);

            for (int i = 0; i < n; ++i)
            {
                const auto mix = reverbMixRamp.next();
                l[i] += mix * wet[0][i];
                r[i] += mix * wet[1][i];
            }
        }

        // Frequency Shifter (Hilbert SSB, bypassed cleanly when off)
        if (freqShiftOn->get())
        {
            const float mix = freqShiftMix->get() * 0.01f;
            const double hz = (double) freqShiftHz->get();
            if (mix > 0.001f && std::abs (hz) > 0.01)
            {
                static constexpr double cA2[4] { 0.47940086558884, 0.87621849353931, 0.9765975895082, 0.99749925593555 };
                static constexpr double cB2[4] { 0.16175849836770, 0.73302893234149, 0.94534970032911, 0.99059915668453 };
                const double phInc = juce::MathConstants<double>::twoPi * hz / rate;

                for (int i = 0; i < n; ++i)
                {
                    const double cs = std::cos (fsPhase), sn = std::sin (fsPhase);
                    fsPhase += phInc;
                    if (fsPhase > juce::MathConstants<double>::twoPi) fsPhase -= juce::MathConstants<double>::twoPi;
                    else if (fsPhase < -juce::MathConstants<double>::twoPi) fsPhase += juce::MathConstants<double>::twoPi;

                    float* chPtr[2] = { l, r };
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const double x = (double) chPtr[ch][i];
                        double a = x, b = x;
                        for (int st = 0; st < 4; ++st) { a = fsApA[(size_t) ch][(size_t) st].process (a, cA2[st]); b = fsApB[(size_t) ch][(size_t) st].process (b, cB2[st]); }
                        const double bDel = fsDelayB[(size_t) ch];
                        fsDelayB[(size_t) ch] = b;
                        const float shifted = (float) (a * cs - bDel * sn);
                        chPtr[ch][i] += mix * (shifted - chPtr[ch][i]);
                    }
                }
            }
        }

        // 3-Band EQ (bypassed cleanly when off)
        if (eqOn->get())
        {
            for (int i = 0; i < n; ++i)
            {
                float xl = l[i], xr = r[i];
                for (int b = 0; b < 3; ++b)
                {
                    xl = eqBands[0][(size_t) b].process (xl);
                    xr = eqBands[1][(size_t) b].process (xr);
                }
                l[i] = xl;
                r[i] = xr;
            }
        }

        // 3-Band Multiband OTT Dynamics (bypassed cleanly when off)
        if (compOn->get())
        {
            const float amt = compAmount->get() * 0.01f;
            if (amt > 0.001f)
            {
                const float makeup = juce::Decibels::decibelsToGain (compGain->get());
                const float cLo = 1.0f - std::exp (-twoPiF * 180.0f / (float) rate);
                const float cHi = 1.0f - std::exp (-twoPiF * 2500.0f / (float) rate);
                const float att = 1.0f - std::exp (-1.0f / (0.005f * (float) rate));
                const float rel = 1.0f - std::exp (-1.0f / (0.080f * (float) rate));

                for (int i = 0; i < n; ++i)
                {
                    ottLp1[0] += cLo * (l[i] - ottLp1[0]);
                    ottLp1[1] += cLo * (r[i] - ottLp1[1]);
                    ottLp2[0] += cHi * (l[i] - ottLp2[0]);
                    ottLp2[1] += cHi * (r[i] - ottLp2[1]);

                    const float bandL[3] = { ottLp1[0], ottLp2[0] - ottLp1[0], l[i] - ottLp2[0] };
                    const float bandR[3] = { ottLp1[1], ottLp2[1] - ottLp1[1], r[i] - ottLp2[1] };

                    float sumL = 0.0f, sumR = 0.0f;
                    for (int b = 0; b < 3; ++b)
                    {
                        const float lvl = std::max (std::abs (bandL[b]), std::abs (bandR[b]));
                        const float coef = lvl > ottEnv[(size_t) b] ? att : rel;
                        ottEnv[(size_t) b] += coef * (lvl - ottEnv[(size_t) b]);
                        const float envDb = juce::Decibels::gainToDecibels (ottEnv[(size_t) b], -80.0f);
                        float gainDb = 0.0f;
                        if (envDb > -18.0f)
                            gainDb = (-18.0f - envDb) * 0.72f; // downward squeeze above -18 dB
                        else if (envDb > -60.0f && envDb < -30.0f)
                            gainDb = std::min (12.0f, (-30.0f - envDb) * 0.48f); // upward OTT lift
                        const float g = juce::Decibels::decibelsToGain (gainDb + 3.0f);
                        sumL += bandL[b] * g;
                        sumR += bandR[b] * g;
                    }
                    const float wl = std::tanh (sumL * makeup * 0.85f) / 0.85f;
                    const float wr = std::tanh (sumR * makeup * 0.85f) / 0.85f;
                    l[i] += amt * (wl - l[i]);
                    r[i] += amt * (wr - r[i]);
                }
            }
        }
    }

    std::array<float, 2 * controlInterval> scratch {};

    //==========================================================================
    void process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        const auto n = buffer.getNumSamples();
        buffer.clear();

        // A sampled table set or taken away since the last block: taken up now, unless it is being swapped this instant.
        if (const auto generation = owner.sampledGeneration.load (std::memory_order_acquire); generation != owner.sampledSeen.load (std::memory_order_relaxed))
        {
            const juce::SpinLock::ScopedTryLockType lock (owner.sampledLock);

            if (lock.isLocked())
            {
                for (int o = 0; o < numOscillators; ++o)
                    sampledBank[(size_t) o] = owner.sampled[(size_t) o] != nullptr ? &owner.sampled[(size_t) o]->bank : nullptr;
                noiseSamplePtr = owner.noiseSample.get();

                owner.sampledSeen.store (generation, std::memory_order_release);
            }
        }

        if (auto* head = owner.getPlayHead())
            if (const auto position = head->getPosition())
                if (const auto b = position->getBpm())
                    bpm = juce::jlimit (20.0, 999.0, *b);

        // Built-in Arpeggiator: bypassed completely when arpOn is false for bit-identity.
        const juce::MidiBuffer* activeMidi = &midi;
        if (arpOn != nullptr && arpOn->get())
        {
            arpOut.clear();
            const auto divBeats = divisionBeats (arpDivision->getIndex());
            const auto baseStep = juce::jmax (64.0, divBeats * (60.0 / bpm) * rate);
            const auto sw = juce::jlimit (0.5, 0.75, (double) arpSwing->get() * 0.01);
            const auto gateFrac = juce::jlimit (0.05, 0.99, (double) arpGate->get() * 0.01);
            const auto modeIdx = arpMode->getIndex();
            const auto numOct = juce::jlimit (1, 4, juce::roundToInt (arpOctaves->get()));

            auto rebuildArp = [&]
            {
                arpOrder.clear();
                if (arpHeld.empty())
                    return;
                arpBase = arpHeld;
                if (modeIdx != 4)
                    std::sort (arpBase.begin(), arpBase.end(), [] (const ArpNote& a, const ArpNote& b) { return a.pitch < b.pitch; });
                for (int o = 0; o < numOct; ++o)
                    for (const auto& an : arpBase)
                        if (an.pitch + 12 * o <= 127)
                            arpOrder.push_back ({ an.pitch + 12 * o, an.velocity });
                if (modeIdx == 1 || modeIdx == 3)
                    std::reverse (arpOrder.begin(), arpOrder.end());
                if ((modeIdx == 2 || modeIdx == 3) && arpOrder.size() > 2)
                    for (size_t k = arpOrder.size() - 2; k >= 1; --k)
                        arpOrder.push_back (arpOrder[k]);
            };

            auto it = midi.cbegin();
            for (int sIdx = 0; sIdx < n; ++sIdx)
            {
                bool changed = false;
                while (it != midi.cend() && (*it).samplePosition <= sIdx)
                {
                    const auto m = (*it).getMessage();
                    ++it;
                    if (m.isNoteOn())
                    {
                        const bool wasEmpty = arpHeld.empty();
                        const auto p = m.getNoteNumber();
                        arpHeld.erase (std::remove_if (arpHeld.begin(), arpHeld.end(), [p] (const ArpNote& a) { return a.pitch == p; }), arpHeld.end());
                        arpHeld.push_back ({ p, m.getFloatVelocity() });
                        if (wasEmpty) { arpStep = 0; arpNextStep = 0.0; }
                        changed = true;
                    }
                    else if (m.isNoteOff())
                    {
                        const auto p = m.getNoteNumber();
                        arpHeld.erase (std::remove_if (arpHeld.begin(), arpHeld.end(), [p] (const ArpNote& a) { return a.pitch == p; }), arpHeld.end());
                        changed = true;
                    }
                    else if (m.isAllNotesOff() || m.isAllSoundOff())
                    {
                        arpHeld.clear(); arpOrder.clear();
                        if (arpActivePitch >= 0) { arpOut.addEvent (juce::MidiMessage::noteOff (1, arpActivePitch), sIdx); arpActivePitch = -1; }
                        arpOut.addEvent (m, sIdx);
                    }
                    else
                    {
                        arpOut.addEvent (m, sIdx);
                    }
                }
                if (changed)
                {
                    rebuildArp();
                    if (arpOrder.empty() && arpActivePitch >= 0)
                    {
                        arpOut.addEvent (juce::MidiMessage::noteOff (1, arpActivePitch), sIdx);
                        arpActivePitch = -1;
                        arpOffCountdown = 0;
                    }
                }
                if (arpActivePitch >= 0 && arpOffCountdown > 0 && --arpOffCountdown == 0)
                {
                    arpOut.addEvent (juce::MidiMessage::noteOff (1, arpActivePitch), sIdx);
                    arpActivePitch = -1;
                }
                if (! arpOrder.empty())
                {
                    if (arpNextStep <= 0.0)
                    {
                        if (arpActivePitch >= 0)
                            arpOut.addEvent (juce::MidiMessage::noteOff (1, arpActivePitch), sIdx);
                        int pick = 0;
                        if (modeIdx == 5)
                        {
                            arpRng = arpRng * 1664525u + 1013904223u;
                            pick = (int) ((arpRng >> 8) % (juce::uint32) arpOrder.size());
                        }
                        else
                            pick = arpStep % (int) arpOrder.size();

                        const auto& chosen = arpOrder[(size_t) pick];
                        arpOut.addEvent (juce::MidiMessage::noteOn (1, chosen.pitch, chosen.velocity), sIdx);
                        arpActivePitch = chosen.pitch;
                        const double stepLen = (arpStep % 2 == 0) ? (baseStep * 2.0 * sw) : (baseStep * 2.0 * (1.0 - sw));
                        arpNextStep += juce::jmax (32.0, stepLen);
                        arpOffCountdown = juce::jmax (16, (int) std::lround (stepLen * gateFrac));
                        ++arpStep;
                    }
                    arpNextStep -= 1.0;
                }
            }
            activeMidi = &arpOut;
        }
        else if (arpActivePitch >= 0)
        {
            arpHeld.clear();
            arpOrder.clear();
            arpActivePitch = -1;
            arpOffCountdown = 0;
        }

        std::array<float, controlInterval> l {}, r {};
        auto event = activeMidi->cbegin();
        const auto eventEnd = activeMidi->cend();
        int pos = 0;

        while (pos < n)
        {
            // The tick comes first at its sample; then the events at that sample.
            if (clock % controlInterval == 0 && lastTick != clock)
            {
                lastTick = clock;
                tick();
            }

            for (; event != eventEnd && (*event).samplePosition <= pos; ++event)
                handle ((*event).getMessage());

            const auto toTick = (int) (controlInterval - clock % controlInterval);
            auto end = juce::jmin (n, pos + toTick);

            if (event != eventEnd)
                end = juce::jmin (end, juce::jmax (pos + 1, (*event).samplePosition));

            const auto count = end - pos;
            std::fill (l.begin(), l.begin() + count, 0.0f);
            std::fill (r.begin(), r.begin() + count, 0.0f);

            for (auto& v : voices)
                if (v.active)
                    renderVoice (v, l.data(), r.data(), count);

            renderEffects (l.data(), r.data(), count);

            for (int i = 0; i < count; ++i)
            {
                const auto g = outGain.next();
                l[(size_t) i] *= g;
                r[(size_t) i] *= g;
            }

            if (buffer.getNumChannels() == 1)
            {
                auto* out = buffer.getWritePointer (0, pos);
                for (int i = 0; i < count; ++i) out[i] = 0.5f * (l[(size_t) i] + r[(size_t) i]);
            }
            else
            {
                buffer.copyFrom (0, pos, l.data(), count);
                buffer.copyFrom (1, pos, r.data(), count);

                for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
                    buffer.copyFrom (ch, pos, buffer, ch % 2, pos, count);
            }

            pos = end;
            clock += count;
        }

        midi.clear();
    }

    void handle (const juce::MidiMessage& m)
    {
        if (m.isNoteOn())
        {
            noteOn (m.getNoteNumber(), m.getFloatVelocity());

            if (auto* c = owner.consoleForAudio.load (std::memory_order_acquire))
                c->notePlayed (m.getNoteNumber());
        }
        else if (m.isNoteOff())
            noteOff (m.getNoteNumber());
        else if (m.isAllSoundOff())
            allOff (true);
        else if (m.isAllNotesOff())
            allOff (false);
        else
            controller (m);
    }
};

//==============================================================================
namespace BuiltInEffects
{
namespace
{
    juce::PluginDescription synthDescription()
    {
        juce::PluginDescription d;
        d.name = d.descriptiveName = "Torqwave Synth";
        d.pluginFormatName = formatName;
        d.category = "Instrument";
        d.manufacturerName = "Torqwave";
        d.version = "1";
        d.fileOrIdentifier = basicSynthId;
        d.uniqueId = d.deprecatedUid = 0x53425359;   // "SBSY", as it has always been
        d.isInstrument = true;
        d.numInputChannels = 0;
        d.numOutputChannels = 2;
        return d;
    }

    // The settings it had before 0.20.0, by ID.
    const juce::StringArray oldIds { "wave", "level", "attack", "decay", "sustain", "release", "cutoff", "resonance",
                                     "osc2Wave", "osc2Octave", "osc2Detune", "osc2Level", "osc3Wave", "osc3Octave", "osc3Detune", "osc3Level",
                                     "filterEnv", "filterDecay", "velocityToFilter", "glide" };
}

juce::PluginDescription basicSynthDescription()
{
    return synthDescription();
}

BasicSynthProcessor::BasicSynthProcessor()
    : BuiltInEffect (synthDescription(), "TORQWAVE_BASIC_SYNTH", false, true)
{
    using namespace WaveSynth;
    const auto percent = juce::NormalisableRange<float> (0.0f, 100.0f);
    const auto bipolar = juce::NormalisableRange<float> (-100.0f, 100.0f);
    const auto time = [] (float most) { return juce::NormalisableRange<float> (0.0f, most, 0.0f, 0.3f); };
    // Cutoffs move in octaves: a tenth of the knob is an octave (20 Hz to 20 kHz is ten of them).
    const auto hz = juce::NormalisableRange<float> (20.0f, 20000.0f,
                                                     [] (float, float, float x) { return 20.0f * std::pow (1000.0f, x); },
                                                     [] (float, float, float v) { return std::log (juce::jlimit (20.0f, 20000.0f, v) / 20.0f) / std::log (1000.0f); });
    const auto keep = [this] (juce::RangedAudioParameter* p) { byId[p->paramID] = p; return p; };

    const auto addOscillator = [&] (int o)
    {
        const auto id = "osc" + juce::String (o);
        const auto name = "Osc " + juce::String (o) + " ";
        keep (addBool (id + "On", name + "On", o == 1));
        keep (addChoice (id + "Table", name + "Table", WaveTables::names(), 0));
        keep (addFloat (id + "Position", name + "Position", percent, o == 1 ? 66.67f : 0.0f, "%"));
        keep (addChoice (id + "Warp", name + "Warp", warpNames(), 0));
        keep (addFloat (id + "WarpAmount", name + "Warp Amount", percent, 0.0f, "%"));
        keep (addFloat (id + "Pitch", name + "Pitch", { -24.0f, 24.0f, 1.0f }, 0.0f, "st"));
        keep (addFloat (id + "Fine", name + "Fine", { -100.0f, 100.0f }, 0.0f, "ct"));
        keep (addFloat (id + "Volume", name + "Level", percent, 80.0f, "%"));
        keep (addFloat (id + "Pan", name + "Pan", bipolar, 0.0f, "+%"));
        keep (addFloat (id + "Phase", name + "Phase", percent, 0.0f, "%"));
        keep (addBool (id + "RandomPhase", name + "Random Phase", true));
        keep (addFloat (id + "Unison", name + "Unison", { 1.0f, (float) maxUnison, 1.0f }, 1.0f, "voices"));
        keep (addFloat (id + "UnisonDetune", name + "Detune", { 0.0f, 100.0f, 0.0f, 0.5f }, 15.0f, "ct"));
        keep (addFloat (id + "UnisonSpread", name + "Spread", percent, 70.0f, "%"));
        keep (addFloat (id + "UnisonStrum", name + "Strum", { 0.0f, 60.0f, 0.0f, 0.6f }, 0.0f, "ms"));
        keep (addFloat (id + "UnisonDrift", name + "Drift", percent, 0.0f, "%"));
        keep (addFloat (id + "Route", name + "Filter Route", percent, 0.0f, "%"));
    };

    for (int o = 1; o <= numFirstOscillators; ++o)
        addOscillator (o);

    keep (addFloat ("subLevel", "Sub Level", percent, 0.0f, "%"));
    keep (addChoice ("subOctave", "Sub Octave", { "-1 oct", "-2 oct" }, 0));
    keep (addChoice ("subShape", "Sub Shape", { "Sine", "Triangle", "Round Square" }, 0));
    keep (addBool ("subDirect", "Sub Direct", false));
    keep (addFloat ("noiseLevel", "Noise Level", percent, 0.0f, "%"));
    keep (addChoice ("noiseType", "Noise Type", { "White", "Pink", "Crackle", "Digital" }, 0));
    keep (addFloat ("noiseColour", "Noise Colour", bipolar, 0.0f, "+%"));

    for (int f = 1; f <= 2; ++f)
    {
        const auto id = "filter" + juce::String (f);
        const auto name = "Filter " + juce::String (f) + " ";
        keep (addChoice (id + "Type", name + "Type", filterNames(), f == 1 ? (int) FilterType::ladder24 : (int) FilterType::off));
        keep (addFloat (id + "Cutoff", name + "Cutoff", hz, f == 1 ? 8000.0f : 2000.0f, "Hz"));
        keep (addFloat (id + "Resonance", name + "Resonance", percent, 10.0f, "%"));
        keep (addFloat (id + "Drive", name + "Drive", percent, 0.0f, "%"));
        keep (addFloat (id + "KeyTrack", name + "Key Track", percent, 0.0f, "%"));
    }

    keep (addChoice ("filterRouting", "Filter Routing", { "Serial", "Parallel" }, 0));
    keep (addFloat ("ampLevel", "Amp Level", { -40.0f, 6.0f }, -9.0f, "dB"));
    keep (addFloat ("ampPan", "Amp Pan", bipolar, 0.0f, "+%"));
    keep (addFloat ("ampVelocity", "Velocity", percent, 70.0f, "%"));

    for (int e = 1; e <= numEnvelopes; ++e)
    {
        const auto id = "env" + juce::String (e);
        const auto name = (e == 1 ? juce::String ("Amp Env ") : "Env " + juce::String (e) + " ");
        keep (addFloat (id + "Attack", name + "Attack", time (10000.0f), e == 1 ? 2.0f : 0.0f, "ms"));
        keep (addFloat (id + "Decay", name + "Decay", time (10000.0f), e == 1 ? 300.0f : 400.0f, "ms"));
        keep (addFloat (id + "Sustain", name + "Sustain", percent, e == 1 ? 80.0f : 0.0f, "%"));
        keep (addFloat (id + "Release", name + "Release", time (10000.0f), e == 1 ? 120.0f : 300.0f, "ms"));
        keep (addFloat (id + "Curve", name + "Curve", bipolar, 50.0f, "+%"));
    }

    keep (addChoice ("voiceMode", "Voice Mode", { "Poly", "Mono", "Legato" }, 0));
    keep (addChoice ("glideMode", "Glide Mode", { "Overlapping", "Always" }, 0));
    keep (addFloat ("glideTime", "Glide", time (2000.0f), 0.0f, "ms"));
    keep (addFloat ("bendRange", "Bend Range", { 0.0f, 24.0f, 1.0f }, 2.0f, "st"));

    const auto addLfo = [&] (int l)
    {
        const auto id = "lfo" + juce::String (l);
        const auto name = "LFO " + juce::String (l) + " ";
        keep (addChoice (id + "Shape", name + "Shape", lfoShapeNames(), 0));
        keep (addBool (id + "Sync", name + "Sync", false));
        keep (addFloat (id + "Rate", name + "Rate", { 0.01f, 40.0f, 0.0f, 0.3f }, l == 1 ? 2.0f : 0.5f, "Hz"));
        keep (addChoice (id + "Division", name + "Division", divisionNames(), 7));
        keep (addChoice (id + "Mode", name + "Mode", { "Free", "Retrigger", "One Shot" }, 1));
        keep (addFloat (id + "Phase", name + "Phase", percent, 0.0f, "%"));
        keep (addFloat (id + "Fade", name + "Fade In", time (5000.0f), 0.0f, "ms"));
        keep (addFloat (id + "Smooth", name + "Smooth", percent, 0.0f, "%"));

        for (int s = 1; s <= numSteps; ++s)
        {
            // A falling pattern with accents, so Steps does something when first chosen.
            const auto start = (s % 4 == 1) ? 100.0f : (s % 2 == 0 ? -40.0f : 30.0f);
            keep (addFloat (id + "Step" + juce::String (s), name + "Step " + juce::String (s), bipolar, start, "+%"));
        }
    };

    for (int l = 1; l <= numFirstLfos; ++l)
        addLfo (l);

    juce::StringArray destinationChoices { "None" };
    destinationChoices.addArray (destinationNames());

    const auto addSlot = [&] (int s)
    {
        const auto id = "mod" + juce::String (s);
        const auto name = "Mod " + juce::String (s) + " ";
        keep (addChoice (id + "Source", name + "Source", sourceNames(), 0));
        keep (addChoice (id + "Destination", name + "Destination", destinationChoices, 0));
        keep (addFloat (id + "Amount", name + "Amount", bipolar, 0.0f, "+%"));
    };

    for (int s = 1; s <= 8; ++s)
        addSlot (s);

    for (int m = 1; m <= numMacros; ++m)
        keep (addFloat ("macro" + juce::String (m), "Macro " + juce::String (m), percent, 0.0f, "%"));

    keep (addBool ("fxDriveOn", "Drive On", false));
    keep (addChoice ("fxDriveType", "Drive Type", { "Soft", "Hard", "Tube", "Fuzz", "Fold", "Crush" }, 0));
    keep (addFloat ("fxDriveAmount", "Drive Amount", percent, 30.0f, "%"));
    keep (addFloat ("fxDriveTone", "Drive Tone", { 500.0f, 20000.0f, 0.0f, 0.3f }, 12000.0f, "Hz"));
    keep (addFloat ("fxDriveMix", "Drive Mix", percent, 100.0f, "%"));
    keep (addBool ("fxChorusOn", "Chorus On", false));
    keep (addFloat ("fxChorusRate", "Chorus Rate", { 0.05f, 5.0f, 0.0f, 0.5f }, 0.6f, "Hz"));
    keep (addFloat ("fxChorusDepth", "Chorus Depth", percent, 50.0f, "%"));
    keep (addFloat ("fxChorusMix", "Chorus Mix", percent, 50.0f, "%"));
    keep (addBool ("fxPhaserOn", "Phaser On", false));
    keep (addFloat ("fxPhaserRate", "Phaser Rate", { 0.02f, 5.0f, 0.0f, 0.5f }, 0.3f, "Hz"));
    keep (addFloat ("fxPhaserFeedback", "Phaser Feedback", percent, 50.0f, "%"));
    keep (addFloat ("fxPhaserMix", "Phaser Mix", percent, 50.0f, "%"));
    keep (addBool ("fxDelayOn", "Delay On", false));
    keep (addChoice ("fxDelayDivision", "Delay Time", divisionNames(), 9));
    keep (addFloat ("fxDelayFeedback", "Delay Feedback", percent, 35.0f, "%"));
    keep (addBool ("fxDelayPingPong", "Delay Ping-Pong", true));
    keep (addFloat ("fxDelayTone", "Delay Tone", { 500.0f, 20000.0f, 0.0f, 0.3f }, 5000.0f, "Hz"));
    keep (addFloat ("fxDelayMix", "Delay Mix", percent, 25.0f, "%"));
    keep (addBool ("fxReverbOn", "Reverb On", false));
    keep (addFloat ("fxReverbSize", "Reverb Size", percent, 60.0f, "%"));
    keep (addFloat ("fxReverbDecay", "Reverb Decay", { 0.2f, 20.0f, 0.0f, 0.4f }, 2.5f, "s"));
    keep (addFloat ("fxReverbDamping", "Reverb Damping", percent, 45.0f, "%"));
    keep (addFloat ("fxReverbMix", "Reverb Mix", percent, 25.0f, "%"));

    // Added in 0.20.0's signal console, after the rest so every earlier parameter keeps its place:
    // slots 9 to 16, and a level envelope for each oscillator (off: its level as the knob has it).
    for (int s = 9; s <= numFirstSlots; ++s)
        addSlot (s);

    const auto addLevelEnvelope = [&] (int o)
    {
        const auto id = "osc" + juce::String (o) + "Env";
        const auto name = "Osc " + juce::String (o) + " Level ";
        keep (addBool (id + "On", name + "Envelope", false));
        keep (addFloat (id + "Attack", name + "Attack", time (10000.0f), 0.0f, "ms"));
        keep (addFloat (id + "Hold", name + "Hold", time (10000.0f), 0.0f, "ms"));
        keep (addFloat (id + "Decay", name + "Decay", time (10000.0f), 400.0f, "ms"));
        keep (addFloat (id + "Sustain", name + "Sustain", percent, 100.0f, "%"));
    };

    for (int o = 1; o <= numFirstOscillators; ++o)
        addLevelEnvelope (o);

    // Added with nine oscillators, after everything else so every earlier parameter keeps its place: oscillators 4
    // to 9 (off, so a patch that doesn't name them sounds as it did), then each oscillator's FM From.
    for (int o = numFirstOscillators + 1; o <= numOscillators; ++o)
    {
        addOscillator (o);
        addLevelEnvelope (o);
    }

    for (int o = 1; o <= numOscillators; ++o)
        keep (addChoice ("osc" + juce::String (o) + "FmFrom", "Osc " + juce::String (o) + " FM From", fmFromNames(), 0));

    // Added in 0.23.0, after everything else so every earlier parameter keeps its place: LFOs 3 and 4, and slots
    // 17 to 24. A slot is off until it has a source, so a patch or session that doesn't name them sounds as it did.
    for (int l = numFirstLfos + 1; l <= numLfos; ++l)
        addLfo (l);

    for (int s = numFirstSlots + 1; s <= numSlots; ++s)
        addSlot (s);

    // Added in 0.23.0: built-in arpeggiator and patch scene morphing ("Evolve"), off by default.
    keep (addBool   ("arpOn", "Arp On", false));
    keep (addChoice ("arpMode", "Arp Mode", { "Up", "Down", "Up-Down", "Down-Up", "As Played", "Random" }, 0));
    keep (addChoice ("arpDivision", "Arp Rate", divisionNames(), 13)); // 1/16
    keep (addFloat  ("arpOctaves", "Arp Octaves", { 1.0f, 4.0f, 1.0f }, 1.0f, "oct"));
    keep (addFloat  ("arpGate", "Arp Gate", { 5.0f, 100.0f }, 75.0f, "%"));
    keep (addFloat  ("arpSwing", "Arp Swing", { 50.0f, 75.0f }, 50.0f, "%"));
    keep (addFloat  ("evolve", "Evolve", percent, 0.0f, "%"));
    keep (addChoice ("sceneCount", "Scenes", { "Off", "2 Scenes", "3 Scenes", "4 Scenes" }, 0));

    // Added in 0.24.0: 3-Band EQ, Multiband OTT, Frequency Shifter, Filter FM & Feedback,
    // Sample Noise Pitch/KeyTrack, Secondary Warp (Osc 1-3), and Unison Chord — all off/0 by default.
    keep (addBool   ("fxEqOn", "EQ On", false));
    keep (addFloat  ("fxEqLowGain", "EQ Low Gain", { -15.0f, 15.0f }, 0.0f, "dB"));
    keep (addFloat  ("fxEqMidFreq", "EQ Mid Freq", { 100.0f, 8000.0f, 0.0f, 0.3f }, 1000.0f, "Hz"));
    keep (addFloat  ("fxEqMidGain", "EQ Mid Gain", { -15.0f, 15.0f }, 0.0f, "dB"));
    keep (addFloat  ("fxEqMidQ", "EQ Mid Q", { 0.3f, 8.0f, 0.0f, 0.4f }, 1.0f, ""));
    keep (addFloat  ("fxEqHighFreq", "EQ High Freq", { 2000.0f, 16000.0f, 0.0f, 0.3f }, 6000.0f, "Hz"));
    keep (addFloat  ("fxEqHighGain", "EQ High Gain", { -15.0f, 15.0f }, 0.0f, "dB"));
    keep (addBool   ("fxCompOn", "OTT Comp On", false));
    keep (addFloat  ("fxCompAmount", "OTT Amount", percent, 0.0f, "%"));
    keep (addFloat  ("fxCompGain", "OTT Gain", { -12.0f, 12.0f }, 0.0f, "dB"));
    keep (addBool   ("fxFreqShiftOn", "Freq Shift On", false));
    keep (addFloat  ("fxFreqShiftHz", "Freq Shift", { -500.0f, 500.0f }, 0.0f, "Hz"));
    keep (addFloat  ("fxFreqShiftMix", "Freq Shift Mix", percent, 50.0f, "%"));
    keep (addFloat  ("filter1FmAmount", "Filter 1 FM", percent, 0.0f, "%"));
    keep (addChoice ("filter1FmSource", "Filter 1 FM Source", { "Osc 1", "Osc 2", "Osc 3" }, 0));
    keep (addFloat  ("filterFeedback", "Filter Feedback", percent, 0.0f, "%"));
    keep (addFloat  ("noisePitch", "Noise Pitch", { -36.0f, 36.0f }, 0.0f, "st"));
    keep (addBool   ("noiseKeyTrack", "Noise Key Track", false));
    for (int o = 1; o <= numFirstOscillators; ++o)
        keep (addFloat ("osc" + juce::String (o) + "Warp2", "Osc " + juce::String (o) + " Formant Warp", percent, 0.0f, "%"));
    keep (addChoice ("unisonChord", "Unison Chord", { "Off", "Octave", "Fifth", "Major", "Minor", "Sus2", "Sus4", "Min7", "Maj7" }, 0));

    engine = std::make_unique<Engine> (*this);
    engine->bind();
    WaveTables::get (WaveTables::Table::analog);   // the tables, built now rather than on the audio thread
}

juce::StringArray BasicSynthProcessor::parameterGroups() const
{
    juce::StringArray groups;

    for (int o = 1; o <= WaveSynth::numOscillators; ++o)
        groups.add ("Oscillator " + juce::String (o));

    groups.addArray ({ "Sub and Noise", "Filters", "Amp and Voice", "Envelopes", "LFOs", "Modulation Slots", "Macros", "Effects", "Arpeggiator & Scenes" });
    return groups;
}

juce::String BasicSynthProcessor::parameterGroupOf (const juce::String& id) const
{
    if (const auto o = WaveSynth::oscillatorOf (id); o > 0)  return "Oscillator " + juce::String (o);
    if (id.startsWith ("sub") || id.startsWith ("noise"))    return "Sub and Noise";
    if (id.startsWith ("filter"))                            return "Filters";
    if (id.startsWith ("env"))                               return "Envelopes";
    if (id.startsWith ("lfo"))                               return "LFOs";
    if (id.startsWith ("mod"))                               return "Modulation Slots";
    if (id.startsWith ("macro"))                             return "Macros";
    if (id.startsWith ("fx"))                                return "Effects";
    if (id.startsWith ("arp") || id == "evolve" || id == "sceneCount") return "Arpeggiator & Scenes";
    return "Amp and Voice";   // the amp, the voice mode, glide and bend
}

BasicSynthProcessor::~BasicSynthProcessor()
{
    consoleForAudio.store (nullptr, std::memory_order_release);
}

juce::RangedAudioParameter* BasicSynthProcessor::parameter (const juce::String& id) const
{
    const auto found = byId.find (id);
    return found != byId.end() ? found->second : nullptr;
}

void BasicSynthProcessor::prepareToPlay (double sampleRate, int blockSize)
{
    engine->prepare (sampleRate);
    preparedRate = sampleRate;
    preparedBlock = blockSize;

    if (console != nullptr)
        console->prepare (sampleRate, blockSize);
}

SignalConsole::Console& BasicSynthProcessor::getConsole()
{
    if (console == nullptr)
    {
        console = std::make_unique<SignalConsole::Console> (*this);

        if (preparedRate > 0.0)
            console->prepare (preparedRate, preparedBlock);

        consoleForAudio.store (console.get(), std::memory_order_release);
    }

    return *console;
}

void BasicSynthProcessor::setSampledTable (int oscillator, std::shared_ptr<const WaveTables::Sampled> table)
{
    if (! juce::isPositiveAndBelow (oscillator, WaveSynth::numOscillators) || table == sampled[(size_t) oscillator])
        return;

    juce::uint32 generation;

    {
        const juce::SpinLock::ScopedLockType lock (sampledLock);
        std::swap (sampled[(size_t) oscillator], table);
        generation = sampledGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
    }

    // The one taken away lives until the voices have taken up this change or a later one.
    const auto seen = sampledSeen.load (std::memory_order_acquire);
    retired.erase (std::remove_if (retired.begin(), retired.end(), [seen] (const auto& r) { return (juce::int32) (seen - r.first) >= 0; }), retired.end());

    if (table != nullptr)
        retired.emplace_back (generation, std::move (table));
}

std::shared_ptr<const WaveTables::Sampled> BasicSynthProcessor::getSampledTable (int oscillator) const
{
    return juce::isPositiveAndBelow (oscillator, WaveSynth::numOscillators) ? sampled[(size_t) oscillator] : nullptr;
}

void BasicSynthProcessor::setNoiseSample (std::shared_ptr<const WaveSynth::NoiseSample> sample)
{
    if (sample == noiseSample)
        return;

    juce::uint32 generation;
    {
        const juce::SpinLock::ScopedLockType lock (sampledLock);
        std::swap (noiseSample, sample);
        generation = sampledGeneration.fetch_add (1, std::memory_order_acq_rel) + 1;
    }

    const auto seen = sampledSeen.load (std::memory_order_acquire);
    retiredNoise.erase (std::remove_if (retiredNoise.begin(), retiredNoise.end(), [seen] (const auto& r) { return (juce::int32) (seen - r.first) >= 0; }), retiredNoise.end());
    if (sample != nullptr)
        retiredNoise.emplace_back (generation, std::move (sample));
}

std::shared_ptr<const WaveSynth::NoiseSample> BasicSynthProcessor::getNoiseSample() const
{
    return noiseSample;
}

void BasicSynthProcessor::reset()
{
    engine->reset();
}

void BasicSynthProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    engine->process (buffer, midi);

    // A node being heard in the console, on top.
    if (auto* c = consoleForAudio.load (std::memory_order_acquire))
        c->addAudition (buffer);
}

double BasicSynthProcessor::getTailLengthSeconds() const
{
    auto tail = (double) dynamic_cast<juce::AudioParameterFloat*> (parameter ("env1Release"))->get() * 0.001 + WaveSynth::fadeSeconds;

    if (auto* on = dynamic_cast<juce::AudioParameterBool*> (parameter ("fxDelayOn")); on != nullptr && on->get())
        tail += 4.0;

    if (auto* on = dynamic_cast<juce::AudioParameterBool*> (parameter ("fxReverbOn")); on != nullptr && on->get())
        tail += dynamic_cast<juce::AudioParameterFloat*> (parameter ("fxReverbDecay"))->get() + 0.1;

    return tail;
}

int BasicSynthProcessor::getNumSounding() const
{
    return engine->sounding();
}

juce::AudioProcessorEditor* BasicSynthProcessor::createEditor()
{
    return new WaveSynthEditor (*this);
}

//==============================================================================
void BasicSynthProcessor::setAllToDefault()
{
    for (auto* p : getParameters())
        p->setValueNotifyingHost (p->getDefaultValue());

    for (auto& m : macroNames)
        m = {};

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
        setSampledTable (o, nullptr);

    setNoiseSample (nullptr);
    clearScenes();
}

void BasicSynthProcessor::captureScene (int index)
{
    if (! juce::isPositiveAndBelow (index, maxScenes))
        return;

    std::array<float, WaveSynth::numDestinations> snap {};
    const auto& ids = WaveSynth::destinationIds();
    for (int d = 0; d < WaveSynth::numDestinations; ++d)
        if (auto* p = parameter (ids[d]))
            snap[(size_t) d] = p->getValue();

    int count = 0;
    {
        const juce::SpinLock::ScopedLockType sl (sceneLock);
        sceneValues[(size_t) index] = snap;
        sceneCaptured[(size_t) index] = true;
        for (int i = 0; i < maxScenes; ++i)
            if (sceneCaptured[(size_t) i])
                count = i + 1;
    }

    if (count >= 2)
        if (auto* sc = dynamic_cast<juce::AudioParameterChoice*> (parameter ("sceneCount")))
            if (sc->getIndex() < count - 1)
                sc->setValueNotifyingHost (sc->convertTo0to1 ((float) (count - 1)));

    stateEdited();
}

void BasicSynthProcessor::recallScene (int index)
{
    if (! juce::isPositiveAndBelow (index, maxScenes))
        return;

    std::array<float, WaveSynth::numDestinations> snap {};
    {
        const juce::SpinLock::ScopedLockType sl (sceneLock);
        if (! sceneCaptured[(size_t) index])
            return;
        snap = sceneValues[(size_t) index];
    }

    const auto& ids = WaveSynth::destinationIds();
    for (int d = 0; d < WaveSynth::numDestinations; ++d)
        if (auto* p = parameter (ids[d]))
            p->setValueNotifyingHost (snap[(size_t) d]);
}

void BasicSynthProcessor::clearScenes()
{
    const juce::SpinLock::ScopedLockType sl (sceneLock);
    sceneCaptured.fill (false);
    for (auto& s : sceneValues) s.fill (0.0f);
}

bool BasicSynthProcessor::hasScene (int index) const noexcept
{
    return juce::isPositiveAndBelow (index, maxScenes) && sceneCaptured[(size_t) index];
}

int BasicSynthProcessor::getSceneCount() const noexcept
{
    int n = 0;
    for (bool b : sceneCaptured)
        if (b) ++n;
    return n;
}

void BasicSynthProcessor::loadPatch (int index)
{
    const auto& all = WaveSynth::factoryPatches();

    if (! juce::isPositiveAndBelow (index, (int) all.size()))
        return;

    const auto& patch = all[(size_t) index];
    setAllToDefault();
    BuiltInEffect::setPresetValues (patch.values);
    macroNames = patch.macroNames;
    patchName = patch.name;
}

bool BasicSynthProcessor::loadPatch (const juce::String& asSaved)
{
    const auto name = WaveSynth::patchNamedNow (asSaved);
    const auto& all = WaveSynth::factoryPatches();

    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].name.equalsIgnoreCase (name))
        {
            loadPatch ((int) i);
            return true;
        }

    for (auto& patch : WaveSynth::complexPatches())
        if (patch.name.equalsIgnoreCase (name))
        {
            setAllToDefault();
            BuiltInEffect::setPresetValues (patch.values);
            macroNames = patch.macroNames;
            patchName = patch.name;
            return true;
        }

    return false;
}

std::vector<int> BasicSynthProcessor::browseList() const
{
    if (browsingFavourites)
        if (auto favourites = WaveSynth::Favourites::shared().inTreeOrder(); ! favourites.empty())
            return favourites;

    std::vector<int> all (WaveSynth::factoryPatches().size());
    std::iota (all.begin(), all.end(), 0);
    return all;
}

int BasicSynthProcessor::stepPatch (int by)
{
    // The user's Decrypted patches, while they are browsed and there are some: no factory patch, so no index.
    if (browsingDecrypted && by != 0 && DecryptedPatches::Store::shared().step (*this, by).isNotEmpty())
        return -1;

    // The Complex patches, while they are browsed: by name, round the ends.
    if (browsingComplex && by != 0)
    {
        const auto& complex = WaveSynth::complexPatches();
        const auto count = (int) complex.size();
        auto at = -1;

        for (int i = 0; i < count; ++i)
            if (complex[(size_t) i].name == patchName)
                at = i;

        const auto next = at < 0 ? (by > 0 ? 0 : count - 1) : (((at + by) % count) + count) % count;
        loadPatch (complex[(size_t) next].name);
        return -1;
    }

    const auto list = browseList();

    if (list.empty() || by == 0)
        return -1;

    const auto& patches = WaveSynth::factoryPatches();
    const auto count = (int) list.size();
    auto at = -1;

    for (int i = 0; i < count; ++i)
        if (patches[(size_t) list[(size_t) i]].name == patchName)
            at = i;

    const auto next = at < 0 ? (by > 0 ? 0 : count - 1) : (((at + by) % count) + count) % count;
    loadPatch (list[(size_t) next]);
    return list[(size_t) next];
}

int BasicSynthProcessor::addModulation (int source, const juce::String& destinationId, float amount)
{
    using namespace WaveSynth;
    const auto destination = destinationIds().indexOf (destinationId);

    if (source <= 0 || source >= numSources || destination < 0)
        return -1;

    const auto slotParam = [this] (int s, const char* field) { return parameter ("mod" + juce::String (s + 1) + field); };
    int chosen = -1;

    for (int s = 0; s < numSlots && chosen < 0; ++s)
        if ((int) slotParam (s, "Source")->convertFrom0to1 (slotParam (s, "Source")->getValue()) == source
            && (int) slotParam (s, "Destination")->convertFrom0to1 (slotParam (s, "Destination")->getValue()) == destination + 1)
            chosen = s;

    for (int s = 0; s < numSlots && chosen < 0; ++s)
        if ((int) slotParam (s, "Source")->convertFrom0to1 (slotParam (s, "Source")->getValue()) == 0
            || (int) slotParam (s, "Destination")->convertFrom0to1 (slotParam (s, "Destination")->getValue()) == 0)
            chosen = s;

    if (chosen < 0)
        return -1;

    const auto set = [] (juce::RangedAudioParameter* p, float plainValue)
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
        p->endChangeGesture();
    };
    set (slotParam (chosen, "Source"), (float) source);
    set (slotParam (chosen, "Destination"), (float) destination + 1);
    set (slotParam (chosen, "Amount"), juce::jlimit (-1.0f, 1.0f, amount) * 100.0f);
    return chosen;
}

void BasicSynthProcessor::removeModulation (int slot)
{
    if (! juce::isPositiveAndBelow (slot, WaveSynth::numSlots))
        return;

    for (auto field : { "Source", "Destination", "Amount" })
    {
        auto* p = parameter ("mod" + juce::String (slot + 1) + field);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
}

void BasicSynthProcessor::setModulationAmount (int slot, float amount)
{
    if (! juce::isPositiveAndBelow (slot, WaveSynth::numSlots))
        return;

    auto* p = parameter ("mod" + juce::String (slot + 1) + "Amount");
    p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (-1.0f, 1.0f, amount) * 100.0f));
}

std::vector<std::tuple<int, int, float>> BasicSynthProcessor::modulationOf (const juce::String& id) const
{
    std::vector<std::tuple<int, int, float>> found;
    const auto destination = WaveSynth::destinationIds().indexOf (id);

    if (destination < 0)
        return found;

    for (int s = 0; s < WaveSynth::numSlots; ++s)
    {
        auto* source = dynamic_cast<juce::AudioParameterChoice*> (parameter ("mod" + juce::String (s + 1) + "Source"));
        auto* dest = dynamic_cast<juce::AudioParameterChoice*> (parameter ("mod" + juce::String (s + 1) + "Destination"));
        auto* amount = dynamic_cast<juce::AudioParameterFloat*> (parameter ("mod" + juce::String (s + 1) + "Amount"));

        if (source->getIndex() != 0 && dest->getIndex() == destination + 1)
            found.emplace_back (s, source->getIndex(), amount->get() * 0.01f);
    }

    return found;
}

//==============================================================================
EffectPresets::Values BasicSynthProcessor::translateOldSettings (const EffectPresets::Values& old)
{
    // The old defaults, for what an old state left out.
    const auto get = [&old] (const char* id, double fallback) { const auto f = old.find (id); return f != old.end() && std::isfinite (f->second) ? f->second : fallback; };
    const auto wavePosition = [] (double wave) { return juce::jlimit (0.0, 3.0, std::round (wave)) / 3.0 * 100.0; };   // sine, triangle, saw, square along Analog

    EffectPresets::Values v;
    // Oscillator 1 was always on at full level; 2 and 3 at their levels.
    v["osc1On"] = 1.0;
    v["osc1Table"] = 0.0;
    v["osc1Position"] = wavePosition (get ("wave", 2.0));
    v["osc1Volume"] = 100.0;
    v["osc1RandomPhase"] = 0.0;
    v["osc1Unison"] = 1.0;

    for (int o = 2; o <= 3; ++o)
    {
        const auto n = juce::String (o);
        const auto level = get (("osc" + n + "Level").toRawUTF8(), 0.0);
        v["osc" + n + "On"] = level > 0.0 ? 1.0 : 0.0;
        v["osc" + n + "Table"] = 0.0;
        v["osc" + n + "Position"] = wavePosition (get (("osc" + n + "Wave").toRawUTF8(), 2.0));
        v["osc" + n + "Pitch"] = 12.0 * get (("osc" + n + "Octave").toRawUTF8(), 0.0);
        v["osc" + n + "Fine"] = get (("osc" + n + "Detune").toRawUTF8(), 0.0);
        // Its level was a share of oscillator 1's; the new level is squared, so its root.
        v["osc" + n + "Volume"] = std::sqrt (juce::jlimit (0.0, 100.0, level) / 100.0) * 100.0;
        v["osc" + n + "RandomPhase"] = 0.0;
        v["osc" + n + "Unison"] = 1.0;
    }

    v["ampLevel"] = get ("level", -12.0);
    v["ampVelocity"] = 100.0;
    v["env1Attack"] = get ("attack", 5.0);
    v["env1Decay"] = get ("decay", 100.0);
    v["env1Sustain"] = get ("sustain", 70.0);
    v["env1Release"] = get ("release", 200.0);
    v["env1Curve"] = 0.0;

    // The old filter was a 12 dB state-variable low-pass (out of the way when wide open).
    const auto cutoff = get ("cutoff", 20000.0), resonance = get ("resonance", 0.0);
    const auto open = cutoff >= 19999.0 && resonance <= 0.0 && get ("filterEnv", 0.0) <= 0.0 && get ("velocityToFilter", 0.0) <= 0.0;
    v["filter1Type"] = open ? (double) WaveSynth::FilterType::off : (double) WaveSynth::FilterType::svfLow;
    v["filter2Type"] = (double) WaveSynth::FilterType::off;
    v["filter1Resonance"] = resonance;
    v["filter1Drive"] = 0.0;
    v["filter1KeyTrack"] = 0.0;

    // Velocity to filter: a soft note was up to four octaves darker. The cutoff goes down by that
    // much and velocity brings it back (the cutoff's range is about ten octaves).
    const auto velocityOctaves = get ("velocityToFilter", 0.0) * 0.04;
    const auto cutoffOctaves = std::log2 (1000.0);
    v["filter1Cutoff"] = juce::jlimit (20.0, 20000.0, cutoff * std::exp2 (-velocityOctaves));
    int slot = 1;
    const auto addSlot = [&v, &slot] (int source, const char* destination, double amount)
    {
        const auto n = juce::String (slot++);
        v["mod" + n + "Source"] = source;
        v["mod" + n + "Destination"] = WaveSynth::destinationIds().indexOf (destination) + 1;
        v["mod" + n + "Amount"] = juce::jlimit (-100.0, 100.0, amount);
    };

    // The filter envelope opened it up to six octaves at a note's start, then fell over its decay.
    if (const auto amount = get ("filterEnv", 0.0); amount > 0.0)
    {
        const auto decay = get ("filterDecay", 300.0);
        v["env2Attack"] = 0.0;
        // The old one fell by e every `decay`; this one, at its steepest curve, falls by e every sixth of its time.
        v["env2Decay"] = juce::jmin (10000.0, decay * 6.0);
        v["env2Sustain"] = 0.0;
        v["env2Release"] = juce::jmin (10000.0, decay * 6.0);
        v["env2Curve"] = 100.0;
        addSlot (WaveSynth::env2, "filter1Cutoff", amount * 0.06 / cutoffOctaves * 100.0);
    }

    if (velocityOctaves > 0.0)
        addSlot (WaveSynth::velocity, "filter1Cutoff", velocityOctaves / cutoffOctaves * 100.0);

    for (int s = slot; s <= WaveSynth::numSlots; ++s)
    {
        v["mod" + juce::String (s) + "Source"] = 0.0;
        v["mod" + juce::String (s) + "Destination"] = 0.0;
        v["mod" + juce::String (s) + "Amount"] = 0.0;
    }

    // Glide slid a note played over a held one: legato now.
    const auto glide = get ("glide", 0.0);
    v["voiceMode"] = glide > 0.0 ? 2.0 : 0.0;
    v["glideTime"] = glide;
    v["glideMode"] = 0.0;
    return v;
}

void BasicSynthProcessor::setPresetValues (const EffectPresets::Values& values)
{
    // A preset saved before 0.20.0 names the old settings and none of the new.
    const auto old = std::any_of (oldIds.begin(), oldIds.end(), [&values] (const juce::String& id) { return values.count (id) > 0; })
                     && values.count ("osc1Table") == 0;

    if (old)
    {
        setAllToDefault();
        BuiltInEffect::setPresetValues (translateOldSettings (values));
        patchName = "Old Basic Synth";
        return;
    }

    // A whole patch saved before there were nine (a user preset, a patch from Decrypt) names none of oscillators 4
    // to 9 or FM From: they go to their defaults (off, Before), so it sounds as it did.
    if (values.count ("osc1Table") > 0 && values.count ("fxReverbMix") > 0 && values.count ("mod8Amount") > 0 && values.count ("osc4On") == 0)
        resetAddedWithNine();

    BuiltInEffect::setPresetValues (values);
}

void BasicSynthProcessor::resetAddedWithNine()
{
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && WaveSynth::isAddedWithNine (r->paramID))
            r->setValueNotifyingHost (r->getDefaultValue());

    for (int o = WaveSynth::numFirstOscillators; o < WaveSynth::numOscillators; ++o)
        setSampledTable (o, nullptr);
}

void BasicSynthProcessor::addToState (juce::XmlElement& xml) const
{
    xml.setAttribute ("engine", 2);
    xml.setAttribute ("patch", patchName);

    for (int m = 0; m < WaveSynth::numMacros; ++m)
        if (macroNames[(size_t) m].isNotEmpty())
            xml.setAttribute ("macro" + juce::String (m + 1) + "Name", macroNames[(size_t) m]);

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
        if (sampled[(size_t) o] != nullptr)
            xml.addChildElement (sampledElement (o).release());

    for (int sc = 0; sc < maxScenes; ++sc)
    {
        if (! sceneCaptured[(size_t) sc])
            continue;
        auto* el = xml.createNewChildElement ("Scene");
        el->setAttribute ("index", sc);
        juce::StringArray vals;
        for (int d = 0; d < WaveSynth::numDestinations; ++d)
            vals.add (juce::String (sceneValues[(size_t) sc][(size_t) d], 6));
        el->setAttribute ("values", vals.joinIntoString (","));
    }
}

std::unique_ptr<juce::XmlElement> BasicSynthProcessor::sampledElement (int o) const
{
    const auto table = sampled[(size_t) o];
    auto t = std::make_unique<juce::XmlElement> ("SampledTable");
    t->setAttribute ("oscillator", o + 1);
    t->setAttribute ("frames", table->frames);
    char root[32];
    std::snprintf (root, sizeof (root), "%.17g", table->rootHz);   // exactly: a double attribute keeps fewer digits
    t->setAttribute ("root", juce::String (root));
    t->setAttribute ("name", table->name);
    t->setAttribute ("strengths", table->toText());
    return t;
}

namespace
{
    std::shared_ptr<const WaveTables::Sampled> sampledFrom (const juce::XmlElement& t)
    {
        return WaveTables::Sampled::fromText (t.getStringAttribute ("strengths"), t.getIntAttribute ("frames"),
                                              std::strtod (t.getStringAttribute ("root").toRawUTF8(), nullptr), t.getStringAttribute ("name"));
    }
}

EffectPresets::Texts BasicSynthProcessor::getPresetTexts() const
{
    EffectPresets::Texts texts;
    texts["patch"] = patchName;

    for (int m = 0; m < WaveSynth::numMacros; ++m)
        if (macroNames[(size_t) m].isNotEmpty())
            texts["macro" + juce::String (m + 1) + "Name"] = macroNames[(size_t) m];

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
        if (sampled[(size_t) o] != nullptr)
            texts["osc" + juce::String (o + 1) + "Sampled"] = sampledElement (o)->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());

    return texts;
}

void BasicSynthProcessor::setPresetTexts (const EffectPresets::Texts& texts)
{
    if (texts.empty())
        return;

    const auto text = [&texts] (const juce::String& id) { const auto t = texts.find (id); return t != texts.end() ? t->second : juce::String(); };
    patchName = WaveSynth::patchNamedNow (text ("patch"));

    for (int m = 0; m < WaveSynth::numMacros; ++m)
        macroNames[(size_t) m] = text ("macro" + juce::String (m + 1) + "Name");

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
    {
        std::shared_ptr<const WaveTables::Sampled> table;

        if (const auto xml = juce::parseXML (text ("osc" + juce::String (o + 1) + "Sampled")); xml != nullptr && xml->hasTagName ("SampledTable"))
            table = sampledFrom (*xml);

        setSampledTable (o, table);
    }
}

void BasicSynthProcessor::readFromState (const juce::XmlElement& xml)
{
    // A state that only names a factory patch (the factory sequence presets' voices): the patch as it is now.
    if (xml.hasAttribute ("factoryPatch"))
    {
        if (! loadPatch (xml.getStringAttribute ("factoryPatch")))
            loadPatch (0);

        return;
    }

    if (xml.getIntAttribute ("engine", 1) < 2)
    {
        // Saved before 0.20.0: none of the new IDs were set from it. Its settings, translated.
        EffectPresets::Values old;

        for (auto& id : oldIds)
            if (xml.hasAttribute (id))
                old[id] = xml.getDoubleAttribute (id);

        setAllToDefault();
        BuiltInEffect::setPresetValues (translateOldSettings (old));
        patchName = "Old Basic Synth";
        return;
    }

    // Saved before there were nine: oscillators 4 to 9 and FM From weren't in it, so they go to their defaults.
    if (! xml.hasAttribute ("osc4On"))
        resetAddedWithNine();

    patchName = WaveSynth::patchNamedNow (xml.getStringAttribute ("patch", "Init"));

    for (int m = 0; m < WaveSynth::numMacros; ++m)
        macroNames[(size_t) m] = xml.getStringAttribute ("macro" + juce::String (m + 1) + "Name");

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
    {
        std::shared_ptr<const WaveTables::Sampled> table;

        for (auto* t : xml.getChildWithTagNameIterator ("SampledTable"))
            if (t->getIntAttribute ("oscillator") == o + 1)
                table = sampledFrom (*t);

        setSampledTable (o, table);
    }

    clearScenes();
    for (auto* sc : xml.getChildWithTagNameIterator ("Scene"))
    {
        const auto idx = sc->getIntAttribute ("index", -1);
        if (! juce::isPositiveAndBelow (idx, maxScenes))
            continue;
        const auto tokens = juce::StringArray::fromTokens (sc->getStringAttribute ("values"), ",", {});
        const juce::SpinLock::ScopedLockType sl (sceneLock);
        for (int d = 0; d < juce::jmin (WaveSynth::numDestinations, tokens.size()); ++d)
            sceneValues[(size_t) idx][(size_t) d] = juce::jlimit (0.0f, 1.0f, tokens[d].getFloatValue());
        sceneCaptured[(size_t) idx] = true;
    }
}
}
