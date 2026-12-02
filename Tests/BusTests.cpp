// Delay compensation through buses must be exact, so mixes are compared bit for bit.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include "../Source/AudioFileIO.h"
#include "../Source/SessionMixer.h"
#include "../Source/TrackEffects.h"
#include "../Source/TrackTemplate.h"
#include "../Source/Bounce.h"
#include "../Source/AudioEngine.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "BusTests.h"

namespace
{
    using TestUtils::check;
    using TestPlugins::DelayPlugin;

    constexpr double rate = 48000.0;
    constexpr int length = 9000;

    AudioDocument::Snapshot noise (int channels, int frames, int seed)
    {
        torq::Random r (seed);
        torq::AudioBuffer<float> b (channels, frames);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < frames; ++i)
                b.setSample (ch, i, r.nextFloat() * 0.5f - 0.25f);

        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (b)), 0, frames } };
        return std::make_shared<const AudioSnapshot> (channels, std::move (segments));
    }

    void addNoiseClip (SessionState& s, SessionTrack& t, int channels, torq::int64 position, int seed)
    {
        SessionClip c;
        c.id = s.nextId++;
        c.audio = noise (channels, 6000, seed);
        c.position = position;
        c.length = c.audio->getNumFrames();
        c.fadeIn = 50;
        c.fadeOut = 300;
        t.clips.push_back (c);
    }

    /** Tracks A (mono) and B (stereo); bus X gets A after its volume and B before its; bus Y gets B after. */
    SessionState routed()
    {
        SessionState s;
        s.sampleRate = rate;
        auto& a = s.addTrack();
        a.pan = -0.4f;
        a.gainDb = -2.0f;
        addNoiseClip (s, a, 1, 40, 3);
        auto& b = s.addTrack();
        b.gainDb = 1.5f;
        addNoiseClip (s, b, 2, 900, 4);
        auto& x = s.addBus();
        x.gainDb = -3.0f;
        x.pan = 0.3f;
        auto& y = s.addBus();
        y.gainDb = -1.0f;

        SessionEdits::setSend (s, s.tracks[0].id, { s.tracks[2].id, 0.0f, false });
        SessionEdits::setSend (s, s.tracks[1].id, { s.tracks[2].id, -6.0f, true });
        SessionEdits::setSend (s, s.tracks[1].id, { s.tracks[3].id, -10.0f, false });
        return s;
    }

    torq::AudioBuffer<float> play (const SessionState& s, torq::int64 start, int frames, int blockSize, SessionMixer::Inserts* inserts)
    {
        torq::AudioBuffer<float> out (2, frames);
        SessionMixer::Buffers buffers;
        buffers.reserve (512);

        if (inserts != nullptr)
            SessionMixer::prime (s, start, buffers, *inserts);

        for (int p = 0; p < frames; p += blockSize)
            SessionMixer::render (s, start + p, out, p, torq::jmin (blockSize, frames - p), buffers, inserts);

        return out;
    }

    /** Track index alone, at gainDb, with no sends. */
    torq::AudioBuffer<float> alone (const SessionState& s, int index, float gainDb)
    {
        SessionState one;
        one.sampleRate = s.sampleRate;
        one.tracks.push_back (s.tracks[(size_t) index]);
        one.tracks[0].gainDb = gainDb;
        one.tracks[0].sends.clear();
        return play (one, 0, length, length, nullptr);
    }

    float gain (float db)                        { return torq::Decibels::decibelsToGain (db); }

    /** out += src * left/right. */
    void add (torq::AudioBuffer<float>& out, const torq::AudioBuffer<float>& src, float left, float right)
    {
        out.addFrom (0, 0, src, 0, 0, out.getNumSamples(), left);
        out.addFrom (1, 0, src, 1, 0, out.getNumSamples(), right);
    }

    float worst (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        float w = 0.0f;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                w = torq::jmax (w, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));

        return w;
    }

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        return worst (a, b) == 0.0f;
    }

    /** Plays into the player's channels: the mix, then one for each interface output. */
    torq::AudioBuffer<float> playWide (const SessionState& s, torq::int64 start, int frames, int blockSize, SessionMixer::Inserts* inserts)
    {
        torq::AudioBuffer<float> out (DocumentPlayerProcessor::clickChannel, frames);
        SessionMixer::Buffers buffers;
        buffers.reserve (512);

        if (inserts != nullptr)
            SessionMixer::prime (s, start, buffers, *inserts);

        for (int p = 0; p < frames; p += blockSize)
            SessionMixer::render (s, start + p, out, p, torq::jmin (blockSize, frames - p), buffers, inserts);

        return out;
    }

    /** Channels first and first + 1 of b, as a stereo buffer. */
    torq::AudioBuffer<float> pairOf (const torq::AudioBuffer<float>& b, int first)
    {
        torq::AudioBuffer<float> out (2, b.getNumSamples());
        out.copyFrom (0, 0, b, first, 0, b.getNumSamples());
        out.copyFrom (1, 0, b, first + 1, 0, b.getNumSamples());
        return out;
    }

    /** True when every channel of b but those listed is silent. */
    bool silentBut (const torq::AudioBuffer<float>& b, std::initializer_list<int> channels)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            if (std::find (channels.begin(), channels.end(), ch) == channels.end() && b.getMagnitude (ch, 0, b.getNumSamples()) != 0.0f)
                return false;

        return true;
    }

    torq::AudioBuffer<float> slice (const torq::AudioBuffer<float>& b, int start, int frames)
    {
        torq::AudioBuffer<float> out (2, frames);
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom (ch, 0, b, ch, start, frames);
        return out;
    }
}

