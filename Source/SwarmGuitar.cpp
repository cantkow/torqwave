#include "SwarmGuitar.h"
#include "SwarmGuitarEditor.h"

namespace BuiltInEffects
{
namespace
{
    constexpr double lowestHz = 20.0;
    constexpr double fadeSeconds = 0.020;      // a stolen or cut note's fade, 120 dB down over it
    constexpr float silent = 1.0e-6f;

    torq::uint32 hash (torq::uint32 x) noexcept
    {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    }

    /** -1 to 1, the same for the same number. */
    float scatter (torq::uint32 x) noexcept
    {
        return (float) (hash (x) >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }

    double logCosh (double x) noexcept
    {
        x = std::abs (x);
        return x + std::log1p (std::exp (-2.0 * x)) - 0.6931471805599453;
    }

    struct Coefficients { float b0, b1, b2, a1, a2; };

    Coefficients lowPass (double hz, double q, double rate)
    {
        const auto w = torq::MathConstants<double>::twoPi * torq::jmin (hz, rate * 0.45) / rate, alpha = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1.0 + alpha;
        return { (float) ((1.0 - c) * 0.5 / a0), (float) ((1.0 - c) / a0), (float) ((1.0 - c) * 0.5 / a0), (float) (-2.0 * c / a0), (float) ((1.0 - alpha) / a0) };
    }

    Coefficients highPass (double hz, double q, double rate)
    {
        const auto w = torq::MathConstants<double>::twoPi * hz / rate, alpha = std::sin (w) / (2.0 * q), c = std::cos (w), a0 = 1.0 + alpha;
        return { (float) ((1.0 + c) * 0.5 / a0), (float) (-(1.0 + c) / a0), (float) ((1.0 + c) * 0.5 / a0), (float) (-2.0 * c / a0), (float) ((1.0 - alpha) / a0) };
    }

    Coefficients peak (double hz, double q, double dB, double rate)
    {
        const auto w = torq::MathConstants<double>::twoPi * torq::jmin (hz, rate * 0.45) / rate, a = std::pow (10.0, dB / 40.0), alpha = std::sin (w) / (2.0 * q),
                   c = std::cos (w), a0 = 1.0 + alpha / a;
        return { (float) ((1.0 + alpha * a) / a0), (float) (-2.0 * c / a0), (float) ((1.0 - alpha * a) / a0), (float) (-2.0 * c / a0), (float) ((1.0 - alpha / a) / a0) };
    }

    template <typename Filter>
    void set (Filter& f, Coefficients k)
    {
        f.b0 = k.b0; f.b1 = k.b1; f.b2 = k.b2; f.a1 = k.a1; f.a2 = k.a2;
    }
}

//==============================================================================
SwarmGuitarProcessor::SwarmGuitarProcessor()
    : BuiltInEffect (swarmGuitarDescription(), "TORQWAVE_SWARM_GUITAR", false, true)
{
    strings = addFloat ("strings", "Strings", { 1.0f, (float) maxStrings, 1.0f }, 6.0f);
    tuning = addChoice ("tuning", "Tuning", { "Unison", "Low Octave", "Three Octaves", "Fifths" }, 2);
    detune = addFloat ("detune", "Detune", { 0.0f, 50.0f }, 7.0f, "ct");
    strumTime = addFloat ("strum", "Strum", { 0.0f, 80.0f }, 9.0f, "ms");
    strumRate = addFloat ("strumRate", "Strum Rate", { 0.0f, 24.0f }, 0.0f, "Hz");
    layers = addFloat ("layers", "Layers", { 1.0f, (float) maxLayers, 1.0f }, 2.0f);
    width = addFloat ("width", "Width", { 0.0f, 100.0f }, 100.0f, "%");
    pick = addFloat ("pick", "Pick Position", { 5.0f, 50.0f }, 18.0f, "%");
    brightness = addFloat ("brightness", "Brightness", { 0.0f, 100.0f }, 60.0f, "%");
    sustain = addFloat ("sustain", "Sustain", { 0.3f, 20.0f, 0.0f, 0.5f }, 6.0f, "s");
    release = addFloat ("release", "Release", { 20.0f, 3000.0f, 0.0f, 0.4f }, 180.0f, "ms");
    amp = addChoice ("amp", "Amp", { "Fuzz", "Crunch", "None" }, 0);
    drive = addFloat ("drive", "Drive", { 0.0f, 100.0f }, 70.0f, "%");
    tone = addFloat ("tone", "Tone", { 800.0f, 12000.0f, 0.0f, 0.4f }, 4500.0f, "Hz");
    level = addFloat ("level", "Level", { -40.0f, 0.0f }, -12.0f, "dB");

    // The swarm, added after the strings' parameters so their order (and older sessions) stay as they were.
    source = addChoice ("source", "Source", { "Strings", "Swarm" }, 0);
    spread = addFloat ("spread", "Spread", { 0.0f, 1200.0f, 0.0f, 0.4f }, 30.0f, "ct");
    converge = addFloat ("converge", "Converge", { -5000.0f, 5000.0f, 0.0f, 0.4f, true }, 0.0f, "ms");
    glideTime = addFloat ("glide", "Glide", { 0.0f, 3000.0f, 0.0f, 0.4f }, 0.0f, "ms");
    drift = addFloat ("drift", "Drift", { 0.0f, 100.0f }, 25.0f, "%");
    attack = addFloat ("attack", "Attack", { 0.0f, 5000.0f, 0.0f, 0.3f }, 5.0f, "ms");
    decay = addFloat ("decay", "Decay", { 10.0f, 8000.0f, 0.0f, 0.3f }, 600.0f, "ms");
    sustainLevel = addFloat ("sustainLevel", "Sustain Level", { 0.0f, 100.0f }, 80.0f, "%");
    cutoff = addFloat ("cutoff", "Cutoff", { 40.0f, 18000.0f, 0.0f, 0.25f }, 5000.0f, "Hz");
    resonance = addFloat ("resonance", "Resonance", { 0.0f, 100.0f }, 15.0f, "%");
    filterEnvelope = addFloat ("filterEnv", "Filter Envelope", { 0.0f, 100.0f }, 30.0f, "%");
    strumSync = addChoice ("strumSync", "Strum Sync", { "Off", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 0);

    // How far a note's velocity sets its loudness after the amp (added last, so the order stays as it was).
    velocitySense = addFloat ("velocity", "Velocity", { 0.0f, 100.0f }, 70.0f, "%");

    // Portamento mode for both Strings and Swarm (added last, so existing parameter order stays intact).
    portamentoMode = addChoice ("portamentoMode", "Portamento", { "Poly", "Legato", "Mono" }, 0);
}

float SwarmGuitarProcessor::effectiveGlideMs() const noexcept
{
    if (! ccPortamentoOn)
        return 0.0f;

    if (ccPortamentoTime >= 0.0f)
        return glideTime->convertFrom0to1 (ccPortamentoTime);

    return glideTime->get();
}

float SwarmGuitarProcessor::stringGlideCoeff (float ms) const noexcept
{
    const auto seconds = (double) ms * 0.001 / 3.0;
    return seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-32.0 / (seconds * rate)));
}

void SwarmGuitarProcessor::pushHeldNote (int note) noexcept
{
    removeHeldNote (note);

    if (numHeldNotes >= (int) heldNotes.size())
    {
        for (int i = 1; i < numHeldNotes; ++i)
            heldNotes[(size_t) (i - 1)] = heldNotes[(size_t) i];

        --numHeldNotes;
    }

    heldNotes[(size_t) numHeldNotes++] = note;
}

void SwarmGuitarProcessor::removeHeldNote (int note) noexcept
{
    int out = 0;

    for (int i = 0; i < numHeldNotes; ++i)
        if (heldNotes[(size_t) i] != note)
            heldNotes[(size_t) out++] = heldNotes[(size_t) i];

    numHeldNotes = out;
}

void SwarmGuitarProcessor::clearHeldNotes() noexcept
{
    numHeldNotes = 0;
}

double SwarmGuitarProcessor::repeatEvery() const
{
    // Off: Strum Rate's times a second (0, once). Otherwise a note value at the session's tempo.
    static constexpr double beats[] = { 0.0, 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
    const auto sync = torq::jlimit (0, 6, strumSync->getIndex());

    if (sync == 0)
        return strumRate->get() > 0.0f ? rate / strumRate->get() : 0.0;

    return beats[sync] * 60.0 / tempo * rate;
}

bool SwarmGuitarProcessor::isSwarm() const       { return source->getIndex() == 1; }

float SwarmGuitarProcessor::fanOf (int oscillator, int count, float amount)
{
    return count < 2 ? 0.0f : amount * ((float) oscillator / (float) (count - 1) - 0.5f);
}

int SwarmGuitarProcessor::stringCount() const    { return torq::jlimit (1, maxStrings, torq::roundToInt (strings->get())); }
int SwarmGuitarProcessor::layerCount() const     { return torq::jlimit (1, maxLayers, torq::roundToInt (layers->get())); }

int SwarmGuitarProcessor::octaveOf (int tuningIndex, int string, int count)
{
    const auto third = torq::jmax (1, count / 3);

    switch (tuningIndex)
    {
        case 1:     return count > 1 && string < third ? -12 : 0;
        case 2:     return count < 3 ? (string == 0 && count == 2 ? -12 : 0)
                                     : string < third ? -12 : string == count - 1 ? 12 : 0;
        case 3:     { static constexpr int steps[] = { 0, 7, 12 }; return steps[string % 3] + (string >= 3 && string % 3 == 0 ? 12 : 0) - (count > 3 ? 12 : 0); }
        default:    return 0;
    }
}

float SwarmGuitarProcessor::centsOf (int layer, int string, float amount)
{
    return amount * (scatter ((torq::uint32) (layer * 31 + string + 1)) + 0.6f * scatter ((torq::uint32) (1000 + layer)));
}

torq::AudioProcessorEditor* SwarmGuitarProcessor::createEditor()
{
    return new SwarmGuitarEditor (*this);
}

torq::RangedAudioParameter* SwarmGuitarProcessor::parameterFor (const torq::String& id) const
{
    for (auto* p : getParameters())
        if (auto* ranged = dynamic_cast<torq::RangedAudioParameter*> (p); ranged != nullptr && ranged->paramID == id)
            return ranged;

    return nullptr;
}

void SwarmGuitarProcessor::prepareToPlay (double sampleRate, int maximumBlockSize)
{
    rate = sampleRate;
    const auto size = torq::nextPowerOfTwo ((int) (rate / lowestHz) + 8);
    mask = size - 1;

    for (auto& v : voices)
        for (auto& layer : v.strings)
            for (auto& s : layer)
                s.line.assign ((size_t) size, 0.0f);

    for (auto* all : { &buses, &heard, &heardByVelocity })
        for (auto& b : *all)
            b.assign ((size_t) torq::jmax (1, maximumBlockSize), 0.0f);

    reset();
}

void SwarmGuitarProcessor::reset()
{
    for (auto& v : voices)
    {
        free (v);

        // From the start again, so a part renders the same twice.
        for (auto& layer : v.strings)
            for (auto& s : layer)
            {
                s.write = 0;
                s.seed = s.plucks = 0;
            }
    }

    counter = 0;
    glideFrom = -1.0f;
    clearHeldNotes();
    ccPortamentoOn = true;
    ccPortamentoTime = -1.0f;
    lastGlideParam = -1.0f;
    lastSource = -1;
    amps = {};
    bend = 0.0f;
    volume = expression = 1.0f;
    pedal = false;
    lastGain = -1.0f;
    velocityFollow = {};
}

double SwarmGuitarProcessor::getTailLengthSeconds() const
{
    return isSwarm() ? 2.0 * release->get() * 0.001 + 0.05 : (double) sustain->get();
}

int SwarmGuitarProcessor::getNumSounding() const
{
    return (int) std::count_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.note >= 0; });
}

void SwarmGuitarProcessor::free (Voice& v)
{
    v.note = -1;
    v.down = v.held = v.dying = false;
    v.gain = 1.0f;
    v.pitch = 60.0f;
    v.glideCoeff = 1.0f;
    v.gliding = false;
    v.glideTick = 0;
    v.velocity = v.targetVelocity = 0.0f;

    for (auto& layer : v.strings)
        for (auto& s : layer)
        {
            s.pluckIn = s.excite = -1;
            s.delayStep = 0.0;
            s.lowpass = s.exciteLowpass = 0.0f;
            std::fill (s.line.begin(), s.line.end(), 0.0f);
        }

    v.swarm = {};
}

void SwarmGuitarProcessor::tune (Voice& v, bool snapDelay)
{
    const auto count = stringCount();
    const auto sounding = v.down || v.held;
    const auto seconds = sounding ? (double) sustain->get() : release->get() * 0.001;
    const auto c = 0.3 + 0.0068 * brightness->get();

    for (int l = 0; l < maxLayers; ++l)
        for (int n = 0; n < maxStrings; ++n)
        {
            auto& s = v.strings[(size_t) l][(size_t) n];

            // Each string a little off, each guitar a little off the others, the same every time.
            const auto cents = centsOf (l, n, detune->get());
            auto hz = 440.0 * std::pow (2.0, ((double) v.pitch + bend + (double) octaveOf (tuning->getIndex(), torq::jmin (n, count - 1), count) + cents * 0.01 - 69.0) / 12.0);

            while (hz < lowestHz)
                hz *= 2.0;

            while (hz > rate / 6.0)
                hz *= 0.5;

            if (snapDelay)
            {
                // The loop is the delay line and its low-pass, whose delay at the string's pitch comes off the line's.
                const auto w = torq::MathConstants<double>::twoPi * hz / rate;
                const auto filterDelay = std::atan2 ((1.0 - c) * std::sin (w), 1.0 - (1.0 - c) * std::cos (w)) / w;

                s.hz = hz;
                s.delay = torq::jmax (1.0, rate / hz - filterDelay);
                s.delayStep = 0.0;
            }

            s.coefficient = (float) c;
            s.loss = (float) std::pow (10.0, -3.0 / (s.hz * seconds * torq::jmin (1.0, std::sqrt (220.0 / s.hz))));
        }
}