void runBusTests()
{
    const auto s = routed();
    const auto aPost = alone (s, 0, -2.0f), bPre = alone (s, 1, 0.0f), bPost = alone (s, 1, 1.5f);
    const auto [xl, xr] = SessionMixer::panGains (0.3f, 2);
    const auto x = gain (-3.0f), y = gain (-1.0f);

    // The routing, against the same sums made by hand.
    {
        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        add (expected, aPost, 1.0f, 1.0f);
        add (expected, bPost, 1.0f, 1.0f);
        add (expected, aPost, x * xl, x * xr);                                        // A after its volume, to X
        add (expected, bPre, gain (-6.0f) * x * xl, gain (-6.0f) * x * xr);           // B before its volume, to X
        add (expected, bPost, gain (-10.0f) * y, gain (-10.0f) * y);                  // B after its volume, to Y

        const auto w = worst (play (s, 0, length, 512, nullptr), expected);
        check (w < 1.0e-6f, "buses: pre- and post-fader sends, bus volume and pan add up (worst " + torq::String (w, 9) + ")");

        auto mutedX = s;
        mutedX.tracks[2].mute = true;
        torq::AudioBuffer<float> noX (2, length);
        noX.clear();
        add (noX, aPost, 1.0f, 1.0f);
        add (noX, bPost, 1.0f, 1.0f);
        add (noX, bPost, gain (-10.0f) * y, gain (-10.0f) * y);
        const auto wm = worst (play (mutedX, 0, length, 512, nullptr), noX);
        check (wm < 1.0e-6f, "buses: a muted bus plays nothing (worst " + torq::String (wm, 9) + ")");
    }

    // Solo: a soloed bus brings its tracks; a soloed track brings its buses.
    {
        auto soloX = s;
        soloX.tracks[2].solo = true;
        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        add (expected, aPost, 1.0f, 1.0f);
        add (expected, bPost, 1.0f, 1.0f);
        add (expected, aPost, x * xl, x * xr);
        add (expected, bPre, gain (-6.0f) * x * xl, gain (-6.0f) * x * xr);
        const auto w1 = worst (play (soloX, 0, length, 512, nullptr), expected);
        check (w1 < 1.0e-6f, "buses: soloing a bus plays it and the tracks feeding it, not other buses");

        auto soloA = s;
        soloA.tracks[0].solo = true;
        expected.clear();
        add (expected, aPost, 1.0f, 1.0f);
        add (expected, aPost, x * xl, x * xr);
        const auto w2 = worst (play (soloA, 0, length, 512, nullptr), expected);
        check (w2 < 1.0e-6f, "buses: soloing a track plays it and the buses it feeds, and nothing else");

        // Solo safe: with A soloed, a solo-safe B plays, with its send into X (which A's solo
        // brings); a solo-safe Y adds what B sends it; a solo-safe bus alone hears nothing, as
        // nothing playing feeds it.
        auto safeB = soloA;
        safeB.tracks[1].soloSafe = true;
        add (expected, bPost, 1.0f, 1.0f);
        add (expected, bPre, gain (-6.0f) * x * xl, gain (-6.0f) * x * xr);
        const auto w3 = worst (play (safeB, 0, length, 512, nullptr), expected);

        auto safeBY = safeB;
        safeBY.tracks[3].soloSafe = true;
        add (expected, bPost, gain (-10.0f) * y, gain (-10.0f) * y);
        const auto w4 = worst (play (safeBY, 0, length, 512, nullptr), expected);

        auto safeY = soloA;
        safeY.tracks[3].soloSafe = true;
        const auto w5 = worst (play (safeY, 0, length, 512, nullptr), play (soloA, 0, length, 512, nullptr));

        auto mutedSafe = safeB;
        mutedSafe.tracks[1].mute = true;
        auto unsoloed = s;
        unsoloed.tracks[1].soloSafe = true;
        check (w3 < 1.0e-6f && w4 < 1.0e-6f && torq::exactlyEqual (w5, 0.0f)
                   && same (play (mutedSafe, 0, length, 512, nullptr), play (soloA, 0, length, 512, nullptr))
                   && same (play (unsoloed, 0, length, 512, nullptr), play (s, 0, length, 512, nullptr)),
               "buses: solo safe tracks and buses play beside a solo (a bus only what plays into it); muted still mutes; no effect without a solo (worst "
                   + torq::String (torq::jmax (w3, w4), 9) + " against sums made by hand)");
    }

    // Polarity: a track's output (with what it sends) turned upside down, bit for bit; a bus's too.
    {
        const auto negated = [] (torq::AudioBuffer<float> b)
        {
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                torq::FloatVectorOperations::negate (b.getWritePointer (ch), b.getReadPointer (ch), b.getNumSamples());

            return b;
        };

        auto onlyA = s;
        onlyA.tracks[1].mute = true;
        auto invertedA = onlyA;
        invertedA.tracks[0].invertPolarity = true;
        auto onlyB = s;
        onlyB.tracks[0].mute = true;
        auto invertedB = onlyB;
        invertedB.tracks[1].invertPolarity = true;
        const auto trackFlipped = same (play (invertedA, 0, length, 512, nullptr), negated (play (onlyA, 0, length, 512, nullptr)))
                                  && same (play (invertedB, 0, length, 512, nullptr), negated (play (onlyB, 0, length, 512, nullptr)));

        // A inverted and X inverted: A's direct sound upside down, its send through X the right way up.
        auto twice = invertedA;
        twice.tracks[2].invertPolarity = true;
        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        add (expected, aPost, -1.0f, -1.0f);
        add (expected, aPost, x * xl, x * xr);
        const auto w = worst (play (twice, 0, length, 512, nullptr), expected);

        auto frozenFrom = s;
        frozenFrom.tracks[0].invertPolarity = true;
        const auto source = SessionEdits::frozenSource (frozenFrom, frozenFrom.tracks[0].id);
        check (trackFlipped && w < 1.0e-6f && source.tracks.size() == 1 && ! source.tracks[0].invertPolarity,
               "polarity: an inverted track sounds (and sends, before and after its volume) exactly upside down; an inverted bus flips what reaches it; "
               "freezing renders without it (worst " + torq::String (w, 9) + " against sums made by hand)");
    }

    // Delay compensation through buses: effects on A (300), X (500) and Y (64), none on B.
    {
        const auto dry = play (s, 0, length, length, nullptr);
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (s.tracks[0].id, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (s.tracks[2].id, std::make_unique<DelayPlugin> (500, 1.0f));
        effects.add (s.tracks[3].id, std::make_unique<DelayPlugin> (64, 1.0f));

        check (same (play (s, 0, length, 333, &effects), dry),
               "buses: tracks and buses with 300, 500 and 64 frames of latency line up bit for bit");
        check (same (play (s, 0, length, 2900, &effects), dry), "buses: the same in 2900-frame blocks");
        check (same (play (s, 2500, 4000, 256, &effects), slice (dry, 2500, 4000)),
               "buses: playing from 2500 after priming matches the dry mix bit for bit");

        // A bus effect that does something: X at half level.
        dynamic_cast<DelayPlugin*> (effects.getPlugin (s.tracks[2].id, 0))->gain = 0.5f;
        auto halfX = s;
        halfX.tracks[2].gainDb += torq::Decibels::gainToDecibels (0.5f);
        const auto w = worst (play (s, 0, length, 512, &effects), play (halfX, 0, length, length, nullptr));
        check (w < 1.0e-6f, "buses: a bus plays through its effects (worst " + torq::String (w, 9) + ")");
    }

    // Edits.
    {
        auto e = s;
        auto& folder = e.addFolder();
        auto& vca = e.addVca();
        auto& pat = e.addPatternTrack();
        const auto folderId = folder.id, vcaId = vca.id, patId = pat.id;
        check (! SessionEdits::setSend (e, e.tracks[0].id, { e.tracks[1].id, 0.0f, false })
                   && ! SessionEdits::setSend (e, e.tracks[2].id, { e.tracks[2].id, 0.0f, false })
                   && ! SessionEdits::setSend (e, folderId, { e.tracks[2].id, 0.0f, false })
                   && ! SessionEdits::setSend (e, vcaId, { e.tracks[2].id, 0.0f, false })
                   && ! SessionEdits::setSend (e, patId, { e.tracks[2].id, 0.0f, false })
                   && SessionEdits::setSend (e, e.tracks[2].id, { e.tracks[3].id, -3.0f, false })
                   && ! SessionEdits::setSend (e, e.tracks[3].id, { e.tracks[2].id, 0.0f, false }),
               "buses: sends target buses only; folders, VCAs, pattern tracks and cycles refused; acyclic bus-to-bus sends allowed");
        SessionEdits::removeSend (e, e.tracks[2].id, e.tracks[3].id);
        SessionEdits::removeTrack (e, (int) e.tracks.size() - 1);
        SessionEdits::removeTrack (e, (int) e.tracks.size() - 1);
        SessionEdits::removeTrack (e, (int) e.tracks.size() - 1);

        SessionEdits::setSend (e, e.tracks[0].id, { e.tracks[2].id, -4.0f, true });
        check (e.tracks[0].sends.size() == 1 && e.tracks[0].sends[0].gainDb == -4.0f && e.tracks[0].sends[0].preFader,
               "buses: setting an existing send changes it");

        const auto clipId = e.tracks[0].clips[0].id;
        SessionEdits::moveClip (e, clipId, 2, 1234);
        const auto where = e.findClip (clipId);
        check (where.has_value() && where->first == 0 && e.tracks[0].clips[0].position == 1234,
               "buses: a clip dragged onto a bus only moves in time");

        SessionEdits::addClip (e, 3, {}, noise (1, 100, 9), 0);
        check (e.tracks.size() == 5 && ! e.tracks[4].isBus && e.tracks[4].clips.size() == 1 && e.tracks[4].name == "Track 3",
               "buses: audio added on a bus goes to a new track");

        SessionEdits::removeTrack (e, 2);
        check (e.tracks[0].sends.empty() && e.tracks[1].sends.size() == 1, "buses: deleting a bus removes the sends to it");
        check (e.addBus().name == "Bus 3", "buses: buses are numbered on their own, skipping names in use");
    }

    // Outputs: A plays into Y in place of the mix, after its volume; its send to X stays.
    {
        auto out = s;
        const auto changed = SessionEdits::setTrackOutput (out, out.tracks[0].id, out.tracks[3].id);
        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        add (expected, bPost, 1.0f, 1.0f);
        add (expected, aPost, y, y);                                                  // A through Y, not the mix
        add (expected, aPost, x * xl, x * xr);
        add (expected, bPre, gain (-6.0f) * x * xl, gain (-6.0f) * x * xr);
        add (expected, bPost, gain (-10.0f) * y, gain (-10.0f) * y);
        const auto w = worst (play (out, 0, length, 512, nullptr), expected);
        check (changed && w < 1.0e-6f,
               "outputs: a track played into a bus is heard through it and not in the mix, its sends as they were (worst " + torq::String (w, 9) + ")");

        auto mutedY = out;
        mutedY.tracks[3].mute = true;
        torq::AudioBuffer<float> noY (2, length);
        noY.clear();
        add (noY, bPost, 1.0f, 1.0f);
        add (noY, aPost, x * xl, x * xr);
        add (noY, bPre, gain (-6.0f) * x * xl, gain (-6.0f) * x * xr);
        const auto wm = worst (play (mutedY, 0, length, 512, nullptr), noY);

        auto soloY = out;
        soloY.tracks[3].solo = true;
        torq::AudioBuffer<float> fromY (2, length);
        fromY.clear();
        add (fromY, aPost, y, y);
        add (fromY, bPost, 1.0f, 1.0f);
        add (fromY, bPost, gain (-10.0f) * y, gain (-10.0f) * y);
        const auto ws = worst (play (soloY, 0, length, 512, nullptr), fromY);

        auto soloA = out;
        soloA.tracks[0].solo = true;
        torq::AudioBuffer<float> fromA (2, length);
        fromA.clear();
        add (fromA, aPost, y, y);
        add (fromA, aPost, x * xl, x * xr);
        const auto wa = worst (play (soloA, 0, length, 512, nullptr), fromA);
        check (wm < 1.0e-6f && ws < 1.0e-6f && wa < 1.0e-6f,
               "outputs: muting the bus silences the track played into it (but not its sends); soloing the bus brings that track; "
               "soloing the track brings its bus (worst " + torq::String (torq::jmax (wm, ws, wa), 9) + ")");

        const auto dry = play (out, 0, length, length, nullptr);
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (out.tracks[0].id, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (out.tracks[2].id, std::make_unique<DelayPlugin> (500, 1.0f));
        effects.add (out.tracks[3].id, std::make_unique<DelayPlugin> (64, 1.0f));
        check (same (play (out, 0, length, 333, &effects), dry) && same (play (out, 2500, 4000, 256, &effects), slice (dry, 2500, 4000)),
               "outputs: with 300, 500 and 64 frames of latency on the track and both buses, the routed mix lines up bit for bit, from the start and after priming");

        auto e = out;
        const auto refused = ! SessionEdits::setTrackOutput (e, e.tracks[2].id, e.tracks[2].id)       // a bus into itself
                             && ! SessionEdits::setTrackOutput (e, e.tracks[1].id, e.tracks[0].id)    // to a track
                             && ! SessionEdits::setTrackOutput (e, e.tracks[0].id, e.tracks[3].id)    // already so
                             && ! SessionEdits::setTrackOutput (e, e.tracks[1].id, 9999);
        auto back = e;
        const auto toMix = SessionEdits::setTrackOutput (back, back.tracks[0].id, 0) && back.tracks[0].outputBusId == 0;
        const auto frozen = SessionEdits::frozenSource (e, e.tracks[0].id);
        SessionEdits::removeTrack (e, 3);
        check (refused && toMix && e.tracks[0].outputBusId == 0 && frozen.tracks.size() == 1 && frozen.tracks[0].outputBusId == 0,
               "outputs: only into a bus, not itself; back to the mix with 0; deleting the bus sends it to the mix; freezing renders without it");

        auto dir = torq::File::createTempFile ("output");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);
        auto noClips = out;

        for (auto& t : noClips.tracks)
            t.clips.clear();

        const auto target = dir.getChildFile ("output.tqsession");
        const auto saved = SessionFile::save (noClips, target).isEmpty();
        const auto loaded = SessionFile::load (target, formats);
        const auto& lt = loaded.state.tracks;
        const auto file = saved && lt.size() == 4 && lt[0].outputBusId == lt[3].id && lt[1].outputBusId == 0;
        dir.deleteRecursively();

        const auto xml = TrackTemplate::create (out, out.tracks[0].id, nullptr);
        auto other = s;
        const auto added = TrackTemplate::add (other, *xml);
        const auto* made = other.findTrack (added.trackId);
        SessionState noBuses;
        noBuses.sampleRate = rate;
        const auto missing = TrackTemplate::add (noBuses, *xml);
        check (file && made != nullptr && made->outputBusId == other.tracks[3].id && missing.missingBuses.contains ("Bus 2")
                   && noBuses.findTrack (missing.trackId)->outputBusId == 0,
               "outputs: kept in session files; a track template keeps it by the bus's name, and says when there is no such bus");
    }

    // Bus into bus: X plays into Y in place of the mix; C plays straight into the mix.
    {
        auto chain = s;
        auto& c = chain.addTrack();
        addNoiseClip (chain, c, 2, 2000, 5);
        const auto cMix = alone (chain, 4, 0.0f);
        const auto routedOk = SessionEdits::setTrackOutput (chain, chain.tracks[2].id, chain.tracks[3].id);

        // X's input (A after its volume, B before its) through X's volume and pan, then Y's volume.
        torq::AudioBuffer<float> fromX (2, length);
        fromX.clear();
        add (fromX, aPost, x * xl * y, x * xr * y);
        add (fromX, bPre, gain (-6.0f) * x * xl * y, gain (-6.0f) * x * xr * y);

        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        add (expected, aPost, 1.0f, 1.0f);
        add (expected, bPost, 1.0f, 1.0f);
        add (expected, fromX, 1.0f, 1.0f);
        add (expected, bPost, gain (-10.0f) * y, gain (-10.0f) * y);
        auto withC = expected;
        add (withC, cMix, 1.0f, 1.0f);
        const auto w = worst (play (chain, 0, length, 512, nullptr), withC);

        // The same with the buses the other way round in the list.
        auto swapped = chain;
        std::swap (swapped.tracks[2], swapped.tracks[3]);
        const auto wSwapped = worst (play (swapped, 0, length, 333, nullptr), withC);
        check (routedOk && w < 1.0e-6f && wSwapped < 1.0e-6f,
               "bus into bus: a bus played into another is heard through both, in either order in the list (worst "
               + torq::String (torq::jmax (w, wSwapped), 9) + ")");

        auto mutedY = chain;
        mutedY.tracks[3].mute = true;
        torq::AudioBuffer<float> noY (2, length);
        noY.clear();
        add (noY, aPost, 1.0f, 1.0f);
        add (noY, bPost, 1.0f, 1.0f);
        add (noY, cMix, 1.0f, 1.0f);
        const auto wm = worst (play (mutedY, 0, length, 512, nullptr), noY);

        // Soloing either bus brings the other and what feeds them, and leaves C out.
        auto soloX = chain;
        soloX.tracks[2].solo = true;
        auto soloY = chain;
        soloY.tracks[3].solo = true;
        const auto wx = worst (play (soloX, 0, length, 512, nullptr), expected);
        const auto wy = worst (play (soloY, 0, length, 512, nullptr), expected);
        check (wm < 1.0e-6f && wx < 1.0e-6f && wy < 1.0e-6f,
               "bus into bus: muting the second bus silences the first; soloing either brings the other and the tracks feeding them (worst "
               + torq::String (torq::jmax (wm, wx, wy), 9) + ")");

        const auto dry = play (chain, 0, length, length, nullptr);
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (chain.tracks[0].id, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (chain.tracks[2].id, std::make_unique<DelayPlugin> (500, 1.0f));
        effects.add (chain.tracks[3].id, std::make_unique<DelayPlugin> (64, 1.0f));
        check (same (play (chain, 0, length, 333, &effects), dry) && same (play (chain, 0, length, 2900, &effects), dry)
                   && same (play (chain, 2500, 4000, 256, &effects), slice (dry, 2500, 4000)),
               "bus into bus: with 300, 500 and 64 frames of latency on a track and both buses (564 along the chain), the mix lines up bit for bit, "
               "in 333- and 2900-frame blocks and after priming");

        // Loops of any length are refused; Z after Y is fine.
        auto e = chain;
        const auto& z = e.addBus();
        const auto zId = z.id, xId = e.tracks[2].id, yId = e.tracks[3].id;
        const auto twoLoop = ! SessionEdits::setTrackOutput (e, yId, xId);
        const auto toZ = SessionEdits::setTrackOutput (e, yId, zId);
        const auto threeLoop = ! SessionEdits::setTrackOutput (e, zId, xId);
        const auto viaTrack = ! SessionEdits::setTrackOutput (e, zId, e.tracks[0].id);
        auto removed = e;
        SessionEdits::removeTrack (removed, 3);   // Y
        check (twoLoop && toZ && threeLoop && viaTrack && e.outputBusOf (*e.findTrack (yId)) == e.findTrack (zId)
                   && removed.findTrack (xId)->outputBusId == 0,
               "bus into bus: loops of two and three buses refused, a chain of three allowed; deleting the bus played into sends the first to the mix");

        auto dir = torq::File::createTempFile ("buschain");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);
        auto noClips = chain;

        for (auto& t : noClips.tracks)
            t.clips.clear();

        const auto target = dir.getChildFile ("chain.tqsession");
        const auto saved = SessionFile::save (noClips, target).isEmpty();
        const auto reloaded = SessionFile::load (target, formats);
        const auto& lt = reloaded.state.tracks;
        const auto file = saved && lt.size() == 5 && lt[2].outputBusId == lt[3].id && lt[3].outputBusId == 0;
        dir.deleteRecursively();

        const auto xml = TrackTemplate::create (chain, chain.tracks[2].id, nullptr);
        auto other = s;
        const auto* made = other.findTrack (TrackTemplate::add (other, *xml).trackId);
        check (file && made != nullptr && made->isBus && made->outputBusId == other.tracks[3].id,
               "bus into bus: kept in session files, and a bus's template keeps its output by the bus's name");
    }

    // Session files keep buses and sends, pointing at the right bus.
    {
        auto dir = torq::File::createTempFile ("bus");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);

        auto noClips = s;
        for (auto& t : noClips.tracks)
            t.clips.clear();

        const auto target = dir.getChildFile ("bus.tqsession");
        const auto error = SessionFile::save (noClips, target);
        const auto loaded = SessionFile::load (target, formats);
        const auto& t = loaded.state.tracks;
        const auto ok = error.isEmpty() && t.size() == 4 && ! t[0].isBus && t[2].isBus && t[3].isBus && t[2].name == "Bus 1"
                        && t[0].sends.size() == 1 && t[0].sends[0].busId == t[2].id && ! t[0].sends[0].preFader
                        && t[1].sends.size() == 2 && t[1].sends[0].busId == t[2].id && t[1].sends[0].gainDb == -6.0f
                        && t[1].sends[0].preFader && t[1].sends[1].busId == t[3].id && t[2].pan == 0.3f;
        check (ok, "session file: buses and sends round-trip");
        dir.deleteRecursively();
    }

    // Interface outputs: B plays out of outputs 3/4 in place of the mix; its sends are as they were.
    {
        auto out = s;
        const auto bId = out.tracks[1].id, xId = out.tracks[2].id, yId = out.tracks[3].id;
        const auto routedOk = SessionEdits::setTrackDeviceOutput (out, bId, 2);
        const auto wide = playWide (out, 0, length, 512, nullptr);
        const auto bAlone = alone (s, 1, s.tracks[1].gainDb);

        // The mix: everything but B's own output.
        auto mixLessB = play (s, 0, length, 512, nullptr);
        add (mixLessB, bAlone, -1.0f, -1.0f);
        const auto wMix = worst (pairOf (wide, 0), mixLessB);
        const auto stereo = play (out, 0, length, 512, nullptr);
        check (routedOk && same (pairOf (wide, 4), bAlone) && wMix < 1.0e-6f && silentBut (wide, { 0, 1, 4, 5 }) && same (stereo, pairOf (wide, 0)),
               "interface outputs: a track set to outputs 3/4 plays there bit for bit as it would into the mix, and leaves the mix (worst "
               + torq::String (wMix, 9) + "), its sends as they were; a mixdown (two channels) is the mix alone");

        // Y plays out of 29/30 in place of the mix: there is what Y would add to the mix.
        auto both = out;
        SessionEdits::setTrackDeviceOutput (both, yId, 28);
        auto noY = out;
        noY.tracks[3].mute = true;
        auto yPart = play (out, 0, length, 512, nullptr);
        add (yPart, play (noY, 0, length, 512, nullptr), -1.0f, -1.0f);
        const auto wideBoth = playWide (both, 0, length, 333, nullptr);
        const auto wY = worst (pairOf (wideBoth, 30), yPart);
        const auto wNoY = worst (pairOf (wideBoth, 0), play (noY, 0, length, 512, nullptr));
        check (yPart.getMagnitude (0, length) > 0.01f && wY < 1.0e-6f && wNoY < 1.0e-6f && silentBut (wideBoth, { 0, 1, 4, 5, 30, 31 }),
               "interface outputs: a bus set to outputs 29/30 plays what it would add to the mix there, and the mix goes on without it (worst "
               + torq::String (torq::jmax (wY, wNoY), 9) + ")");

        // With plug-in latency on A (300), X (500) and Y (64), every output still lines up bit for bit.
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (out.tracks[0].id, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (xId, std::make_unique<DelayPlugin> (500, 1.0f));
        effects.add (yId, std::make_unique<DelayPlugin> (64, 1.0f));
        const auto latent = playWide (both, 0, length, 256, &effects);
        auto exact = true;

        for (int ch = 0; ch < latent.getNumChannels(); ++ch)
            exact = exact && std::memcmp (latent.getReadPointer (ch), wideBoth.getReadPointer (ch), sizeof (float) * (size_t) length) == 0;

        check (exact, "interface outputs: with 300, 500 and 64 frames of plug-in latency on the way, the mix and both pairs line up bit for bit");

        // Edits: the output is a bus, an interface pair or the mix, one at a time.
        auto e = out;
        auto& folder = e.addFolder();
        const auto folderId = folder.id;
        const auto refused = ! SessionEdits::setTrackDeviceOutput (e, bId, 2) && ! SessionEdits::setTrackDeviceOutput (e, bId, 31)
                             && ! SessionEdits::setTrackDeviceOutput (e, bId, -2) && ! SessionEdits::setTrackDeviceOutput (e, folderId, 0);
        const auto toBus = SessionEdits::setTrackOutput (e, bId, xId) && e.findTrack (bId)->deviceOutput == -1 && e.outputBusOf (*e.findTrack (bId)) != nullptr;
        const auto toPair = SessionEdits::setTrackDeviceOutput (e, bId, 30) && e.findTrack (bId)->outputBusId == 0 && e.findTrack (bId)->deviceOutput == 30;
        const auto toMix = SessionEdits::setTrackOutput (e, bId, 0) && e.findTrack (bId)->deviceOutput == -1 && ! SessionEdits::setTrackOutput (e, bId, 0);
        SessionEdits::setTrackDeviceOutput (e, bId, 4);
        const auto frozen = SessionEdits::frozenSource (e, bId);
        check (refused && toBus && toPair && toMix && frozen.tracks.size() == 1 && frozen.tracks[0].deviceOutput == -1
                   && AudioEngine::deviceOutputsOf (both).countNumberOfSetBits() == 4 && AudioEngine::deviceOutputsOf (both)[2]
                   && AudioEngine::deviceOutputsOf (both)[3] && AudioEngine::deviceOutputsOf (both)[28] && AudioEngine::deviceOutputsOf (both)[29],
               "interface outputs: set in place of a bus and back to the mix; refused for a folder, pairs past 31/32, or no change; "
               "a frozen track's source plays into the mix; the session names the outputs its tracks and buses use");

        // Session files and track templates keep it.
        auto dir = torq::File::createTempFile ("pairs");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);
        auto noClips = both;

        for (auto& t : noClips.tracks)
            t.clips.clear();

        const auto target = dir.getChildFile ("pairs.tqsession");
        const auto saved = SessionFile::save (noClips, target).isEmpty();
        const auto& lt = SessionFile::load (target, formats).state.tracks;
        const auto file = saved && lt.size() == 4 && lt[1].deviceOutput == 2 && lt[3].deviceOutput == 28 && lt[0].deviceOutput == -1
                          && lt[2].deviceOutput == -1 && lt[1].outputBusId == 0;
        dir.deleteRecursively();
        const auto xml = TrackTemplate::create (both, bId, nullptr);
        auto other = s;
        const auto* made = other.findTrack (TrackTemplate::add (other, *xml).trackId);
        check (file && made != nullptr && made->deviceOutput == 2 && made->outputBusId == 0,
               "interface outputs: kept in session files and track templates");

        // Bounce and stems: the track's own sound; the bounced track plays where its source did.
        const auto isolated = play (Bounce::isolate (out, bId), 0, length, 512, nullptr);
        auto landed = out;
        const auto newId = Bounce::land (landed, bId, torq::File(), noise (2, 100, 9), 0);
        auto toBusFirst = out;
        SessionEdits::setTrackOutput (toBusFirst, bId, yId);
        const auto newOnBus = Bounce::land (toBusFirst, bId, torq::File(), noise (2, 100, 9), 0);
        auto inFolder = both;
        auto& f = inFolder.addFolder();
        const auto fId = f.id;
        SessionEdits::setTrackFolder (inFolder, bId, fId);
        const auto folderStem = Bounce::isolateFolder (inFolder, fId);
        check (same (isolated, bAlone) && landed.findTrack (newId)->deviceOutput == 2 && toBusFirst.findTrack (newOnBus)->outputBusId == yId
                   && folderStem.findTrack (bId) != nullptr && folderStem.findTrack (bId)->deviceOutput == -1,
               "interface outputs: a track's bounce and stem are its own sound, bit for bit; the bounced track plays out of the source's pair "
               "(or into its bus); a folder stem takes in what plays out of a pair");
    }

    // The master track: always last, a bus nothing plays or sends into, never deleted, moved or put
    // in a folder; kept in the session file and through undo; a session without one gets one.
    {
        Session session;
        SessionState start;
        start.sampleRate = rate;
        start.addTrack();
        session.reset (start, {});
        const auto noneAtFirst = session.getState()->findMaster() == nullptr;
        auto first = *session.getState();
        first.addTrack();
        session.apply (std::move (first), "Add Track");

        // Given one after a step: every step has it, so undo keeps it, and it isn't a change to save.
        const auto masterId = session.ensureMaster();
        const auto* master = session.getState()->findMaster();
        session.undo();
        const auto keptByUndo = session.getState()->findMaster() != nullptr && session.getState()->findMaster()->id == masterId
                                && session.getState()->tracks.size() == 2 && ! session.isDirty();
        session.redo();
        const auto again = session.ensureMaster() == masterId && session.getState()->tracks.size() == 3;

        auto next = *session.getState();
        next.addBus();
        session.apply (std::move (next), "Add");
        const auto& tracks = session.getState()->tracks;
        const auto last = tracks.size() == 4 && tracks.back().isMaster && tracks.back().isBus && tracks.back().id == masterId
                          && tracks.back().name == "Master";

        auto edits = *session.getState();
        const auto trackId = edits.tracks[0].id, busId = edits.tracks[2].id;
        const auto masterIndex = (int) edits.tracks.size() - 1;
        auto& folder = edits.addFolder();
        const auto folderId = folder.id;
        const auto refused = ! SessionEdits::setTrackOutput (edits, trackId, masterId) && ! SessionEdits::setSend (edits, trackId, { masterId, 0.0f, false })
                             && ! SessionEdits::setTrackOutput (edits, masterId, busId) && ! SessionEdits::removeTrack (edits, masterIndex)
                             && ! SessionEdits::moveTrack (edits, masterIndex, 0) && ! SessionEdits::setTrackFolder (edits, masterId, folderId)
                             && SessionEdits::setSend (edits, trackId, { busId, 0.0f, false });
        check (noneAtFirst && master != nullptr && keptByUndo && again,
               "master track: a session without one is given one in every step, so undo keeps it, as no change to save; asked again, it is the same one");
        check (last && refused && edits.tracks[2].takesBusInput() && ! edits.findMaster()->takesBusInput(),
               "master track: named Master, it stays last as tracks and buses are added; nothing sends or plays into it, "
               "and it can't be deleted, moved, put in a folder or played into a bus");

        // Put first or soloed or panned, it is put back as it must be.
        auto wrong = *session.getState();
        std::rotate (wrong.tracks.begin(), wrong.tracks.end() - 1, wrong.tracks.end());
        wrong.tracks[0].solo = true;
        wrong.tracks[0].pan = 0.5f;
        wrong.tracks[1].outputBusId = masterId;
        session.apply (std::move (wrong), "Wrong");
        const auto& tidied = *session.getState();
        check (tidied.tracks.back().isMaster && ! tidied.tracks.back().solo && torq::exactlyEqual (tidied.tracks.back().pan, 0.0f)
                   && tidied.tracks[0].outputBusId == 0,
               "master track: a step that puts it elsewhere, solos or pans it, or plays into it is tidied: last, unsoloed, centred, nothing into it");

        // Its volume and envelope, saved and read back; and undone.
        auto set = *session.getState();
        set.tracks.back().gainDb = -4.5f;
        SessionEdits::setEnvelope (set, masterId, AutomationParameter::volume, { { { 100, 0.0f }, { 900, -12.0f } } });
        session.apply (std::move (set), "Master Volume");
        auto dir = torq::File::createTempFile ("master");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);
        const auto target = dir.getChildFile ("master.tqsession");
        const auto saved = SessionFile::save (*session.getState(), target).isEmpty();
        const auto loaded = SessionFile::load (target, formats);
        const auto* back = loaded.state.findMaster();
        dir.deleteRecursively();
        check (saved && back != nullptr && &loaded.state.tracks.back() == back && torq::exactlyEqual (back->gainDb, -4.5f)
                   && back->volumeEnvelope == session.getState()->findMaster()->volumeEnvelope
                   && std::count_if (loaded.state.tracks.begin(), loaded.state.tracks.end(), [] (auto& t) { return t.isMaster; }) == 1,
               "master track: its volume and envelope are kept in the session file, and it is read back as the one master, last");

        session.undo();
        check (session.getState()->findMaster() != nullptr && torq::exactlyEqual (session.getState()->findMaster()->gainDb, 0.0f),
               "master track: undo takes back its volume and keeps it");
    }

    // Acyclic bus-to-bus sends: post-fader, pre-fader, volume automation, topological ordering,
    // solo/mute, cycle rejection, latency compensation across block sizes, XML round-trip, and MixScenes.
    {
        // 1. Post-fader and pre-fader bus-to-bus sends (with Bus A pan, polarity, volume, and folder).
        SessionState bs;
        bs.sampleRate = rate;
        auto& t = bs.addTrack();
        addNoiseClip (bs, t, 2, 100, 17);
        auto& busA = bs.addBus();
        busA.gainDb = -6.0f;
        busA.pan = 0.35f;
        auto& busB = bs.addBus();
        busB.gainDb = -2.0f;
        busB.pan = -0.25f;
        auto& busC = bs.addBus();
        busC.gainDb = -3.0f;

        const auto tId = bs.tracks[0].id, aId = bs.tracks[1].id, bId = bs.tracks[2].id, cId = bs.tracks[3].id;
        const auto tDry = alone (bs, 0, 0.0f);

        // Route T exclusively into Bus A; Bus A sends post-fader (-4 dB) to Bus B and pre-fader (-5 dB) to Bus C.
        const auto r1 = SessionEdits::setTrackOutput (bs, tId, aId);
        const auto r2 = SessionEdits::setSend (bs, aId, { bId, -4.0f, false });
        const auto r3 = SessionEdits::setSend (bs, aId, { cId, -5.0f, true });

        const auto [al, ar] = SessionMixer::panGains (0.35f, 2);
        const auto [bl, br] = SessionMixer::panGains (-0.25f, 2);
        const auto gA = gain (-6.0f), gB = gain (-2.0f), gC = gain (-3.0f);
        const auto sAB = gain (-4.0f), sAC = gain (-5.0f);

        torq::AudioBuffer<float> expected (2, length);
        expected.clear();
        // Bus A direct to mix: tDry * panA * gA
        add (expected, tDry, al * gA, ar * gA);
        // Bus A post-fader send to Bus B -> mix: tDry * panA * gA * sAB * panB * gB
        add (expected, tDry, al * gA * sAB * bl * gB, ar * gA * sAB * br * gB);
        // Bus A pre-fader send to Bus C -> mix: tDry * panA * sAC * gC (no gA)
        add (expected, tDry, al * sAC * gC, ar * sAC * gC);

        const auto wDirect = worst (play (bs, 0, length, 512, nullptr), expected);

        // Reverse bus order in state.tracks ([T, C, B, A]): topological sort must yield the exact same mix.
        auto reversed = bs;
        std::swap (reversed.tracks[1], reversed.tracks[3]);
        const auto wReversed = worst (play (reversed, 0, length, 137, nullptr), expected);

        // Changing Bus A's gainDb must affect its direct output and post-fader send (Bus B),
        // while leaving its pre-fader send (Bus C) completely unchanged.
        auto quietA = bs;
        quietA.tracks[1].gainDb = -24.0f;
        const auto gAq = gain (-24.0f);
        torq::AudioBuffer<float> expectedQuiet (2, length);
        expectedQuiet.clear();
        add (expectedQuiet, tDry, al * gAq, ar * gAq);
        add (expectedQuiet, tDry, al * gAq * sAB * bl * gB, ar * gAq * sAB * br * gB);
        add (expectedQuiet, tDry, al * sAC * gC, ar * sAC * gC);
        const auto wQuiet = worst (play (quietA, 0, length, 256, nullptr), expectedQuiet);

        // Volume envelope on Bus A: pre-fader send to Bus C ignores envelope, post-fader send to Bus B follows it.
        auto envA = bs;
        Envelope volEnv;
        volEnv.points = { { 0, -12.0f }, { length, 0.0f } };
        SessionEdits::setEnvelope (envA, aId, AutomationParameter::volume, volEnv);
        torq::AudioBuffer<float> expectedEnv (2, length);
        expectedEnv.clear();

        for (int i = 0; i < length; ++i)
        {
            const auto eg = gain (volEnv.valueAt (i));
            const auto sl = tDry.getSample (0, i);
            const auto sr = tDry.getSample (1, i);
            expectedEnv.setSample (0, i, sl * (al * eg + al * eg * sAB * bl * gB + al * sAC * gC));
            expectedEnv.setSample (1, i, sr * (ar * eg + ar * eg * sAB * br * gB + ar * sAC * gC));
        }

        const auto wEnv = worst (play (envA, 0, length, 193, nullptr), expectedEnv);

        check (r1 && r2 && r3 && wDirect < 1.0e-6f && wReversed < 1.0e-6f && wQuiet < 1.0e-6f && wEnv < 1.0e-6f,
               "bus-to-bus sends: post-fader, pre-fader, topological bus order, and volume envelope match hand sums (worst "
                   + torq::String (torq::jmax (torq::jmax (wDirect, wReversed), torq::jmax (wQuiet, wEnv)), 9) + ")");

        // 2. Solo and mute through bus-to-bus sends.
        auto withOther = bs;
        auto& other = withOther.addTrack();
        addNoiseClip (withOther, other, 2, 500, 31);

        // Soloing Bus B brings Bus A and Track T (upstream via send), leaves Bus C and Other silent.
        auto soloB = withOther;
        soloB.tracks[2].solo = true;
        torq::AudioBuffer<float> expSoloB (2, length);
        expSoloB.clear();
        add (expSoloB, tDry, al * gA, ar * gA);
        add (expSoloB, tDry, al * gA * sAB * bl * gB, ar * gA * sAB * br * gB);
        const auto wSoloB = worst (play (soloB, 0, length, 256, nullptr), expSoloB);

        // Soloing Track T brings Bus A, Bus B, and Bus C (downstream via bus sends), leaves Other silent.
        auto soloT = withOther;
        soloT.tracks[0].solo = true;
        const auto wSoloT = worst (play (soloT, 0, length, 256, nullptr), expected);

        // Soloing Bus A brings Track T, Bus B, and Bus C, leaves Other silent.
        auto soloA = withOther;
        soloA.tracks[1].solo = true;
        const auto wSoloA = worst (play (soloA, 0, length, 256, nullptr), expected);

        // Muting Bus A silences Bus A, Bus B, and Bus C.
        auto muteA = bs;
        muteA.tracks[1].mute = true;
        const auto wMuteA = play (muteA, 0, length, 256, nullptr).getMagnitude (0, length);

        check (wSoloB < 1.0e-6f && wSoloT < 1.0e-6f && wSoloA < 1.0e-6f && wMuteA == 0.0f,
               "bus-to-bus sends: solo follows upstream and downstream bus sends; muting source bus silences sends (worst "
                   + torq::String (torq::jmax (wSoloB, torq::jmax (wSoloT, wSoloA)), 9) + ")");

        // 3. Cycle rejection (self, 2-bus, 3-bus, mixed send + output combinations) and duplicateTrack.
        {
            SessionState cyc;
            cyc.sampleRate = rate;
            const auto b1 = cyc.addBus().id;
            const auto b2 = cyc.addBus().id;
            const auto b3 = cyc.addBus().id;
            const auto masterId = cyc.addMaster().id;

            const auto selfRefused = ! SessionEdits::setSend (cyc, b1, { b1, 0.0f, false });
            const auto masterRefused = ! SessionEdits::setSend (cyc, b1, { masterId, 0.0f, false })
                                       && ! SessionEdits::setSend (cyc, masterId, { b1, 0.0f, false });
            const auto abSend = SessionEdits::setSend (cyc, b1, { b2, -3.0f, false });
            const auto baSendRefused = ! SessionEdits::setSend (cyc, b2, { b1, 0.0f, false });
            const auto baOutRefused = ! SessionEdits::setTrackOutput (cyc, b2, b1);

            // 3-bus cycle: b1 -send-> b2 -output-> b3, then b3 -> b1 refused via both send and output.
            const auto bcOut = SessionEdits::setTrackOutput (cyc, b2, b3);
            const auto caSendRefused = ! SessionEdits::setSend (cyc, b3, { b1, 0.0f, false });
            const auto caOutRefused = ! SessionEdits::setTrackOutput (cyc, b3, b1);

            // Also 3-bus pure send chain: b1 -send-> b2 -send-> b3, then b3 -> b1 refused.
            auto pureSend = cyc;
            SessionEdits::setTrackOutput (pureSend, b2, 0);
            const auto bcSend = SessionEdits::setSend (pureSend, b2, { b3, -2.0f, true });
            const auto pureCaSendRefused = ! SessionEdits::setSend (pureSend, b3, { b1, 0.0f, false });
            const auto pureCaOutRefused = ! SessionEdits::setTrackOutput (pureSend, b3, b1);

            // Duplicate bus keeps its sends cleanly.
            const auto dupId = SessionEdits::duplicateTrack (pureSend, 0);
            const auto* dup = pureSend.findTrack (dupId);
            const auto dupOk = dup != nullptr && dup->isBus && dup->sends.size() == 1 && dup->sends[0].busId == b2;

            check (selfRefused && masterRefused && abSend && baSendRefused && baOutRefused
                       && bcOut && caSendRefused && caOutRefused && bcSend && pureCaSendRefused && pureCaOutRefused && dupOk,
                   "bus-to-bus sends: self, 2-bus, 3-bus, and mixed output+send cycles rejected; master rejected; duplicateTrack preserves bus sends");
        }

        // 4. Latency compensation across block sizes 512, 64, and 37 (impulse alignment + bit-identical noise).
        {
            // Impulse test: single unit impulse at frame 1000 on Track T -> Bus A (120 frames) -> send -> Bus B (500 frames) -> Mix,
            // plus Bus A -> Mix directly and Track T -> Mix directly, plus Master (40 frames).
            SessionState imp;
            imp.sampleRate = rate;
            auto& track = imp.addTrack();
            torq::AudioBuffer<float> pulseBuf (2, 4000);
            pulseBuf.clear();
            pulseBuf.setSample (0, 1000, 1.0f);
            pulseBuf.setSample (1, 1000, 1.0f);
            SessionClip clip;
            clip.id = imp.nextId++;
            clip.audio = std::make_shared<const AudioSnapshot> (
                2, std::vector<AudioSnapshot::Segment> { { std::make_shared<const AudioBlock> (std::move (pulseBuf)), 0, 4000 } });
            clip.position = 0;
            clip.length = 4000;
            track.clips.push_back (clip);

            const auto trId = imp.tracks[0].id;
            const auto bAId = imp.addBus().id;
            const auto bBId = imp.addBus().id;
            const auto bCId = imp.addBus().id;
            const auto mId = imp.addMaster().id;

            // T -> Mix + T -send-> Bus A; Bus A -> Mix + Bus A -send(post)-> Bus B + Bus A -send(pre)-> Bus C; Bus B -send-> Bus C.
            SessionEdits::setSend (imp, trId, { bAId, 0.0f, false });
            SessionEdits::setSend (imp, bAId, { bBId, 0.0f, false });
            SessionEdits::setSend (imp, bAId, { bCId, 0.0f, true });
            SessionEdits::setSend (imp, bBId, { bCId, 0.0f, false });

            const auto dryImpulse = play (imp, 0, 4000, 4000, nullptr);
            // Total paths reaching mix at frame 1000: T(1) + A(1) + B(1) + A->C(1) + B->C(1) = 5.0!
            const auto dryPeakAt1000 = dryImpulse.getSample (0, 1000);

            TrackEffects impFx;
            impFx.prepare (rate);
            impFx.add (trId, std::make_unique<DelayPlugin> (90, 1.0f));
            impFx.add (bAId, std::make_unique<DelayPlugin> (120, 1.0f));
            impFx.add (bBId, std::make_unique<DelayPlugin> (500, 1.0f));
            impFx.add (bCId, std::make_unique<DelayPlugin> (75, 1.0f));
            impFx.add (mId, std::make_unique<DelayPlugin> (40, 1.0f));

            bool alignedAll = std::abs (dryPeakAt1000 - 5.0f) < 1.0e-5f;

            for (const int blockSize : { 512, 64, 37 })
            {
                const auto out = play (imp, 0, 4000, blockSize, &impFx);
                alignedAll = alignedAll && same (out, dryImpulse);
            }

            // Also test broadband noise with Bus A (120) -> Bus B (500) -> Bus C (75) and priming from 2500.
            auto latentBus = bs;
            const auto lmId = latentBus.addMaster().id;
            const auto lbA = latentBus.tracks[1].id, lbB = latentBus.tracks[2].id, lbC = latentBus.tracks[3].id;
            SessionEdits::setSend (latentBus, lbB, { lbC, -6.0f, false });
            const auto dryNoise = play (latentBus, 0, length, length, nullptr);

            TrackEffects noiseFx;
            noiseFx.prepare (rate);
            noiseFx.add (latentBus.tracks[0].id, std::make_unique<DelayPlugin> (300, 1.0f));
            noiseFx.add (lbA, std::make_unique<DelayPlugin> (120, 1.0f));
            noiseFx.add (lbB, std::make_unique<DelayPlugin> (500, 1.0f));
            noiseFx.add (lbC, std::make_unique<DelayPlugin> (75, 1.0f));
            noiseFx.add (lmId, std::make_unique<DelayPlugin> (40, 1.0f));

            const auto noise512 = same (play (latentBus, 0, length, 512, &noiseFx), dryNoise);
            const auto noise64 = same (play (latentBus, 0, length, 64, &noiseFx), dryNoise);
            const auto noise37 = same (play (latentBus, 0, length, 37, &noiseFx), dryNoise);
            const auto noisePrimed = same (play (latentBus, 2500, 4000, 64, &noiseFx), slice (dryNoise, 2500, 4000));

            check (alignedAll && noise512 && noise64 && noise37 && noisePrimed,
                   "bus-to-bus sends: impulse and noise mixes with cascaded latent buses (90/120/500/75/40 frames) align bit for bit at block sizes 512, 64, 37 and after priming");
        }

        // 5. SessionFile::save / SessionFile::load round-trip (including cycle rejection on load) and MixScene recall.
        {
            auto noClips = bs;
            for (auto& tr : noClips.tracks)
                tr.clips.clear();

            // Put buses in reverse order [T, C, B, A] so forward-index send resolution is exercised on load.
            std::swap (noClips.tracks[1], noClips.tracks[3]);
            const auto revA = noClips.tracks[3].id;
            const auto revB = noClips.tracks[2].id;
            const auto revC = noClips.tracks[1].id;

            // Store a MixScene before saving.
            const auto sceneId = SessionEdits::storeScene (noClips, "Bus Sends Scene");

            auto dir = torq::File::createTempFile ("bussends");
            dir.createDirectory();
            torq::AudioFormatManager formats;
            AudioFileIO::registerFormats (formats);
            const auto target = dir.getChildFile ("bussends.tqsession");
            const auto saved = SessionFile::save (noClips, target).isEmpty();
            const auto loaded = SessionFile::load (target, formats);
            const auto& lt = loaded.state.tracks;
            const auto fileOk = saved && loaded.error.isEmpty() && lt.size() == 4
                                && lt[3].isBus && lt[3].sends.size() == 2
                                && lt[3].sends[0].busId == lt[2].id && torq::exactlyEqual (lt[3].sends[0].gainDb, -4.0f) && ! lt[3].sends[0].preFader
                                && lt[3].sends[1].busId == lt[1].id && torq::exactlyEqual (lt[3].sends[1].gainDb, -5.0f) && lt[3].sends[1].preFader
                                && loaded.state.scenes.size() == 1;

            // Inject a cycle directly into the XML (Bus B index 2 sends back to Bus A index 3) and verify load breaks it cleanly.
            auto xml = torq::parseXML (target);
            bool cycleDroppedOnLoad = false;

            if (xml != nullptr)
            {
                int trackIdx = 0;

                for (auto* trackXml : xml->getChildWithTagNameIterator ("TRACK"))
                {
                    if (trackIdx == 2)
                    {
                        auto* badSend = trackXml->createNewChildElement ("SEND");
                        badSend->setAttribute ("bus", 3);
                        badSend->setAttribute ("gainDb", 0.0);
                        badSend->setAttribute ("preFader", false);
                    }

                    ++trackIdx;
                }

                const auto cyclicFile = dir.getChildFile ("cyclic.tqsession");
                xml->writeTo (cyclicFile);
                const auto cyclicLoaded = SessionFile::load (cyclicFile, formats);
                const auto& ct = cyclicLoaded.state.tracks;
                // Either Bus B -> Bus A was accepted first and Bus A -> Bus B dropped, or vice versa; never a cycle!
                const bool hasCycle = ct.size() == 4
                                      && cyclicLoaded.state.feeds (ct[2], ct[3].id)
                                      && cyclicLoaded.state.feeds (ct[3], ct[2].id);
                cycleDroppedOnLoad = cyclicLoaded.error.isEmpty() && ct.size() == 4 && ! hasCycle;
            }

            dir.deleteRecursively();

            // MixScene recall: mutate bus sends (even reverse them!) and recall the stored scene.
            auto recalled = noClips;
            SessionEdits::removeSend (recalled, revA, revB);
            SessionEdits::removeSend (recalled, revA, revC);
            SessionEdits::setSend (recalled, revB, { revA, -1.0f, false });   // reversed send before recall
            const auto recalledOk = SessionEdits::recallScene (recalled, sceneId);
            const auto* busAAfter = recalled.findTrack (revA);
            const auto* busBAfter = recalled.findTrack (revB);
            const auto sceneRestored = recalledOk && ! SessionEdits::recallScene (recalled, sceneId)
                                       && busAAfter != nullptr && busBAfter != nullptr
                                       && busBAfter->sends.empty()
                                       && busAAfter->sends.size() == 2
                                       && busAAfter->sends[0].busId == revB && ! busAAfter->sends[0].preFader
                                       && busAAfter->sends[1].busId == revC && busAAfter->sends[1].preFader;

            // If Bus B's outputBusId was later routed to Bus A (not stored by MixScene), recall must not form a cycle.
            auto rerouted = noClips;
            SessionEdits::removeSend (rerouted, revA, revB);
            SessionEdits::setTrackOutput (rerouted, revB, revA);
            SessionEdits::recallScene (rerouted, sceneId);
            const auto sceneAcyclic = ! rerouted.feeds (*rerouted.findTrack (revA), revB)
                                      && rerouted.findTrack (revA)->sends.size() == 1
                                      && rerouted.findTrack (revA)->sends[0].busId == revC;

            check (fileOk && cycleDroppedOnLoad && sceneRestored && sceneAcyclic,
                   "bus-to-bus sends: XML save/load round-trip preserves bus sends and drops cycles on load; MixScene recalls bus sends acyclically");
        }
    }
}