void SwarmGuitarProcessor::steerStrings (Voice& v)
{
    const auto target = (float) v.note;
    v.pitch += (target - v.pitch) * v.glideCoeff;
    const auto pitchReached = std::abs (target - v.pitch) < 1.0e-4f;

    if (pitchReached)
        v.pitch = target;

    const auto count = stringCount();
    const auto sounding = v.down || v.held;
    const auto seconds = sounding ? (double) sustain->get() : release->get() * 0.001;
    const auto c = 0.3 + 0.0068 * brightness->get();
    double maxDelayDiff = 0.0;

    for (int l = 0; l < maxLayers; ++l)
        for (int n = 0; n < maxStrings; ++n)
        {
            auto& s = v.strings[(size_t) l][(size_t) n];
            const auto cents = centsOf (l, n, detune->get());
            auto hz = 440.0 * std::pow (2.0, ((double) v.pitch + bend + (double) octaveOf (tuning->getIndex(), torq::jmin (n, count - 1), count) + cents * 0.01 - 69.0) / 12.0);

            while (hz < lowestHz)
                hz *= 2.0;

            while (hz > rate / 6.0)
                hz *= 0.5;

            const auto w = torq::MathConstants<double>::twoPi * hz / rate;
            const auto filterDelay = std::atan2 ((1.0 - c) * std::sin (w), 1.0 - (1.0 - c) * std::cos (w)) / w;
            const auto targetDelay = torq::jmax (1.0, rate / hz - filterDelay);

            s.hz = hz;
            s.coefficient = (float) c;
            s.loss = (float) std::pow (10.0, -3.0 / (hz * seconds * torq::jmin (1.0, std::sqrt (220.0 / hz))));

            const auto diff = targetDelay - s.delay;
            maxDelayDiff = torq::jmax (maxDelayDiff, std::abs (diff));
            s.delayStep = diff / 32.0;
        }

    if (pitchReached && maxDelayDiff < 1.0e-5)
    {
        for (auto& layer : v.strings)
            for (auto& s : layer)
            {
                s.delay += s.delayStep * 32.0;
                s.delayStep = 0.0;
            }

        v.gliding = false;
    }
}

void SwarmGuitarProcessor::strum (Voice& v, int startingIn, bool repeated)
{
    const auto count = stringCount();
    auto apart = strumTime->get() * 0.001 * rate;

    if (repeated && repeatEvery() > 0.0)
        apart = torq::jmin (apart, 0.5 * repeatEvery() / count);

    for (int l = 0; l < maxLayers; ++l)
    {
        // Each guitar after the first comes in up to 7 ms late, differently each strum.
        const auto late = l == 0 ? 0.0 : (0.5 + 0.5 * scatter (v.age * 977u + (torq::uint32) l * 131u + v.strings[(size_t) l][0].plucks)) * 0.007 * rate;

        for (int n = 0; n < count; ++n)
        {
            auto& s = v.strings[(size_t) l][(size_t) n];
            const auto order = v.upstroke ? count - 1 - n : n;
            const auto key = v.age * 7919u + (torq::uint32) (l * 64 + n) * 104729u + s.plucks * 31u;

            s.pluckIn = startingIn + torq::jmax (0, torq::roundToInt (late + apart * (order + 0.15 * scatter (key))));
            s.pluckLevel = v.velocity * (0.85f + 0.15f * scatter (key + 1));
        }
    }

    v.upstroke = ! v.upstroke;
    v.sinceTouch = -startingIn;
}

SwarmGuitarProcessor::Voice* SwarmGuitarProcessor::allocateVoice()
{
    // The oldest note gives way, fading, when six are sounding.
    Voice* oldest = nullptr;
    int live = 0;

    for (auto& v : voices)
        if (v.note >= 0 && ! v.dying)
        {
            ++live;

            if (oldest == nullptr || v.age < oldest->age)
                oldest = &v;
        }

    if (live >= maxNotes && oldest != nullptr)
    {
        oldest->dying = true;

        for (auto& layer : oldest->strings)
            for (auto& s : layer)
                s.pluckIn = -1;
    }

    Voice* use = nullptr;

    for (auto& v : voices)
        if (v.note < 0)
        {
            use = &v;
            break;
        }

    if (use == nullptr)
    {
        // Every spare is still fading: the one furthest gone is taken.
        for (auto& v : voices)
            if (v.dying && (use == nullptr || v.gain < use->gain))
                use = &v;

        if (use == nullptr)
            return nullptr;

        free (*use);
    }

    return use;
}

SwarmGuitarProcessor::Voice* SwarmGuitarProcessor::findNewestLiveVoice (bool fadeExtras)
{
    Voice* newest = nullptr;

    for (auto& v : voices)
        if (v.note >= 0 && ! v.dying)
            if (newest == nullptr || v.age > newest->age)
                newest = &v;

    if (fadeExtras)
        for (auto& v : voices)
            if (v.note >= 0 && ! v.dying && &v != newest)
            {
                v.dying = true;

                for (auto& layer : v.strings)
                    for (auto& s : layer)
                        s.pluckIn = -1;
            }

    return newest;
}

void SwarmGuitarProcessor::noteOn (int note, float velocity)
{
    const auto mode = portamentoMode->getIndex();   // 0 Poly, 1 Legato, 2 Mono
    const auto glideMs = effectiveGlideMs();
    const auto wasHeld = numHeldNotes > 0;
    pushHeldNote (note);

    const auto startStrings = [&] (Voice& v, bool allowGlide)
    {
        v.pitch = allowGlide && glideMs > 0.0f && glideFrom >= 0.0f ? glideFrom : (float) v.note;
        v.glideCoeff = stringGlideCoeff (glideMs);
        v.gliding = allowGlide && v.glideCoeff < 1.0f && std::abs ((float) v.note - v.pitch) > 1.0e-4f;
        v.glideTick = 0;
        glideFrom = (float) v.note;
        tune (v, true);
        strum (v, 0, false);
    };

    if (mode != 0)
    {
        auto* active = findNewestLiveVoice (true);

        // Legato overlap: slide the ringing voice without re-plucking or re-triggering the envelope.
        if (mode == 1 && wasHeld && active != nullptr)
        {
            active->note = note;
            active->down = true;
            active->held = false;
            active->age = ++counter;
            active->targetVelocity = velocity;
            glideFrom = (float) note;

            if (isSwarm())
            {
                glideSwarm (*active, false);
            }
            else
            {
                active->velocity = velocity;
                active->glideCoeff = stringGlideCoeff (glideMs);
                active->glideTick = 0;
                active->gliding = std::abs ((float) active->note - active->pitch) > 1.0e-4f;
                active->sinceTouch = 0;

                if (! active->gliding)
                    tune (*active, true);
            }

            return;
        }

        // Mono with an active voice: reuse it to slide smoothly while re-triggering the attack.
        if (mode == 2 && active != nullptr)
        {
            const auto sameNote = active->note == note;

            if (isSwarm())
            {
                active->note = note;
                active->velocity = active->targetVelocity = velocity;
                active->down = true;
                active->held = false;
                active->age = ++counter;
                active->upstroke = false;
                active->played = 0;
                active->strumAt = repeatEvery();
                glideFrom = (float) note;
                glideSwarm (*active, true);
                return;
            }

            if (glideMs > 0.0f || sameNote)
            {
                active->note = note;
                active->velocity = active->targetVelocity = velocity;
                active->down = true;
                active->held = false;
                active->age = ++counter;
                active->upstroke = false;
                active->played = 0;
                active->strumAt = repeatEvery();
                active->glideCoeff = stringGlideCoeff (glideMs);
                active->glideTick = 0;
                active->gliding = glideMs > 0.0f && std::abs ((float) active->note - active->pitch) > 1.0e-4f;
                glideFrom = (float) note;

                if (! active->gliding)
                    tune (*active, true);

                strum (*active, 0, false);
                return;
            }
        }

        // Detached Legato (or Mono with 0 ms Strings jump): reuse same pitch if steady, otherwise fade old tail and start fresh.
        if (active != nullptr)
        {
            if (active->note == note && ! active->gliding)
            {
                active->velocity = active->targetVelocity = velocity;
                active->down = true;
                active->held = false;
                active->age = ++counter;
                active->upstroke = false;
                active->played = 0;
                active->strumAt = repeatEvery();

                if (isSwarm())
                    startSwarm (*active, false, mode == 2);
                else
                    startStrings (*active, mode == 2);

                return;
            }

            active->dying = true;

            for (auto& layer : active->strings)
                for (auto& s : layer)
                    s.pluckIn = -1;
        }

        auto* use = allocateVoice();

        if (use == nullptr)
            return;

        auto& v = *use;
        v.note = note;
        v.velocity = v.targetVelocity = velocity;
        v.down = true;
        v.held = v.dying = false;
        v.gain = 1.0f;
        v.age = ++counter;
        v.upstroke = false;
        v.played = 0;
        v.strumAt = repeatEvery();

        if (isSwarm())
            startSwarm (v, true, mode == 2);
        else
            startStrings (v, mode == 2);

        return;
    }

    // Poly mode: the same note again strums the guitar that is ringing.
    for (auto& v : voices)
        if (v.note == note && ! v.dying)
        {
            v.velocity = v.targetVelocity = velocity;
            v.down = true;
            v.held = false;
            v.age = ++counter;
            v.upstroke = false;
            v.played = 0;
            v.strumAt = repeatEvery();

            if (isSwarm())
                startSwarm (v, false, true);
            else
                startStrings (v, true);

            return;
        }

    auto* use = allocateVoice();

    if (use == nullptr)
        return;

    auto& v = *use;
    v.note = note;
    v.velocity = v.targetVelocity = velocity;
    v.down = true;
    v.held = v.dying = false;
    v.gain = 1.0f;
    v.age = ++counter;
    v.upstroke = false;
    v.played = 0;
    v.strumAt = repeatEvery();

    if (isSwarm())
        startSwarm (v, true, true);
    else
        startStrings (v, true);
}

void SwarmGuitarProcessor::noteOff (int note)
{
    removeHeldNote (note);
    const auto mode = portamentoMode->getIndex();

    if (mode != 0)
    {
        for (auto& v : voices)
            if (v.note == note && v.down && ! v.dying)
            {
                if (numHeldNotes > 0)
                {
                    const auto backTo = heldNotes[(size_t) (numHeldNotes - 1)];
                    const auto glideMs = effectiveGlideMs();
                    v.note = backTo;
                    v.down = true;
                    v.held = false;
                    v.age = ++counter;
                    glideFrom = (float) backTo;
                    lastNote.store (backTo, std::memory_order_relaxed);

                    if (isSwarm())
                    {
                        glideSwarm (v, mode == 2);
                    }
                    else
                    {
                        v.glideCoeff = stringGlideCoeff (glideMs);
                        v.glideTick = 0;
                        v.gliding = std::abs ((float) v.note - v.pitch) > 1.0e-4f;
                        v.sinceTouch = 0;

                        if (! v.gliding)
                            tune (v, true);

                        if (mode == 2)
                            strum (v, 0, false);
                    }
                }
                else
                {
                    v.down = false;
                    v.held = pedal;

                    if (! pedal)
                    {
                        v.sinceTouch = 0;

                        if (! isSwarm())
                            tune (v, ! v.gliding);
                    }
                }
            }

        return;
    }

    for (auto& v : voices)
        if (v.note == note && v.down && ! v.dying)
        {
            v.down = false;
            v.held = pedal;

            if (! pedal)
            {
                v.sinceTouch = 0;

                if (! isSwarm())
                    tune (v, ! v.gliding);
            }
        }
}

void SwarmGuitarProcessor::allOff (bool fade)
{
    clearHeldNotes();

    for (auto& v : voices)
    {
        if (v.note < 0)
            continue;

        if (fade)
        {
            v.dying = true;

            for (auto& layer : v.strings)
                for (auto& s : layer)
                    s.pluckIn = -1;
        }
        else if (! v.dying)
        {
            v.down = v.held = false;
            v.sinceTouch = 0;

            if (! isSwarm())
                tune (v, ! v.gliding);
        }
    }

    if (! fade)
        pedal = false;
}

void SwarmGuitarProcessor::controller (const torq::MidiMessage& m)
{
    if (m.isPitchWheel())
    {
        bend = (float) (m.getPitchWheelValue() - 8192) / 8192.0f * 2.0f;

        if (! isSwarm())
            for (auto& v : voices)
                if (v.note >= 0)
                    tune (v, ! v.gliding);

        return;
    }

    const auto value = (float) m.getControllerValue() / 127.0f;

    switch (m.getControllerNumber())
    {
        case 5:     ccPortamentoTime = value; break;
        case 7:     volume = value * value; break;
        case 11:    expression = value * value; break;

        case 64:
            pedal = m.getControllerValue() >= 64;

            if (! pedal)
                for (auto& v : voices)
                    if (v.note >= 0 && v.held)
                    {
                        v.held = false;
                        v.sinceTouch = 0;

                        if (! isSwarm())
                            tune (v, ! v.gliding);
                    }
            break;

        case 65:
            ccPortamentoOn = m.getControllerValue() >= 64;
            break;

        default:    break;
    }
}

float SwarmGuitarProcessor::tick (String& s) noexcept
{
    if (s.pluckIn >= 0 && s.pluckIn-- == 0)
    {
        // A pluck: a period of noise, less itself a little later (where along the string the pick is).
        s.period = torq::jmax (2, torq::roundToInt (rate / s.hz));
        s.lag = torq::jlimit (1, s.period - 1, torq::roundToInt (pick->get() * 0.01 * s.period));
        s.excite = 0;
        s.exciteLevel = s.pluckLevel;
        s.exciteCoefficient = torq::jlimit (0.05f, 1.0f, 0.12f + 0.0085f * brightness->get() * (0.4f + 0.6f * s.pluckLevel));
        s.seed = hash (s.seed + 0x9e3779b9u * ++s.plucks);
    }

    const auto at = (double) s.write - s.delay;
    const auto whole = (int) std::floor (at);
    const auto part = (float) (at - whole);
    const auto y = s.line[(size_t) (whole & mask)] * (1.0f - part) + s.line[(size_t) ((whole + 1) & mask)] * part;

    s.lowpass += s.coefficient * (y - s.lowpass);
    auto in = s.lowpass * s.loss;

    if (s.excite >= 0)
    {
        const auto i = s.excite++;
        const auto burst = (i < s.period ? scatter (s.seed + (torq::uint32) i) : 0.0f)
                         - (i >= s.lag && i - s.lag < s.period ? scatter (s.seed + (torq::uint32) (i - s.lag)) : 0.0f);
        s.exciteLowpass += s.exciteCoefficient * (burst - s.exciteLowpass);
        in += s.exciteLowpass * s.exciteLevel;

        if (i > s.period + s.lag + 96)
        {
            s.excite = -1;
            s.exciteLowpass = 0.0f;
        }
    }

    s.line[(size_t) s.write] = in;
    s.write = (s.write + 1) & mask;
    return y;
}

void SwarmGuitarProcessor::renderStrings (int from, int count)
{
    if (count <= 0)
        return;

    const auto guitars = layerCount(), perGuitar = stringCount();
    const auto fade = (float) std::pow (10.0, -6.0 / (fadeSeconds * rate));

    for (int l = 0; l < maxLayers; ++l)
        for (auto* all : { &buses, &heard, &heardByVelocity })
            std::fill_n ((*all)[(size_t) l].begin() + from, count, 0.0f);

    for (auto& v : voices)
    {
        if (v.note < 0)
            continue;

        if (isSwarm())
        {
            renderSwarm (v, from, count, guitars, perGuitar, fade);
            continue;
        }

        // Strum Rate: strummed again and again while the key is down.
        if (v.down && ! v.dying && repeatEvery() > 0.0)
        {
            while (v.strumAt - (double) v.played < (double) count)
            {
                strum (v, torq::jmax (0, (int) (v.strumAt - (double) v.played)), true);
                v.strumAt += repeatEvery();
            }
        }

        v.played += count;

        // To the sample: a fading note ends when it is 120 dB down, a ringing one when it has had its time,
        // wherever the blocks fall.
        const auto step = v.dying ? fade : 1.0f;
        const auto lasts = (torq::int64) (((v.down || v.held) ? 2.0 * sustain->get() : 2.0 * release->get() * 0.001 + 0.05) * rate);
        auto mine = count;
        auto ends = false;

        if (v.dying)
        {
            auto gain = v.gain;

            for (mine = 0; mine < count && gain >= silent; ++mine)
                gain *= step;

            ends = gain < silent;
        }
        else if (v.sinceTouch + count > lasts)
        {
            mine = (int) torq::jlimit ((torq::int64) 0, (torq::int64) count, lasts - v.sinceTouch);
            ends = true;
        }

        if (v.gliding)
        {
            std::array<float, maxStrings> most {};
            auto gain = v.gain;

            for (int i = 0; i < mine; ++i)
            {
                if (v.gliding && (v.glideTick % 32) == 0)
                    steerStrings (v);

                ++v.glideTick;

                for (int l = 0; l < guitars; ++l)
                {
                    auto* out = buses[(size_t) l].data() + from;
                    auto* much = heard[(size_t) l].data() + from;
                    auto* byVelocity = heardByVelocity[(size_t) l].data() + from;

                    for (int n = 0; n < perGuitar; ++n)
                    {
                        auto& s = v.strings[(size_t) l][(size_t) n];

                        if (s.delayStep != 0.0)
                            s.delay = torq::jmax (1.0, s.delay + s.delayStep);

                        const auto y = tick (s) * gain;
                        out[i] += y;
                        most[(size_t) n] = torq::jmax (most[(size_t) n], std::abs (y));
                        much[i] += std::abs (y);
                        byVelocity[i] += std::abs (y) * v.velocity;
                    }
                }

                gain *= step;
            }

            for (int n = 0; n < perGuitar; ++n)
                blockPeaks[(size_t) n] = torq::jmax (blockPeaks[(size_t) n], most[(size_t) n]);

            if (v.dying)
                v.gain = gain;
        }
        else
        {
            for (int l = 0; l < guitars; ++l)
            {
                auto* out = buses[(size_t) l].data() + from;
                auto* much = heard[(size_t) l].data() + from;
                auto* byVelocity = heardByVelocity[(size_t) l].data() + from;

                for (int n = 0; n < perGuitar; ++n)
                {
                    auto& s = v.strings[(size_t) l][(size_t) n];
                    auto gain = v.gain;
                    auto most = 0.0f;

                    for (int i = 0; i < mine; ++i)
                    {
                        const auto y = tick (s) * gain;
                        out[i] += y;
                        most = torq::jmax (most, std::abs (y));
                        much[i] += std::abs (y);
                        byVelocity[i] += std::abs (y) * v.velocity;
                        gain *= step;
                    }

                    blockPeaks[(size_t) n] = torq::jmax (blockPeaks[(size_t) n], most);
                }
            }

            if (v.dying)
                for (int i = 0; i < mine; ++i)
                    v.gain *= step;
        }

        v.sinceTouch += count;

        if (ends)
            free (v);
    }
}

//==============================================================================
void SwarmGuitarProcessor::startSwarm (Voice& v, bool fresh, bool allowGlide)
{
    auto& w = v.swarm;
    const auto count = stringCount();
    const auto glideMs = allowGlide ? effectiveGlideMs() : 0.0f;
    const auto from = glideMs > 0.0f && glideFrom >= 0.0f ? glideFrom : (float) v.note;
    const auto apart = strumTime->get() * 0.001 * rate;

    for (int l = 0; l < maxLayers; ++l)
        for (int n = 0; n < maxStrings; ++n)
        {
            auto& o = w.oscillators[(size_t) l][(size_t) n];
            const auto key = (torq::uint32) (l * 64 + n) * 104729u;

            // Each oscillator glides at its own speed, between 0.55 and 1.45 of Glide, the same every time.
            const auto seconds = glideMs * 0.001 * (1.0 + 0.45 * scatter (key + 7u)) / 3.0;
            o.glide = seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-32.0 / (seconds * rate)));

            if (fresh)
            {
                // A fresh note: each oscillator from its own place in its cycle, the same for the same note and age,
                // so the swarm doesn't start as one hard edge.
                o.pitch = from;
                o.phase = 0.5 + 0.5 * scatter (v.age * 7919u + key);
                o.lowpass = 0.0f;
                o.drift1 = 0.5f + 0.5f * scatter (key + 11u);
                o.drift2 = 0.5f + 0.5f * scatter (key + 13u);
                o.rate1 = (float) ((0.12 + 0.1 * scatter (key + 17u)) / rate);
                o.rate2 = (float) ((0.45 + 0.25 * scatter (key + 19u)) / rate);

                // Strum staggers the entries; an oscillator entering late does so at the middle of its ramp, where it is 0.
                const auto order = n < count ? n : 0;
                o.startIn = torq::roundToInt (apart * order);

                if (o.startIn > 0)
                    o.phase = 0.5;
            }
            else if (glideMs > 0.0f)
            {
                o.pitch = from;
            }
            else
            {
                o.pitch = (float) v.note;
            }
        }

    if (fresh)
    {
        w.filter = {};
        w.envelope = w.opening = 0.0f;
        const auto c = converge->get();
        w.fan = c < 0.0f ? 0.0f : 1.0f;
    }

    glideFrom = (float) v.note;
    fire (v);
    v.sinceTouch = 0;
    steerSwarm (v);
}

void SwarmGuitarProcessor::glideSwarm (Voice& v, bool retrigger)
{
    auto& w = v.swarm;
    const auto glideMs = effectiveGlideMs();

    for (int l = 0; l < maxLayers; ++l)
        for (int n = 0; n < maxStrings; ++n)
        {
            auto& o = w.oscillators[(size_t) l][(size_t) n];
            const auto key = (torq::uint32) (l * 64 + n) * 104729u;
            const auto seconds = glideMs * 0.001 * (1.0 + 0.45 * scatter (key + 7u)) / 3.0;
            o.glide = seconds <= 0.0 ? 1.0f : (float) (1.0 - std::exp (-32.0 / (seconds * rate)));

            if (glideMs <= 0.0f)
                o.pitch = (float) v.note;
        }

    if (retrigger)
        fire (v);

    v.sinceTouch = 0;
    steerSwarm (v);
}

void SwarmGuitarProcessor::fire (Voice& v)
{
    v.swarm.attacking = true;
    v.swarm.opened = false;
}

void SwarmGuitarProcessor::steerSwarm (Voice& v)
{
    // Once a grid step: where each oscillator's pitch is, and the filter.
    auto& w = v.swarm;
    const auto count = stringCount();
    const auto tuningIndex = tuning->getIndex();
    const auto amount = spread->get() * w.fan;
    const auto wander = drift->get() * 0.3f;          // cents at 100%: up to 30 either way
    const auto bright = brightness->get() * 0.01f;
    const auto keyCut = 1.5 + 40.0 * bright * bright;
    const auto target = (float) v.note + bend;

    for (int l = 0; l < maxLayers; ++l)
        for (int n = 0; n < count; ++n)
        {
            auto& o = w.oscillators[(size_t) l][(size_t) n];
            o.pitch += (target - o.pitch) * o.glide;

            const auto twoPi = torq::MathConstants<float>::twoPi;
            const auto cents = fanOf (n, count, amount) + centsOf (l, n, detune->get())
                             + wander * (std::sin (twoPi * o.drift1) + 0.5f * std::sin (twoPi * o.drift2)) / 1.5f;
            auto hz = 440.0 * std::exp2 ((o.pitch + (float) octaveOf (tuningIndex, n, count) + cents * 0.01f - 69.0) / 12.0);
            hz = torq::jlimit (lowestHz, rate * 0.45, hz);
            o.step = hz / rate;

            // Brightness: a gentle low-pass that follows each oscillator's pitch, from a soft ramp to the full saw.
            const auto w0 = torq::MathConstants<double>::twoPi * torq::jmin (hz * keyCut, rate * 0.45) / rate;
            o.coefficient = (float) (w0 / (1.0 + w0));
        }

    // The filter: Cutoff, opened by its envelope (up to 7 octaves, more for a harder note) and half following the note.
    const auto octaves = filterEnvelope->get() * 0.07f * w.opening * (0.5f + 0.5f * v.velocity) + ((float) v.note - 60.0f) / 24.0f;
    const auto hz = torq::jlimit (20.0, rate * 0.45, (double) cutoff->get() * std::exp2 ((double) octaves));
    w.g = (float) std::tan (torq::MathConstants<double>::pi * hz / rate);
    w.k = 2.0f - 1.94f * resonance->get() * 0.01f;
}

void SwarmGuitarProcessor::renderSwarm (Voice& v, int from, int count, int guitars, int perGuitar, float step)
{
    auto& w = v.swarm;
    const auto sounding = v.down || v.held;
    const auto attackStep = 1.0f / (float) torq::jmax (0.002 * rate, attack->get() * 0.001 * rate);
    const auto decayStep = (float) std::pow (10.0, -3.0 / (decay->get() * 0.001 * rate));          // 60 dB over Decay
    const auto releaseStep = (float) std::pow (10.0, -3.0 / (release->get() * 0.001 * rate));      // and over Release
    const auto hold = sustainLevel->get() * 0.01f;
    const auto c = converge->get();
    const auto fanStep = c == 0.0f ? 0.0f : (float) (1.0 - std::exp (-1.0 / (std::abs (c) * 0.001 * rate)));
    const auto fanTo = c < 0.0f ? 1.0f : c > 0.0f ? 0.0f : 1.0f;
    const auto invSqrtPerGuitar = 0.9f / std::sqrt ((float) perGuitar);
    const auto velStep = (float) (1.0 - std::exp (-1.0 / (0.02 * rate)));
    const auto repeat = repeatEvery();
    std::array<float, maxStrings> most {};
    auto ends = false;

    for (int i = 0; i < count; ++i)
    {
        // It ends 120 dB down, to the sample wherever the blocks fall: faded out, or let go and released.
        if ((v.dying && v.gain < silent) || (! sounding && ! v.dying && w.envelope < silent))
        {
            ends = true;
            break;
        }

        const auto at = v.played + i;

        // Strum Rate fires the envelopes again while the key is down.
        if (repeat > 0.0 && v.down && ! v.dying && (double) at >= v.strumAt)
        {
            fire (v);
            v.strumAt += repeat;
        }

        if (at % 32 == 0)
            steerSwarm (v);

        if (! torq::exactlyEqual (v.velocity, v.targetVelocity))
        {
            v.velocity += velStep * (v.targetVelocity - v.velocity);

            if (std::abs (v.targetVelocity - v.velocity) < 1.0e-5f)
                v.velocity = v.targetVelocity;
        }

        // The envelopes, a sample at a time: the level's up over Attack, down to Sustain Level over Decay, out over
        // Release; the filter's up with it and down to nothing.
        if (sounding && w.attacking)
        {
            w.envelope += attackStep;
            w.opening += attackStep;

            if (w.envelope >= 1.0f)
            {
                w.envelope = 1.0f;
                w.attacking = false;
            }

            w.opening = torq::jmin (w.opening, 1.0f);
        }
        else if (sounding)
        {
            w.envelope = hold + (w.envelope - hold) * decayStep;
            w.opening *= decayStep;
        }
        else
        {
            w.envelope *= releaseStep;
            w.opening *= releaseStep;
        }

        w.fan += (fanTo - w.fan) * fanStep;
        const auto gain = v.gain * w.envelope * (v.velocity * invSqrtPerGuitar);

        for (int l = 0; l < guitars; ++l)
        {
            auto sum = 0.0f;

            for (int n = 0; n < perGuitar; ++n)
            {
                auto& o = w.oscillators[(size_t) l][(size_t) n];
                o.drift1 += o.rate1;
                o.drift2 += o.rate2;
                o.drift1 -= (float) (int) o.drift1;
                o.drift2 -= (float) (int) o.drift2;

                if (o.startIn > 0)
                {
                    --o.startIn;
                    continue;
                }

                // A sawtooth, its jump smoothed over the samples either side (polyBLEP), then its low-pass.
                auto y = (float) (2.0 * o.phase - 1.0);
                const auto t = o.phase, dt = o.step;

                if (t < dt)
                {
                    const auto x = t / dt;
                    y -= (float) (x + x - x * x - 1.0);
                }
                else if (t > 1.0 - dt)
                {
                    const auto x = (t - 1.0) / dt;
                    y -= (float) (x * x + x + x + 1.0);
                }

                o.phase += dt;

                if (o.phase >= 1.0)
                    o.phase -= 1.0;

                o.lowpass += o.coefficient * (y - o.lowpass);
                sum += o.lowpass;
                most[(size_t) n] = torq::jmax (most[(size_t) n], std::abs (o.lowpass) * gain);
            }

            // The guitar's resonant low-pass (a state-variable filter, trapezoidal).
            auto& f = w.filter[(size_t) l];
            const auto v3 = sum - f[1];
            const auto v1 = (w.g * v3 + f[0]) / (1.0f + w.g * (w.g + w.k));
            const auto v2 = f[1] + w.g * v1;
            f[0] = 2.0f * v1 - f[0];
            f[1] = 2.0f * v2 - f[1];

            buses[(size_t) l][(size_t) (from + i)] += v2 * gain;
            heard[(size_t) l][(size_t) (from + i)] += std::abs (v2 * gain);
            heardByVelocity[(size_t) l][(size_t) (from + i)] += std::abs (v2 * gain) * v.velocity;
        }

        if (v.dying)
            v.gain *= step;
    }

    for (int n = 0; n < perGuitar; ++n)
        blockPeaks[(size_t) n] = torq::jmax (blockPeaks[(size_t) n], most[(size_t) n]);

    v.played += count;
    v.sinceTouch += count;

    if (ends || (v.dying && v.gain < silent) || (! sounding && ! v.dying && w.envelope < silent))
        free (v);
}

double SwarmGuitarProcessor::shape (double x, double& before, double bias) noexcept
{
    // tanh, anti-aliased by its antiderivative: the mean of the curve between the last sample and this one.
    const auto lean = std::tanh (bias);
    const auto change = x - before;
    const auto y = std::abs (change) < 1.0e-5 ? std::tanh (0.5 * (x + before) + bias) - lean
                                               : ((logCosh (x + bias) - x * lean) - (logCosh (before + bias) - before * lean)) / change;
    before = x;
    return y;
}

void SwarmGuitarProcessor::setAmps()
{
    for (auto& a : amps)
    {
        set (a.lowCut, highPass (85.0, 0.7, rate));
        set (a.body, peak (140.0, 1.0, 3.0, rate));
        set (a.presence, peak (2400.0, 1.2, 4.0, rate));
        set (a.tone1, lowPass (tone->get(), 0.7, rate));
        set (a.tone2, lowPass (tone->get(), 0.7, rate));
    }
}

void SwarmGuitarProcessor::processBlock (torq::AudioBuffer<float>& buffer, torq::MidiBuffer& midi)
{
    const auto n = buffer.getNumSamples();
    buffer.clear();

    for (auto* all : { &buses, &heard, &heardByVelocity })
        for (auto& b : *all)
            if ((int) b.size() < n)
                b.resize ((size_t) n);

    if (auto* head = getPlayHead())
        if (const auto position = head->getPosition())
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 0.0)
                tempo = *bpm;

    // A change of source starts afresh: what was sounding stops.
    if (source->getIndex() != lastSource)
    {
        for (auto& v : voices)
            if (v.note >= 0)
                free (v);

        clearHeldNotes();
        lastSource = source->getIndex();
    }

    const auto knobGlide = glideTime->get();

    if (lastGlideParam >= 0.0f && ! torq::exactlyEqual (knobGlide, lastGlideParam))
        ccPortamentoTime = -1.0f;

    lastGlideParam = knobGlide;

    if (! isSwarm())
        for (auto& v : voices)
            if (v.note >= 0)
                tune (v, ! v.gliding);

    setAmps();
    blockPeaks.fill (0.0f);

    int done = 0;

    for (const auto meta : midi)
    {
        const auto at = torq::jlimit (done, n, meta.samplePosition);
        renderStrings (done, at - done);
        done = at;

        const auto m = meta.getMessage();

        if (m.isNoteOn())
        {
            noteOn (m.getNoteNumber(), m.getFloatVelocity());
            lastNote.store (m.getNoteNumber(), std::memory_order_relaxed);
        }
        else if (m.isNoteOff())
            noteOff (m.getNoteNumber());
        else if (m.isAllSoundOff())
            allOff (true);
        else if (m.isAllNotesOff())
            allOff (false);
        else if (m.isController() || m.isPitchWheel())
            controller (m);
    }

    renderStrings (done, n - done);
    midi.clear();

    for (size_t i = 0; i < blockPeaks.size(); ++i)
        ringing[i].store (blockPeaks[i], std::memory_order_relaxed);

    // Each guitar through its own amp, then to its place across the field.
    const auto guitars = layerCount();
    const auto kind = amp->getIndex();
    const auto d = drive->get() * 0.01;
    const auto first = kind == 0 ? torq::Decibels::decibelsToGain (12.0 + 42.0 * d) : torq::Decibels::decibelsToGain (30.0 * d);
    const auto second = 2.0 + 4.0 * d;
    const auto tight = (float) (1.0 - std::exp (-torq::MathConstants<double>::twoPi * (kind == 0 ? 110.0 : 60.0) / rate));
    const auto between = (float) (1.0 - std::exp (-torq::MathConstants<double>::twoPi * 40.0 / rate));
    const auto gain = torq::Decibels::decibelsToGain (level->get()) * volume * expression * std::sqrt (2.0f / (float) guitars);
    const auto gainFrom = lastGain < 0.0f ? gain : lastGain;
    const auto channels = buffer.getNumChannels();
    const auto sense = kind == 2 ? 0.0f : velocitySense->get() * 0.01f;   // with no amp, velocity already sets the level
    const auto followStep = (float) (1.0 - std::exp (-1.0 / (0.02 * rate)));

    for (int l = 0; l < guitars; ++l)
    {
        auto& a = amps[(size_t) l];
        auto* x = buses[(size_t) l].data();
        const auto place = guitars == 1 ? 0.0f : (2.0f * (float) l / (float) (guitars - 1) - 1.0f) * width->get() * 0.01f;
        const auto angle = (place + 1.0f) * torq::MathConstants<float>::pi * 0.25f;
        const auto left = std::cos (angle), right = std::sin (angle);

        // Velocity after the amp: the guitar's notes' velocities, each weighed by how loud it is (smoothed over
        // about 20 ms, sample by sample, so blocks of any size agree), so a soft note comes out quieter however
        // hard the amp evens it out. Exact for one note; silence keeps the last weight, for the amp's own tail.
        auto& follow = velocityFollow[(size_t) l];
        const auto* much = heard[(size_t) l].data();
        const auto* byVelocity = heardByVelocity[(size_t) l].data();

        for (int i = 0; i < n; ++i)
        {
            auto y = x[i] * 0.5f;

            if (kind != 2)
            {
                a.tight += tight * (y - a.tight);
                auto stage = shape ((double) (y - a.tight) * first, a.before1, kind == 0 ? 0.35 : 0.1);

                a.between += between * ((float) stage - a.between);
                stage -= a.between;

                if (kind == 0)
                    stage = shape (stage * second, a.before2, 0.0);

                y = (float) stage * 0.7f;
                y = a.tone2.process (a.tone1.process (a.presence.process (a.body.process (a.lowCut.process (y)))));
            }

            follow.much += followStep * (much[i] - follow.much);
            follow.byVelocity += followStep * (byVelocity[i] - follow.byVelocity);

            if (follow.much > 1.0e-9f)
                follow.weight = follow.byVelocity / follow.much;
            else
                follow.much = follow.byVelocity = 0.0f;   // silent: no denormals as they die away

            y *= (gainFrom + (gain - gainFrom) * (float) (i + 1) / (float) n) * (1.0f - sense + sense * follow.weight);

            if (channels >= 2)
            {
                buffer.addSample (0, i, y * left);
                buffer.addSample (1, i, y * right);
            }
            else if (channels == 1)
            {
                buffer.addSample (0, i, y * 0.5f * (left + right));
            }
        }
    }

    lastGain = gain;
}
}
