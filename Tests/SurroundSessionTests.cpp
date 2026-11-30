// Mixes and gains are compared bit for bit where the arithmetic is the same.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/Bounce.h"
#include "../Source/MixerView.h"
#include "../Source/MultitrackView.h"
#include "../Source/OfflineRender.h"
#include "../Source/SessionMixer.h"
#include "../Source/Surround.h"
#include "../Source/SurroundPad.h"
#include "../Source/TrackTemplate.h"
#include "TestUtils.h"
#include "SurroundSessionTests.h"

namespace
{
    using TestUtils::check;

    constexpr double rate = 48000.0;
    constexpr int frames = 4000;

    AudioDocument::Snapshot noise (int channels, int length, int seed)
    {
        torq::Random r (seed);
        torq::AudioBuffer<float> b (channels, length);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < length; ++i)
                b.setSample (ch, i, r.nextFloat() * 0.5f - 0.25f);

        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (b)), 0, length } };
        return std::make_shared<const AudioSnapshot> (channels, std::move (segments));
    }

    SessionTrack& addClipTrack (SessionState& s, int channels, torq::int64 position, int seed)
    {
        auto& t = s.addTrack();
        SessionClip c;
        c.id = s.nextId++;
        c.audio = noise (channels, 3000, seed);
        c.position = position;
        c.length = c.audio->getNumFrames();
        c.fadeIn = 40;
        c.fadeOut = 200;
        t.clips.push_back (c);
        return t;
    }

    /** A stereo track, a mono one panned left, and a bus the stereo track sends to. */
    SessionState mixed()
    {
        SessionState s;
        s.sampleRate = rate;
        auto& a = addClipTrack (s, 2, 100, 21);
        a.gainDb = -1.5f;
        auto& b = addClipTrack (s, 1, 700, 22);
        b.pan = -0.4f;
        b.gainDb = -3.0f;
        auto& x = s.addBus();
        x.gainDb = -2.0f;
        x.pan = 0.2f;
        SessionEdits::setSend (s, s.tracks[0].id, { s.tracks[2].id, -6.0f, false });
        return s;
    }

    torq::AudioBuffer<float> render (const SessionState& s, int channels, int surroundChannel, int interfaceChannel = 2, int blockSize = 512,
                                     SessionMixer::Inserts* inserts = nullptr)
    {
        torq::AudioBuffer<float> out (channels, frames);
        SessionMixer::Buffers buffers;
        buffers.reserve (blockSize);
        buffers.surroundChannel = surroundChannel;
        buffers.interfaceChannel = interfaceChannel;

        if (inserts != nullptr)
            SessionMixer::prime (s, 0, buffers, *inserts);

        for (int p = 0; p < frames; p += blockSize)
            SessionMixer::render (s, p, out, p, torq::jmin (blockSize, frames - p), buffers, inserts);

        return out;
    }

    /** Effects on every track and bus that delay by `latency` frames (and halve, to show they ran),
        noting which tracks they processed and how many channels they were given. */
    struct Delays final : SessionMixer::Inserts
    {
        int latency = 64;
        std::set<torq::uint32> processed;
        std::map<torq::uint32, int> channels;
        std::map<torq::uint32, torq::AudioBuffer<float>> rings;
        std::map<torq::uint32, int> writes;

        std::set<torq::uint32> only;   // the tracks with these effects; all when empty

        bool isActive (torq::uint32 id) override                    { return only.empty() || only.count (id) != 0; }
        int getLatency (torq::uint32 id) override                   { return isActive (id) ? latency : 0; }
        int getLatencyBefore (torq::uint32, torq::uint32) override  { return -1; }

        void reset (torq::uint32 id) override
        {
            rings[id].setSize (8, latency);
            rings[id].clear();
            writes[id] = 0;
        }

        void process (const SessionTrack& t, torq::int64, torq::AudioBuffer<float>& b, int n, const std::vector<SessionMixer::KeyAudio>&) override
        {
            processed.insert (t.id);
            channels[t.id] = b.getNumChannels();
            auto& ring = rings[t.id];

            if (ring.getNumSamples() != latency)
                reset (t.id);

            auto& w = writes[t.id];

            for (int i = 0; i < n; ++i)
            {
                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                {
                    const auto in = b.getSample (ch, i);
                    b.setSample (ch, i, 0.5f * ring.getSample (ch, w));
                    ring.setSample (ch, w, in);
                }

                w = (w + 1) % latency;
            }
        }
    };

    /** A 5.1 clip of six different signals, with no fades. */
    SessionTrack& addFiveOneTrack (SessionState& s, int channels, torq::int64 position, int seed)
    {
        auto& t = addClipTrack (s, channels, position, seed);
        t.clips[0].fadeIn = t.clips[0].fadeOut = 0;
        t.fiveOne = true;
        return t;
    }

    /** A clip's audio placed at its position in a buffer of frames, each channel where a 5.1
        track plays it (mono to C), times gain, held back by delay. */
    torq::AudioBuffer<float> placed (const SessionClip& clip, float gain, int delay = 0)
    {
        torq::AudioBuffer<float> raw (clip.audio->getNumChannels(), (int) clip.length), out (6, frames);
        clip.audio->read (raw, 0, 0, raw.getNumSamples());
        out.clear();

        for (int ch = 0; ch < raw.getNumChannels() && ch < 6; ++ch)
            for (int i = 0; i < raw.getNumSamples() && (int) clip.position + delay + i < frames; ++i)
                out.setSample (raw.getNumChannels() == 1 ? 2 : ch, (int) clip.position + delay + i, raw.getSample (ch, i) * gain);

        return out;
    }

    bool same (const torq::AudioBuffer<float>& a, int chA, const torq::AudioBuffer<float>& b, int chB)
    {
        return a.getNumSamples() == b.getNumSamples()
            && std::memcmp (a.getReadPointer (chA), b.getReadPointer (chB), sizeof (float) * (size_t) a.getNumSamples()) == 0;
    }

    bool silent (const torq::AudioBuffer<float>& b, int ch)
    {
        return b.getMagnitude (ch, 0, b.getNumSamples()) == 0.0f;
    }

    float worst (const torq::AudioBuffer<float>& a, int chA, const torq::AudioBuffer<float>& b, int chB)
    {
        float most = 0.0f;

        for (int i = 0; i < a.getNumSamples(); ++i)
            most = torq::jmax (most, std::abs (a.getSample (chA, i) - b.getSample (chB, i)));

        return most;
    }

    void testGains()
    {
        using SessionMixer::surroundGains;
        const auto front = surroundGains ({});
        auto onlyLR = front[0][0] == 1.0f && front[1][1] == 1.0f;

        for (int ch = 0; ch < 6; ++ch)
            onlyLR = onlyLR && (ch == 0 || front[0][(size_t) ch] == 0.0f) && (ch == 1 || front[1][(size_t) ch] == 0.0f);

        check (onlyLR, "surround pan: by default a track's left goes to L and its right to R at exactly 1, nothing else");

        SurroundPan mono;
        mono.width = 0.0f;
        const auto centre = surroundGains (mono);
        auto onlyC = std::abs (centre[0][2] - 0.70710678f) < 1.0e-6f && centre[1][2] == centre[0][2];

        for (int ch = 0; ch < 6; ++ch)
            onlyC = onlyC && (ch == 2 || (centre[0][(size_t) ch] == 0.0f && centre[1][(size_t) ch] == 0.0f));

        check (onlyC, "surround pan: at width 0 in front both channels go to C alone, at 0.7071 each");

        // Constant power: each channel's gains, squared, add up to its width scaling squared.
        torq::Random r (5);
        auto power = true;
        float spreadLeast = 1.0f;

        for (int n = 0; n < 200; ++n)
        {
            SurroundPan p;
            p.x = r.nextFloat() * 2.0f - 1.0f;
            p.y = r.nextFloat() * 2.0f - 1.0f;
            p.width = r.nextFloat();
            const auto g = surroundGains (p);
            const auto scale = std::cos ((1.0 - p.width) * torq::MathConstants<double>::pi / 4.0);

            for (int side = 0; side < 2; ++side)
            {
                double sum = 0.0;

                for (const auto ch : { 0, 1, 2, 4, 5 })
                    sum += (double) g[(size_t) side][(size_t) ch] * g[(size_t) side][(size_t) ch];

                power = power && std::abs (sum - scale * scale) < 1.0e-5 && g[(size_t) side][3] == 0.0f;
            }
        }

        SurroundPan middle;
        middle.y = 0.0f;
        middle.width = 0.0f;
        const auto m = surroundGains (middle);

        for (const auto ch : { 0, 1, 2, 4, 5 })
            spreadLeast = torq::jmin (spreadLeast, m[0][(size_t) ch]);

        const auto even = std::abs (spreadLeast - 0.70710678f * std::sqrt (0.2f)) < 1.0e-6f
                          && std::abs (m[0][0] - m[0][4]) < 1.0e-7f && std::abs (m[0][2] - m[0][5]) < 1.0e-7f;
        check (power && even, "surround pan: the power is kept wherever the point is (200 random points), and in the middle "
                              "it spreads evenly over all five speakers");

        SurroundPan behind;
        behind.y = -1.0f;
        const auto b = surroundGains (behind);
        SurroundPan left;
        left.x = -1.0f;
        left.y = 0.0f;
        left.width = 0.0f;
        const auto l = surroundGains (left);
        check (b[0][0] == 0.0f && b[0][1] == 0.0f && b[0][2] == 0.0f && b[0][4] > b[0][5] && b[1][5] > b[1][4] && b[1][2] == 0.0f
                   && l[0][0] > 0.0f && l[0][4] > 0.0f && l[0][1] == 0.0f && l[0][5] == 0.0f && l[0][2] == 0.0f,
               "surround pan: behind, the left channel plays mostly from Ls and the right from Rs, none in front; "
               "at the left side, from L and Ls alone");

        SurroundPan withLfe;
        withLfe.lfeDb = 0.0f;
        SurroundPan quieter;
        quieter.lfeDb = -6.0f;
        check (surroundGains (withLfe)[0][3] == Surround::foldGain && surroundGains (withLfe)[1][3] == Surround::foldGain
                   && std::abs (surroundGains (quieter)[0][3] - torq::Decibels::decibelsToGain (-6.0f) * Surround::foldGain) < 1.0e-7f
                   && front[0][3] == 0.0f,
               "surround pan: the LFE takes each channel at 0.7071 times its share, and nothing when off");
    }

    void testMaster()
    {
        const auto stereo = mixed();
        auto fiveOne = stereo;
        fiveOne.surround = true;
        const auto two = render (stereo, 2, -1);
        const auto six = render (fiveOne, 6, 2, -1);

        check (same (six, 0, two, 0) && same (six, 1, two, 1) && silent (six, 2) && silent (six, 3) && silent (six, 4) && silent (six, 5)
                   && ! silent (six, 0),
               "5.1 master: with every pan as it starts, L and R are the stereo mix bit for bit and the rest silent");

        // Folded down (playing, no separate outputs): the master's own fold-down.
        auto placed = fiveOne;
        SessionEdits::setSurroundPan (placed, placed.tracks[0].id, { 0.3f, -0.6f, 0.7f, -6.0f });
        SessionEdits::setSurroundPan (placed, placed.tracks[1].id, { 0.0f, 1.0f, 0.0f, SurroundPan::lfeOff });
        SessionEdits::setSurroundPan (placed, placed.tracks[2].id, { -1.0f, -1.0f, 1.0f, SurroundPan::lfeOff });
        auto atLs = placed;   // the bus at Ls's direction (-110 degrees), width 0
        SessionEdits::setSurroundPan (atLs, atLs.tracks[2].id, { -1.0f, (float) (std::cos (torq::degreesToRadians (110.0)) / std::sin (torq::degreesToRadians (110.0))),
                                                                0.0f, SurroundPan::lfeOff });
        const auto master = render (placed, 6, 2, -1);
        torq::AudioBuffer<float> folded (2, frames);
        Surround::foldDown (master.getArrayOfReadPointers(), folded.getWritePointer (0), folded.getWritePointer (1), frames);
        const auto played = render (placed, 2, -1);
        check (same (played, 0, folded, 0) && same (played, 1, folded, 1) && ! silent (master, 3) && ! silent (master, 4) && ! silent (master, 5),
               "5.1 master: played folded down, it is the six channels folded as a 5.1 file is, bit for bit");

        // Separate outputs: L and R on the mix, C to Rs on the outputs after the pair.
        torq::AudioBuffer<float> wide = render (placed, 2 + SessionTrack::maxDeviceOutputs, 4);
        auto rest = true;

        for (int ch = 2; ch < wide.getNumChannels(); ++ch)
            if (ch < 4 || ch > 7)
                rest = rest && silent (wide, ch);

        check (same (wide, 0, master, 0) && same (wide, 1, master, 1) && same (wide, 4, master, 2) && same (wide, 5, master, 3)
                   && same (wide, 6, master, 4) && same (wide, 7, master, 5) && rest,
               "5.1 master: played to separate outputs, L and R go to the mix and C, LFE, Ls and Rs to the four channels given");

        // Blocks of any size give the same.
        check (same (render (placed, 6, 2, -1, 97), 2, master, 2) && same (render (placed, 6, 2, -1, 97), 5, master, 5),
               "5.1 master: the same in blocks of 97 frames as of 512");

        // The mono track alone at width 0: its sound in C, at the level a mono clip has.
        auto alone = placed;
        alone.tracks[0].mute = true;
        alone.tracks[2].mute = true;
        alone.tracks[1].pan = 0.0f;
        alone.tracks[1].gainDb = 0.0f;
        const auto c = render (alone, 6, 2, -1);
        torq::AudioBuffer<float> source (1, frames);
        source.clear();
        const auto& clip = alone.tracks[1].clips[0];
        torq::AudioBuffer<float> raw (1, (int) clip.length);
        clip.audio->read (raw, 0, 0, raw.getNumSamples());

        for (int i = 0; i < raw.getNumSamples(); ++i)
            source.setSample (0, (int) clip.position + i, raw.getSample (0, i) * FadeShapes::clipLevel (clip.fadeInShape, clip.fadeIn, clip.fadeOutShape,
                                                                                                         clip.fadeOut, i, clip.length));

        check (worst (c, 2, source, 0) < 1.0e-6f && silent (c, 0) && silent (c, 1) && silent (c, 4) && silent (c, 5) && silent (c, 3),
               "5.1 master: a mono track in front at width 0 plays from C alone, at its own level");

        // LFE: 0.7071 of both channels times the share.
        auto lfeOnly = alone;
        lfeOnly.tracks[1].surroundPan.lfeDb = -6.0f;
        const auto withLfe = render (lfeOnly, 6, 2, -1);
        torq::AudioBuffer<float> expected (1, frames);

        for (int i = 0; i < frames; ++i)
            expected.setSample (0, i, withLfe.getSample (2, i) * torq::Decibels::decibelsToGain (-6.0f));

        check (worst (withLfe, 3, expected, 0) < 1.0e-6f && same (withLfe, 2, c, 2),
               "5.1 master: the LFE share sends the track to the LFE too (here -6 dB under C), leaving the rest as it was");

        // A track playing out of an interface pair stays there, and out of the mixdown.
        auto paired = placed;
        SessionEdits::setTrackDeviceOutput (paired, paired.tracks[1].id, 10);
        const auto out = render (paired, 2 + SessionTrack::maxDeviceOutputs, 4);
        auto withoutB = placed;
        withoutB.tracks[1].mute = true;
        const auto mixdown = render (paired, 6, 2, -1);
        const auto noB = render (withoutB, 6, 2, -1);
        check (! silent (out, 12) && ! silent (out, 13) && same (mixdown, 2, noB, 2) && same (mixdown, 4, noB, 4),
               "5.1 master: a track playing out of an interface pair still does, and a mixdown leaves it out");

        // The bus places what plays into it.
        auto busOnly = atLs;
        busOnly.tracks[1].mute = true;
        SessionEdits::setTrackOutput (busOnly, busOnly.tracks[0].id, busOnly.tracks[2].id);
        busOnly.tracks[0].sends.clear();
        const auto viaBus = render (busOnly, 6, 2, -1);
        check (silent (viaBus, 0) && silent (viaBus, 1) && silent (viaBus, 2) && silent (viaBus, 3) && ! silent (viaBus, 4) && silent (viaBus, 5),
               "5.1 master: a bus is placed by its own surround pan (here at Ls, width 0: Ls alone), not by the tracks in it");

        // Through OfflineRender: the mixdown is six channels in file order.
        torq::AudioBuffer<float> offline;
        OfflineRender::mixSession (placed, { 0, frames }, offline, nullptr, nullptr);
        torq::AudioBuffer<float> offlineStereo;
        OfflineRender::mixSession (stereo, { 0, frames }, offlineStereo, nullptr, nullptr);
        check (offline.getNumChannels() == 6 && same (offline, 3, master, 3) && same (offline, 5, master, 5) && offlineStereo.getNumChannels() == 2,
               "5.1 master: a mixdown is six channels (L R C LFE Ls Rs); a stereo master's stays two");

        check (AudioEngine::deviceOutputsOf (placed, 4).countNumberOfSetBits() == 4 && AudioEngine::deviceOutputsOf (placed, 4)[4]
                   && AudioEngine::deviceOutputsOf (placed, 4)[7] && AudioEngine::deviceOutputsOf (placed).isZero()
                   && AudioEngine::deviceOutputsOf (stereo, 4).isZero(),
               "5.1 master: to separate outputs it uses the four outputs after the pair; folded down or in stereo, none");
    }

    void testEdits (AudioEngine& engine)
    {
        auto s = mixed();
        const auto id = s.tracks[0].id;
        const auto turned = SessionEdits::setSurround (s, true) && s.surround && ! SessionEdits::setSurround (s, true);
        const auto clamped = SessionEdits::setSurroundPan (s, id, { 3.0f, -2.0f, -1.0f, -80.0f })
                             && s.tracks[0].surroundPan == SurroundPan { 1.0f, -1.0f, 0.0f, SurroundPan::lfeOff }
                             && SessionEdits::setSurroundPan (s, id, { 0.0f, 0.0f, 2.0f, 40.0f })
                             && torq::exactlyEqual (s.tracks[0].surroundPan.width, 1.0f) && torq::exactlyEqual (s.tracks[0].surroundPan.lfeDb, SurroundPan::maxLfeDb)
                             && ! SessionEdits::setSurroundPan (s, id, { 0.0f, 0.0f, 1.0f, SurroundPan::maxLfeDb });
        auto& folder = s.addFolder();
        const auto folderRefused = ! SessionEdits::setSurroundPan (s, folder.id, { 0.5f, 0.5f, 1.0f, 0.0f }) && ! SessionEdits::setSurroundPan (s, 9999, {});
        check (turned && clamped && folderRefused,
               "5.1 master edits: turned on once, the pan kept in range (LFE under -60 dB is off), folders and missing tracks refused");

        // The session file.
        const torq::TemporaryFile temp (".tqsession");
        SessionEdits::setSurroundPan (s, s.tracks[2].id, { -0.25f, -0.5f, 0.5f, -12.0f });
        const auto error = SessionFile::save (s, temp.getFile(), nullptr);
        const auto text = temp.getFile().loadFileAsString();
        const auto loaded = SessionFile::load (temp.getFile(), engine.formatManager);
        const auto& lt = loaded.state.tracks;
        check (error.isEmpty() && loaded.state.surround && lt.size() == 4 && lt[0].surroundPan == s.tracks[0].surroundPan
                   && lt[2].surroundPan == s.tracks[2].surroundPan && lt[1].surroundPan.isDefault() && text.contains ("surround=\"1\"")
                   && text.contains ("lfeDb=\"-12") && text.contains ("surroundWidth=\"0.5")
                   && text.indexOf ("surroundX") >= 0 && text.indexOf (text.indexOf ("surroundX") + 1, "surroundX") >= 0
                   && text.indexOf (text.indexOf (text.indexOf ("surroundX") + 1, "surroundX") + 1, "surroundX") < 0,
               "5.1 master: the session file keeps the master and each pan (pans as they start are left out)");

        auto plain = mixed();
        const auto plainError = SessionFile::save (plain, temp.getFile(), nullptr);
        const auto plainText = temp.getFile().loadFileAsString();
        check (plainError.isEmpty() && ! plainText.contains ("surround") && ! SessionFile::load (temp.getFile(), engine.formatManager).state.surround,
               "5.1 master: a stereo session's file has nothing of it, and loads stereo");

        // Track templates carry the pan.
        const auto xml = TrackTemplate::create (s, s.tracks[2].id, nullptr);
        auto other = mixed();
        const auto added = TrackTemplate::add (other, *xml);
        check (xml != nullptr && other.findTrack (added.trackId) != nullptr && other.findTrack (added.trackId)->surroundPan == s.tracks[2].surroundPan,
               "5.1 master: a track template keeps the surround pan");

        // Freezing and bouncing render the track's own stereo sound; the bounce's track takes the pan.
        const auto frozen = SessionEdits::frozenSource (s, id);
        const auto alone = Bounce::isolate (s, id);
        const auto landedId = Bounce::land (s, id, torq::File(), noise (2, 100, 3), 0);
        check (! frozen.surround && alone.surround && s.findTrack (landedId) != nullptr && s.findTrack (landedId)->surroundPan == s.findTrack (id)->surroundPan,
               "5.1 master: freezing renders the track in stereo, a stem stays 5.1, and a bounce's new track has the source's surround pan");
    }

    void testMixerStrips (AudioEngine& engine)
    {
        engine.session.reset (mixed(), {});
        MixerView mixer (engine);
        mixer.setSize (MixerView::stripWidth * 6, 500);
        const auto id = engine.session.getState()->tracks[0].id;
        auto* pad = mixer.findSurroundPad (id);
        const auto hidden = pad != nullptr && ! pad->isVisible() && ! mixer.findLfe (id)->isVisible();

        auto next = *engine.session.getState();
        SessionEdits::setSurround (next, true);
        engine.session.apply (std::move (next), "5.1 Master");
        TestUtils::runUntil ([&] { return pad->isVisible(); }, 2000);
        check (hidden && pad->isVisible() && mixer.findSurroundWidth (id)->isVisible() && mixer.findLfe (id)->isVisible()
                   && pad->getHeight() > 20 && mixer.findSurroundPad (0) == nullptr,
               "mixer: the surround pad, width and LFE show on each strip once the master is 5.1");

        // At the Multitrack workspace's mixer height (210) the strips widen and the pad sits beside a
        // full-height fader; sliders at 0 show their text.
        const auto shown = [] (torq::Slider& slider)
        {
            for (auto* c : slider.getChildren())
                if (auto* label = dynamic_cast<torq::Label*> (c))
                    return label->getText();

            return torq::String();
        };

        mixer.setSize (MixerView::surroundStripWidth * 6, 210);
        const auto shortFader = mixer.findFader (id)->getHeight();
        const auto shortPad = pad->getHeight();
        const auto stripWide = pad->getParentComponent()->getWidth();
        const auto beside = pad->getRight() <= mixer.findFader (id)->getX() && ! pad->getBounds().intersects (mixer.findSurroundWidth (id)->getBounds());
        mixer.setSize (MixerView::surroundStripWidth * 6, 500);
        mixer.findSurroundWidth (id)->setValue (0.0, torq::sendNotificationSync);
        const auto widthText = shown (*mixer.findSurroundWidth (id));
        mixer.findSurroundWidth (id)->setValue (100.0, torq::sendNotificationSync);
        engine.session.undo();
        check (shortFader >= 80 && shortPad >= 56 && stripWide == MixerView::surroundStripWidth && beside
                   && pad->getHeight() == pad->getWidth() && pad->getWidth() >= shortPad
                   && shown (*mixer.findPan (id)) == "C" && shown (*mixer.findLfe (id)) == "LFE off" && widthText == "W 0%",
               "mixer: in a 5.1 master the strips widen to " + torq::String (MixerView::surroundStripWidth) + ", and at the Multitrack workspace's "
                   "mixer height (210) the surround pad (" + torq::String (shortPad) + " pixels) sits beside the fader (" + torq::String (shortFader)
                   + " high); the pan, width and LFE show their text at 0 and off");

        // A click then a drag on the pad: one undo step, the point where the mouse is, inside the room.
        const auto square = pad->getSquare();
        const auto there = SurroundPad::fromPad (SurroundPad::toPad (-0.5f, -0.5f, square), square);
        pad->onChange ({ 0.2f, 0.2f, 1.0f, SurroundPan::lfeOff }, false);
        pad->onChange ({ there.x, there.y, 1.0f, SurroundPan::lfeOff }, true);
        const auto p = engine.session.getState()->tracks[0].surroundPan;
        const auto described = engine.session.getUndoDescription();
        engine.session.undo();
        const auto back = engine.session.getState()->tracks[0].surroundPan.isDefault() && engine.session.getState()->surround;
        engine.session.redo();
        check (described == "Surround Pan" && std::abs (p.x + 0.5f) < 1.0e-5f && std::abs (p.y + 0.5f) < 1.0e-5f && back
                   && engine.session.getState()->tracks[0].surroundPan == p
                   && SurroundPad::fromPad ({ -1000.0f, -1000.0f }, square) == torq::Point<float> (-1.0f, 1.0f),
               "mixer: a click and drag on the pad move the point as one undo step, kept inside the room");

        mixer.findSurroundWidth (id)->setValue (25.0, torq::sendNotificationSync);
        mixer.findLfe (id)->setValue (-3.0, torq::sendNotificationSync);
        const auto set = torq::exactlyEqual (engine.session.getState()->tracks[0].surroundPan.width, 0.25f)
                         && torq::exactlyEqual (engine.session.getState()->tracks[0].surroundPan.lfeDb, -3.0f)
                         && engine.session.getUndoDescription() == "LFE Level";
        mixer.findLfe (id)->setValue (-61.0, torq::sendNotificationSync);
        check (set && torq::exactlyEqual (engine.session.getState()->tracks[0].surroundPan.lfeDb, SurroundPan::lfeOff)
                   && mixer.findLfe (id)->getTextFromValue (-61.0) == "LFE off",
               "mixer: the width and LFE sliders set the track's, the far left turning the LFE off");

        engine.session.undo();
        check (torq::exactlyEqual (engine.session.getState()->tracks[0].surroundPan.width, 0.25f)
                   && engine.session.getState()->tracks[0].surroundPan.lfeDb <= SurroundPan::lfeOff,
               "mixer: the LFE's changes undo, the width staying as set");
    }
}

namespace
{
    void testFiveOneTracks (AudioEngine& engine)
    {
        SessionState s;
        s.sampleRate = rate;
        s.surround = true;
        auto& t = addFiveOneTrack (s, 6, 300, 31);
        const auto id = t.id;
        const auto master = render (s, 6, 2, -1);
        const auto expected = placed (s.tracks[0].clips[0], 1.0f);
        auto exact = true;

        for (int ch = 0; ch < 6; ++ch)
            exact = exact && same (master, ch, expected, ch);

        check (exact, "5.1 track: a 5.1 clip plays its six channels to the master's six, bit for bit");

        auto mono = s;
        mono.tracks.clear();
        addFiveOneTrack (mono, 1, 300, 32);
        auto stereo = s;
        stereo.tracks.clear();
        addFiveOneTrack (stereo, 2, 300, 33);
        const auto m = render (mono, 6, 2, -1), st = render (stereo, 6, 2, -1);
        const auto me = placed (mono.tracks[0].clips[0], 1.0f), se = placed (stereo.tracks[0].clips[0], 1.0f);
        check (same (m, 2, me, 2) && silent (m, 0) && silent (m, 1) && silent (m, 3) && silent (m, 4) && silent (m, 5)
                   && same (st, 0, se, 0) && same (st, 1, se, 1) && silent (st, 2) && silent (st, 4),
               "5.1 track: a mono clip plays from C and a stereo one from L and R");

        // Volume (setting and envelope) and polarity act on all six; pan, surround pan and effects not at all.
        auto quieter = s;
        quieter.tracks[0].gainDb = -6.0f;
        quieter.tracks[0].invertPolarity = true;
        quieter.tracks[0].pan = 1.0f;
        quieter.tracks[0].surroundPan = { -1.0f, -1.0f, 0.0f, 0.0f };
        auto enveloped = quieter;
        enveloped.tracks[0].gainDb = 0.0f;
        enveloped.tracks[0].volumeEnvelope.points = { { 0, -6.0f }, { (torq::int64) frames, -6.0f } };
        const auto q = render (quieter, 6, 2, -1), e = render (enveloped, 6, 2, -1);
        const auto g = -torq::Decibels::decibelsToGain (-6.0f);
        const auto scaled = placed (s.tracks[0].clips[0], g);
        auto volumes = true;

        for (int ch = 0; ch < 6; ++ch)
            volumes = volumes && worst (q, ch, scaled, ch) < 1.0e-7f && worst (e, ch, scaled, ch) < 1.0e-6f;

        check (volumes, "5.1 track: its volume, a volume envelope and its polarity act on all six channels; its pan and surround pan do nothing");

        // Its effects get all six channels, read ahead by their latency so the track stays in time.
        Delays fx;
        fx.latency = 37;
        const auto withFx = render (s, 6, 2, -1, 97, &fx);
        auto halved = true;

        for (int ch = 0; ch < 6; ++ch)
            for (int i = 0; i < frames; ++i)
                halved = halved && withFx.getSample (ch, i) == 0.5f * master.getSample (ch, i);

        check (halved && fx.processed.count (id) == 1 && fx.channels[id] == 6,
               "5.1 track: its effects are given all six channels, and with 37 frames of latency the six come out in time "
               "(bit for bit what the effect makes of them, in blocks of 97)");

        // Into a bus with effects of 64 frames' latency: the bus gets the fold-down, and the track (read
        // 64 frames ahead) has its six channels to the master held back to line up with the bus's output.
        auto routed = s;
        auto& bus = routed.addBus();
        const auto busId = bus.id;
        SessionEdits::setSend (routed, id, { busId, 0.0f, false });
        Delays busFx;
        busFx.only = { busId };
        const auto r = render (routed, 6, 2, -1, 97, &busFx);
        torq::AudioBuffer<float> folded (2, frames);
        Surround::foldDown (expected.getArrayOfReadPointers(), folded.getWritePointer (0), folded.getWritePointer (1), frames);
        const auto& heldBack = expected;
        torq::AudioBuffer<float> busOut (2, frames);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < frames; ++i)
                busOut.setSample (ch, i, 0.5f * folded.getSample (ch, i));   // its effect halves it, in time

        torq::AudioBuffer<float> lr (2, frames);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < frames; ++i)
                lr.setSample (ch, i, heldBack.getSample (ch, i) + busOut.getSample (ch, i));

        check (worst (r, 0, lr, 0) < 1.0e-6f && worst (r, 1, lr, 1) < 1.0e-6f && same (r, 2, heldBack, 2) && same (r, 3, heldBack, 3)
                   && same (r, 4, heldBack, 4) && same (r, 5, heldBack, 5) && busFx.processed.count (busId) == 1 && busFx.processed.count (id) == 0,
               "5.1 track: a send carries its fold-down into a bus, and its six channels line up with the bus's output through "
               "its 64 frames of effects (in blocks of 97)");

        // In a stereo master, and into a bus in place of the master: folded down.
        auto plain = s;
        plain.surround = false;
        const auto two = render (plain, 2, -1);
        auto toBus = routed;
        toBus.tracks[0].sends.clear();
        SessionEdits::setTrackOutput (toBus, id, busId);
        const auto viaBus = render (toBus, 6, 2, -1);
        check (same (two, 0, folded, 0) && same (two, 1, folded, 1) && same (viaBus, 0, folded, 0) && same (viaBus, 1, folded, 1) && silent (viaBus, 2)
                   && silent (viaBus, 3) && silent (viaBus, 4) && silent (viaBus, 5),
               "5.1 track: in a stereo master, or playing into a bus, it is folded down to stereo, bit for bit");

        // Import, edits, the file, templates, freezing and bouncing.
        auto fresh = s;
        fresh.tracks.clear();
        const auto wideClip = SessionEdits::addClip (fresh, 99, torq::File(), noise (6, 100, 1), 0);
        const auto stereoClip = SessionEdits::addClip (fresh, 99, torq::File(), noise (2, 100, 2), 0);
        auto stereoMaster = fresh;
        stereoMaster.surround = false;
        stereoMaster.tracks.clear();
        SessionEdits::addClip (stereoMaster, 99, torq::File(), noise (6, 100, 3), 0);
        check (fresh.tracks.size() == 2 && fresh.tracks[0].fiveOne && ! fresh.tracks[1].fiveOne && wideClip != stereoClip && ! stereoMaster.tracks[0].fiveOne,
               "5.1 track: six-channel audio brought onto a new track in a 5.1 master makes it a 5.1 track; stereo audio, or a stereo master, doesn't");

        auto edits = s;
        const auto newBusId = edits.addBus().id;   // ids, not references: the next addition moves the tracks
        const auto newFolderId = edits.addFolder().id;
        const auto refused = ! SessionEdits::setTrackFiveOne (edits, newBusId, true) && ! SessionEdits::setTrackFiveOne (edits, newFolderId, true)
                             && ! SessionEdits::setTrackFiveOne (edits, id, true)
                             && SessionEdits::setTrackFiveOne (edits, id, false) && ! edits.tracks[0].fiveOne;
        auto frozen = s;
        frozen.tracks[0].fiveOne = false;
        SessionEdits::freezeTrack (frozen, id, torq::File(), noise (2, 10, 5));
        check (refused && ! SessionEdits::setTrackFiveOne (frozen, id, true),
               "5.1 track edits: buses, folders and frozen tracks can't be 5.1 tracks");

        const torq::TemporaryFile temp (".tqsession");
        SessionFile::save (s, temp.getFile(), nullptr);
        const auto loaded = SessionFile::load (temp.getFile(), engine.formatManager);
        const auto xml = TrackTemplate::create (s, id, nullptr);
        auto other = mixed();
        const auto added = TrackTemplate::add (other, *xml);
        auto bounced = s;
        const auto landed = Bounce::land (bounced, id, torq::File(), noise (6, 100, 6), 0);
        const auto landedStereo = Bounce::land (bounced, id, torq::File(), noise (2, 100, 7), 0);
        check (loaded.state.tracks.size() == 1 && loaded.state.tracks[0].fiveOne && temp.getFile().loadFileAsString().contains ("fiveOne=\"1\"")
                   && other.findTrack (added.trackId)->fiveOne && bounced.findTrack (landed)->fiveOne && ! bounced.findTrack (landedStereo)->fiveOne,
               "5.1 track: the session file and track templates keep it, and a six-channel bounce lands on a 5.1 track");
    }

    void testFiveOneControls (AudioEngine& engine)
    {
        SessionState s;
        s.sampleRate = rate;
        s.surround = true;
        addFiveOneTrack (s, 6, 0, 41).fiveOne = false;
        addClipTrack (s, 2, 0, 42);
        engine.session.reset (s, {});
        const auto id = engine.session.getState()->tracks[0].id, otherId = engine.session.getState()->tracks[1].id;
        MultitrackView view (engine);
        MixerView mixer (engine);
        mixer.setSize (MixerView::surroundStripWidth * 4, 500);
        const auto padBefore = mixer.findSurroundPad (id)->isVisible();
        view.setTrackFiveOne (id, true);
        const auto described = engine.session.getUndoDescription();
        TestUtils::runUntil ([&] { return ! mixer.findSurroundPad (id)->isVisible(); }, 2000);
        check (padBefore && engine.session.getState()->tracks[0].fiveOne && described == "5.1 Track" && ! mixer.findSurroundPad (id)->isVisible()
                   && ! mixer.findPan (id)->isEnabled() && mixer.findSurroundPad (otherId)->isVisible() && mixer.findPan (otherId)->isEnabled(),
               "5.1 track: made one from the track's menu as an undo step, its mixer strip drops the pan and surround controls");

        engine.session.undo();
        check (! engine.session.getState()->tracks[0].fiveOne, "5.1 track: undone, it is a stereo track again");
    }
}

namespace
{
    /** One stereo track with no fades or level, at frame 0, in a 5.1 master. */
    SessionState surroundTrack (int seed)
    {
        SessionState s;
        s.sampleRate = rate;
        s.surround = true;
        auto& t = addClipTrack (s, 2, 0, seed);
        t.clips[0].fadeIn = t.clips[0].fadeOut = 0;
        return s;
    }

    /** What the mixer should give: each frame's input times gains a straight line between those
        at the 32-frame points on either side, worked out by surroundGains. */
    torq::AudioBuffer<float> expectedPanned (const SessionTrack& t, const torq::AudioBuffer<float>& in)
    {
        torq::AudioBuffer<float> out (6, in.getNumSamples());
        out.clear();

        for (int i = 0; i < in.getNumSamples(); ++i)
        {
            const auto from = (torq::int64) (i / 32) * 32;
            const auto a = SessionMixer::surroundGains (t.surroundPanAt (from)), b = SessionMixer::surroundGains (t.surroundPanAt (from + 32));
            const auto f = (float) (i - from) / 32.0f;

            for (int ch = 0; ch < 6; ++ch)
                for (int side = 0; side < 2; ++side)
                {
                    const auto ga = a[(size_t) side][(size_t) ch], gb = b[(size_t) side][(size_t) ch];
                    out.setSample (ch, i, out.getSample (ch, i) + in.getSample (side, i) * (ga + (gb - ga) * f));
                }
        }

        return out;
    }

    void testSurroundAutomation (AudioEngine& engine)
    {
        // A sweep from the left of the room to the right, front to back, narrowing, with the LFE
        // coming in: what plays follows the envelopes, whatever the block size.
        auto s = surroundTrack (51);
        const auto id = s.tracks[0].id;
        SessionEdits::setEnvelope (s, id, AutomationParameter::surroundX, Envelope { { { 0, -1.0f }, { 3000, 1.0f } } });
        SessionEdits::setEnvelope (s, id, AutomationParameter::surroundY, Envelope { { { 0, 1.0f }, { 3000, -1.0f } } });
        SessionEdits::setEnvelope (s, id, AutomationParameter::surroundWidth, Envelope { { { 0, 1.0f }, { 3000, 0.0f } } });
        SessionEdits::setEnvelope (s, id, AutomationParameter::lfe, Envelope { { { 0, -60.0f }, { 1500, -60.0f }, { 3000, 0.0f } } });
        const auto big = render (s, 6, 2, -1, 512), small = render (s, 6, 2, -1, 97);
        torq::AudioBuffer<float> in (2, frames);
        in.clear();
        s.tracks[0].clips[0].audio->read (in, 0, 0, 3000);
        const auto expected = expectedPanned (s.tracks[0], in);
        auto blocks = true, follows = true;

        for (int ch = 0; ch < 6; ++ch)
        {
            blocks = blocks && same (big, ch, small, ch);
            follows = follows && worst (big, ch, expected, ch) < 1.0e-6f;
        }

        const auto energy = [&] (int ch, int from, int to)
        {
            return big.getRMSLevel (ch, from, to - from);
        };

        check (blocks && follows, "surround automation: the pan follows its envelopes (gains in a straight line between points 32 frames "
                                  "apart, within 1e-6), the same in blocks of 97 and 512, bit for bit");
        check (energy (0, 0, 300) > 4.0f * energy (1, 0, 300) && energy (5, 2700, 3000) > 2.0f * energy (4, 2700, 3000)
                   && energy (3, 0, 1440) == 0.0f && energy (3, 2700, 3000) > 0.0f,
               "surround automation: the sweep starts in front on the left, ends behind on the right, and the LFE comes in after half way");

        // An envelope holding the setting's value plays as the setting does; with no surround pan at
        // all the master is the track's stereo, bit for bit.
        auto held = surroundTrack (52);
        held.tracks[0].surroundPan = { 0.3f, -0.2f, 0.6f, -6.0f };
        auto setting = held;
        SessionEdits::setEnvelope (held, held.tracks[0].id, AutomationParameter::surroundX, Envelope { { { 0, 0.3f } } });
        const auto h = render (held, 6, 2, -1), st = render (setting, 6, 2, -1);
        auto steady = true;

        for (int ch = 0; ch < 6; ++ch)
            steady = steady && worst (h, ch, st, ch) < 1.0e-6f;

        check (steady, "surround automation: an envelope holding the setting's value plays as the setting does (within 1e-6)");

        // A bus's surround pan follows its envelopes too.
        auto routed = surroundTrack (53);
        auto& bus = routed.addBus();
        const auto busId = bus.id;
        SessionEdits::setTrackOutput (routed, routed.tracks[0].id, busId);
        SessionEdits::setEnvelope (routed, busId, AutomationParameter::surroundX, Envelope { { { 0, -1.0f }, { 3000, 1.0f } } });
        auto direct = surroundTrack (53);
        direct.tracks[0].surroundEnvelopes = routed.findTrack (busId)->surroundEnvelopes;
        const auto viaBus = render (routed, 6, 2, -1, 97), viaTrack = render (direct, 6, 2, -1, 97);
        auto busFollows = true;

        for (int ch = 0; ch < 6; ++ch)
            busFollows = busFollows && worst (viaBus, ch, viaTrack, ch) < 1.0e-6f;

        check (busFollows, "surround automation: a bus's surround pan follows its envelopes as a track's does");

        // A stereo master and a 5.1 track pay it no attention.
        auto plain = s;
        plain.surround = false;
        auto unpanned = surroundTrack (51);
        unpanned.surround = false;
        auto five = surroundTrack (54);
        five.tracks[0].fiveOne = true;
        auto fiveAutomated = five;
        fiveAutomated.tracks[0].surroundEnvelopes = s.tracks[0].surroundEnvelopes;
        const auto p1 = render (plain, 2, -1), p2 = render (unpanned, 2, -1), f1 = render (five, 6, 2, -1), f2 = render (fiveAutomated, 6, 2, -1);
        auto ignored = same (p1, 0, p2, 0) && same (p1, 1, p2, 1);

        for (int ch = 0; ch < 6; ++ch)
            ignored = ignored && same (f1, ch, f2, ch);

        check (ignored, "surround automation: a stereo master and a 5.1 track play as without it, bit for bit");

        // The edits: values kept in range, folders refused, time edits move the points with the rest.
        auto edits = surroundTrack (55);
        const auto tid = edits.tracks[0].id;
        auto& folder = edits.addFolder();
        const auto folderId = folder.id;
        SessionEdits::setEnvelope (edits, tid, AutomationParameter::surroundWidth, Envelope { { { 0, 2.0f }, { 100, -1.0f } } });
        SessionEdits::setEnvelope (edits, tid, AutomationParameter::lfe, Envelope { { { 0, -90.0f }, { 100, 40.0f } } });
        const auto& w = edits.tracks[0].surroundEnvelopes[2].points;
        const auto& l = edits.tracks[0].surroundEnvelopes[3].points;
        const auto clipped = w[0].value == 1.0f && w[1].value == 0.0f && l[0].value == -60.0f && l[1].value == SurroundPan::maxLfeDb
                             && edits.tracks[0].surroundPanAt (0).lfeDb == SurroundPan::lfeOff;
        const auto refused = ! SessionEdits::setEnvelope (edits, folderId, AutomationParameter::surroundX, Envelope { { { 0, 0.5f } } });
        SessionEdits::setEnvelope (edits, tid, AutomationParameter::surroundX, Envelope { { { 1000, -1.0f }, { 2000, 1.0f } } });
        auto shifted = edits;
        SessionEdits::insertTime (shifted, 500, 250);
        const auto copied = SessionEdits::copyTime (edits, 1000, 2000);
        auto pasted = edits;
        SessionEdits::pasteTime (pasted, copied, 3000);
        const auto& moved = shifted.tracks[0].surroundEnvelopes[0].points;
        check (clipped && refused && moved.size() == 2 && moved[0].frame == 1250 && moved[1].frame == 2250
                   && std::abs (pasted.tracks[0].surroundPanAt (3500).x) < 1.0e-6f && pasted.tracks[0].surroundPanAt (1500).x == 0.0f
                   && pasted.tracks[0].surroundPanAt (4000).x == 1.0f,
               "surround automation edits: values are kept in range (width 0 to 1, LFE -60 to +10 dB, off at -60), folders have none, "
               "and inserting, copying and pasting time carry the points");

        const torq::TemporaryFile temp (".tqsession");
        SessionFile::save (s, temp.getFile(), nullptr);
        const auto loaded = SessionFile::load (temp.getFile(), engine.formatManager);
        check (loaded.state.tracks.size() == 1 && loaded.state.tracks[0].surroundEnvelopes == s.tracks[0].surroundEnvelopes,
               "surround automation: the session file keeps its four envelopes");

        // The mixer strip: an automated part shows its value at the play position and can't be set.
        engine.session.reset (s, {});
        MixerView mixer (engine);
        mixer.setSize (MixerView::surroundStripWidth * 3, 500);
        const auto* pad = mixer.findSurroundPad (id);
        const auto shown = s.tracks[0].surroundPanAt (0);
        check (pad != nullptr && ! pad->isEnabled() && ! mixer.findSurroundWidth (id)->isEnabled() && ! mixer.findLfe (id)->isEnabled()
                   && pad->getPan().x == shown.x && pad->getPan().y == shown.y && mixer.findSurroundWidth (id)->getValue() == 100.0
                   && mixer.findLfe (id)->getValue() == -61.0,
               "surround automation: the mixer strip shows each automated part's value at the play position, and it can't be set there");

        auto cleared = s;
        SessionEdits::setEnvelope (cleared, id, AutomationParameter::surroundX, {});
        SessionEdits::setEnvelope (cleared, id, AutomationParameter::surroundY, {});
        engine.session.apply (cleared, "Clear Surround Envelope");
        TestUtils::runUntil ([&] { return mixer.findSurroundPad (id)->isEnabled(); }, 2000);
        check (mixer.findSurroundPad (id)->isEnabled() && ! mixer.findSurroundWidth (id)->isEnabled(),
               "surround automation: with its point's envelopes cleared, the pad can be dragged again (the width still follows its own)");
    }
}

namespace
{
    void testMasterMeter (AudioEngine& engine)
    {
        // The mixer measures a 5.1 master's six channels as mixed, for each reader on its own.
        SessionState s;
        s.sampleRate = rate;
        s.surround = true;
        addFiveOneTrack (s, 6, 300, 61);
        auto& panned = addClipTrack (s, 2, 0, 62);
        panned.surroundPan = { -0.8f, -0.9f, 0.4f, -6.0f };
        torq::AudioBuffer<float> out (6, frames);
        out.clear();
        SessionMixer::Buffers buffers;
        buffers.reserve (512);
        buffers.surroundChannel = 2;
        buffers.interfaceChannel = -1;
        SessionMixer::Levels levels;
        buffers.levels = &levels;

        for (int p = 0; p < frames; p += 512)
            SessionMixer::render (s, p, out, p, torq::jmin (512, frames - p), buffers);

        const auto mixer = levels.takeMaster (0), again = levels.takeMaster (0), headers = levels.takeMaster (1);
        auto measured = true;

        for (int ch = 0; ch < 6; ++ch)
        {
            const auto range = torq::FloatVectorOperations::findMinAndMax (out.getReadPointer (ch), frames);
            const auto peak = torq::jmax (-range.getStart(), range.getEnd());
            measured = measured && peak > 0.0f && mixer[(size_t) ch] == peak && headers[(size_t) ch] == peak && again[(size_t) ch] == 0.0f;
        }

        // Folded down to stereo, the meter still has the six as mixed; a stereo master has none.
        torq::AudioBuffer<float> two (2, frames);
        two.clear();
        buffers.surroundChannel = -1;

        for (int p = 0; p < frames; p += 512)
            SessionMixer::render (s, p, two, p, torq::jmin (512, frames - p), buffers);

        const auto folded = levels.takeMaster (0);
        auto plain = s;
        plain.surround = false;
        levels.takeMaster (1);

        for (int p = 0; p < frames; p += 512)
            SessionMixer::render (plain, p, two, p, torq::jmin (512, frames - p), buffers);

        const auto none = levels.takeMaster (0);
        check (measured && folded == mixer && std::all_of (none.begin(), none.end(), [] (float v) { return v == 0.0f; }),
               "master meter: the mixer measures a 5.1 master's six channels as mixed (the peak of each, bit for bit), for each reader "
               "on its own and from 0 after each take, folded down or not; a stereo master raises none");

        // The mixer's master meter: six named bars in a 5.1 master, two otherwise.
        engine.session.reset (s, {});
        MixerView view (engine);
        view.setSize (900, 400);
        const auto sixBars = view.getMasterMeterChannels() == 6;
        engine.getPlayer().getLevels().raiseMaster (4, 0.5f);
        TestUtils::runUntil ([&] { return view.getShownLevel (0, 4) > 0.4f; }, 2000);
        const auto shownLs = view.getShownLevel (0, 4), shownC = view.getShownLevel (0, 2);
        auto stereo = s;
        stereo.surround = false;
        engine.session.apply (stereo, "Stereo Master");
        TestUtils::runUntil ([&] { return view.getMasterMeterChannels() == 2; }, 2000);
        check (sixBars && shownLs > 0.4f && shownC < 0.01f && view.getMasterMeterChannels() == 2,
               "master meter: in a 5.1 master the mixer's master meter has six channels and shows each one's level (Ls at "
               + torq::String (shownLs, 2) + " with C silent); back to a stereo master, two");
    }
}

namespace
{
    void testWritingSurround (AudioEngine& engine)
    {
        // A pass over two envelopes at once, through the view: one undo step for both.
        SessionState s;
        s.sampleRate = rate;
        s.surround = true;
        auto& silentTrack = s.addTrack();
        const auto id = silentTrack.id;

        // A clip of silence, so the session has a length to play and plays nothing out loud.
        {
            torq::AudioBuffer<float> zeros (2, (int) rate * 4);
            zeros.clear();
            std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (zeros)), 0, (int) rate * 4 } };
            SessionClip c;
            c.id = s.nextId++;
            c.audio = std::make_shared<const AudioSnapshot> (2, std::move (segments));
            c.length = c.audio->getNumFrames();
            silentTrack.clips.push_back (c);
        }
        engine.session.reset (s, {});
        MultitrackView view (engine);
        view.setWritingAutomation (true);
        const std::vector<AutomationTarget> point { AutomationParameter::surroundX, AutomationParameter::surroundY };
        view.startAutomationPass (id, point, 48000, { -1.0f, 1.0f });
        view.continueAutomationPass (id, point, 60000, std::vector<float> { 0.0f, 0.0f });
        view.continueAutomationPass (id, point, 72000, std::vector<float> { 0.5f, -0.5f });
        const auto bothUnderWay = view.isAutomationPassUnderWay (id, AutomationParameter::surroundX)
                                  && view.isAutomationPassUnderWay (id, AutomationParameter::surroundY);
        view.releaseAutomationPass (id, AutomationParameter::surroundX);
        const auto written = *engine.session.getState()->findTrack (id);
        const auto back = 72000 + (torq::int64) std::llround (MultitrackView::returnSeconds * rate);
        check (bothUnderWay && written.valueAt (AutomationParameter::surroundX, 60000) == 0.0f
                   && written.valueAt (AutomationParameter::surroundX, 72000) == 0.5f && written.valueAt (AutomationParameter::surroundY, 72000) == -0.5f
                   && written.valueAt (AutomationParameter::surroundX, back) == 0.0f && written.valueAt (AutomationParameter::surroundY, back) == 1.0f
                   && written.valueAt (AutomationParameter::surroundX, 0) == 0.0f && engine.session.getUndoDescription() == "Write Surround Automation",
               "writing surround: one pass writes the pad's x and y envelopes together, going back to the setting after it, as one step");

        engine.session.undo();
        check (! engine.session.getState()->findTrack (id)->hasSurroundAutomation(), "writing surround: undone, both envelopes go in one step");

        // From the mixer, with the session playing (silently): the pad and the width record.
        MixerView mixer (engine);
        mixer.setSize (MixerView::surroundStripWidth * 3, 500);
        auto* pad = mixer.findSurroundPad (id);
        auto* width = mixer.findSurroundWidth (id);
        const auto noWriter = pad->isEnabled();
        SessionEdits::setEnvelope (s, id, AutomationParameter::surroundWidth, Envelope { { { 0, 0.5f } } });
        engine.session.apply (s, "Width Envelope");
        TestUtils::runUntil ([&] { return ! width->isEnabled(); }, 2000);
        const auto followsWhenNotWriting = ! width->isEnabled();
        mixer.setAutomationWriter (&view);
        TestUtils::runUntil ([&] { return width->isEnabled(); }, 2000);
        const auto liveWhenWriting = width->isEnabled();

        // Stopped: moving the pad sets it, and an automated width does nothing.
        pad->onChange ({ 0.25f, 0.5f, 1.0f, SurroundPan::lfeOff }, false);
        pad->onRelease();
        width->setValue (20.0, torq::sendNotificationSync);
        const auto stopped = *engine.session.getState()->findTrack (id);
        check (noWriter && followsWhenNotWriting && liveWhenWriting && stopped.surroundPan.x == 0.25f && stopped.surroundEnvelopes[0].isEmpty()
                   && stopped.surroundEnvelopes[2].points.size() == 1,
               "writing surround: the mixer's automated controls come alive with writing on; stopped, the pad sets its place and the "
               "automated width changes nothing");

        auto& player = engine.getPlayer();
        const auto mode = player.getMode();
        player.setMode (DocumentPlayerProcessor::Mode::session);
        // Playing, with the play position moved by hand between moves (the suite's device may not
        // be running it on).
        player.play (4800, -1);
        const auto first = player.getPositionFrames();
        pad->onChange ({ -1.0f, 1.0f, 1.0f, SurroundPan::lfeOff }, false);
        player.setPositionFrames (first + 9600);
        pad->onChange ({ 1.0f, -1.0f, 1.0f, SurroundPan::lfeOff }, true);
        const auto last = player.getPositionFrames();
        pad->onRelease();
        const auto padDone = ! view.isAutomationPassUnderWay (id, AutomationParameter::surroundX);
        const auto padDescription = engine.session.getUndoDescription();
        player.setPositionFrames (last + 4800);
        width->setValue (90.0, torq::sendNotificationSync);
        player.setPositionFrames (last + 9600);
        width->setValue (95.0, torq::sendNotificationSync);
        const auto widthUnderWay = view.isAutomationPassUnderWay (id, AutomationParameter::surroundWidth);
        width->onDragEnd();
        player.pause();
        player.setMode (mode);
        const auto t = *engine.session.getState()->findTrack (id);
        const auto& x = t.surroundEnvelopes[0].points;
        check (padDone && padDescription == "Write Surround Automation" && widthUnderWay && x.size() >= 3
                   && t.valueAt (AutomationParameter::surroundX, last) == 1.0f && t.valueAt (AutomationParameter::surroundY, last) == -1.0f
                   && t.valueAt (AutomationParameter::surroundX, 0) == 0.25f && x.front().frame >= first && x.front().frame <= last
                   && t.surroundEnvelopes[2].valueAt (t.surroundEnvelopes[2].points.back().frame - 1) > 0.5f,
               "writing surround: dragging the mixer's pad while playing writes its x and y at the play position (from "
                   + torq::String (first) + " to " + torq::String (last) + "), back to its setting after, and the width slider writes its own");

        mixer.setAutomationWriter (nullptr);
        view.setWritingAutomation (false);
    }
}

namespace
{
    void testSevenOneMaster (AudioEngine& engine)
    {
        using SessionMixer::surroundGains;
        const auto stereo = mixed();
        auto seven = stereo;
        SessionEdits::setMasterChannels (seven, 8);
        const auto two = render (stereo, 2, -1);
        const auto eight = render (seven, 8, 2, -1);
        auto restSilent = true;

        for (int ch = 2; ch < 8; ++ch)
            restSilent = restSilent && silent (eight, ch);

        check (seven.surround && seven.sevenOne && seven.masterChannels() == 8 && same (eight, 0, two, 0) && same (eight, 1, two, 1) && restSilent,
               "7.1 master: with every pan as it starts, L and R are the stereo mix bit for bit and the other six silent");

        // The pan over seven speakers: power kept, the middle spread evenly, the sides and the back.
        torq::Random r (7);
        auto power = true;

        for (int n = 0; n < 200; ++n)
        {
            SurroundPan p;
            p.x = r.nextFloat() * 2.0f - 1.0f;
            p.y = r.nextFloat() * 2.0f - 1.0f;
            p.width = r.nextFloat();
            const auto g = surroundGains (p, true);
            const auto scale = std::cos ((1.0 - p.width) * torq::MathConstants<double>::pi / 4.0);

            for (int side = 0; side < 2; ++side)
            {
                double sum = 0.0;

                for (const auto ch : { 0, 1, 2, 4, 5, 6, 7 })
                    sum += (double) g[(size_t) side][(size_t) ch] * g[(size_t) side][(size_t) ch];

                power = power && std::abs (sum - scale * scale) < 1.0e-5 && g[(size_t) side][3] == 0.0f;
            }
        }

        SurroundPan middle;
        middle.y = 0.0f;
        middle.width = 0.0f;
        const auto m = surroundGains (middle, true);
        auto even = true;

        for (const auto ch : { 0, 1, 2, 4, 5, 6, 7 })
            even = even && std::abs (m[0][(size_t) ch] - 0.70710678f * std::sqrt (1.0f / 7.0f)) < 1.0e-6f;

        SurroundPan leftSide;
        leftSide.x = -1.0f;
        leftSide.y = 0.0f;
        leftSide.width = 0.0f;
        const auto l = surroundGains (leftSide, true);
        SurroundPan behind;
        behind.y = -1.0f;
        behind.width = 0.0f;
        const auto b = surroundGains (behind, true);
        auto sideAlone = std::abs (l[0][6] - 0.70710678f) < 1.0e-6f, backPair = std::abs (b[0][4] - b[0][5]) < 1.0e-6f && b[0][4] > 0.4f;

        for (const auto ch : { 0, 1, 2, 4, 5, 7 })
            sideAlone = sideAlone && l[0][(size_t) ch] == 0.0f;

        for (const auto ch : { 0, 1, 2, 6, 7 })
            backPair = backPair && b[0][(size_t) ch] == 0.0f;

        check (power && even && sideAlone && backPair && surroundGains ({}, true) == surroundGains ({}),
               "7.1 master pan: the power is kept wherever the point is (200 random points), the middle spreads evenly over all seven "
               "speakers, the left side plays from Lss alone and straight behind from Lrs and Rrs equally; as it starts, left to L and "
               "right to R as in 5.1");

        // Placed: folded down as a 7.1 file is, and to separate outputs, L and R to the mix and the rest after the pair.
        auto placed = seven;
        SessionEdits::setSurroundPan (placed, placed.tracks[0].id, { 0.3f, -0.6f, 0.7f, -6.0f });
        SessionEdits::setSurroundPan (placed, placed.tracks[1].id, { -1.0f, 0.0f, 0.0f, SurroundPan::lfeOff });
        SessionEdits::setSurroundPan (placed, placed.tracks[2].id, { 0.6f, -1.0f, 1.0f, SurroundPan::lfeOff });
        const auto master = render (placed, 8, 2, -1);
        torq::AudioBuffer<float> folded (2, frames);
        Surround::foldDown (master.getArrayOfReadPointers(), 8, folded.getWritePointer (0), folded.getWritePointer (1), frames);
        const auto played = render (placed, 2, -1);
        const auto wide = render (placed, 2 + SessionTrack::maxDeviceOutputs, 4);
        auto routed = same (wide, 0, master, 0) && same (wide, 1, master, 1);
        auto allSounding = true;

        for (int ch = 2; ch < 8; ++ch)
        {
            routed = routed && same (wide, 2 + ch, master, ch);
            allSounding = allSounding && ! silent (master, ch);
        }

        torq::AudioBuffer<float> offline;
        OfflineRender::mixSession (placed, { 0, frames }, offline, nullptr, nullptr);
        auto offlineSame = offline.getNumChannels() == 8;

        for (int ch = 0; offlineSame && ch < 8; ++ch)
            offlineSame = same (offline, ch, master, ch);

        const auto outputs = AudioEngine::deviceOutputsOf (placed, 4);

        check (same (played, 0, folded, 0) && same (played, 1, folded, 1) && routed && allSounding && offlineSame
                   && outputs.countNumberOfSetBits() == 6 && outputs[4] && outputs[9] && same (render (placed, 8, 2, -1, 97), 6, master, 6),
               "7.1 master: placed tracks and a bus sound in all eight channels; played folded down it is the eight folded as a 7.1 file "
               "is, to separate outputs L and R go to the mix and C to Rss to the six outputs after the pair, a mixdown is the eight "
               "channels in file order, all bit for bit, the same in blocks of 97");

        // A 5.1 track in a 7.1 master: L R C LFE as in a 5.1 master, its Ls and Rs to the side surrounds, the rears silent.
        SessionState wideTrack;
        wideTrack.sampleRate = rate;
        wideTrack.surround = true;
        addFiveOneTrack (wideTrack, 6, 300, 71);
        const auto inFive = render (wideTrack, 6, 2, -1);
        auto inSevenState = wideTrack;
        inSevenState.sevenOne = true;
        const auto inSeven = render (inSevenState, 8, 2, -1);
        check (same (inSeven, 0, inFive, 0) && same (inSeven, 1, inFive, 1) && same (inSeven, 2, inFive, 2) && same (inSeven, 3, inFive, 3)
                   && same (inSeven, 6, inFive, 4) && same (inSeven, 7, inFive, 5) && silent (inSeven, 4) && silent (inSeven, 5),
               "7.1 master: a 5.1 track plays L, R, C and LFE to the same channels and its Ls and Rs to the side surrounds Lss and Rss, "
               "bit for bit, the rear surrounds silent");

        // Freezing it renders 5.1 still.
        const auto frozen = SessionEdits::frozenSource (inSevenState, inSevenState.tracks[0].id);

        // Edits, the session file, the meter.
        auto edits = mixed();
        const auto turned = SessionEdits::setMasterChannels (edits, 8) && ! SessionEdits::setMasterChannels (edits, 8)
                            && ! SessionEdits::setMasterChannels (edits, 4) && SessionEdits::setMasterChannels (edits, 6) && ! edits.sevenOne
                            && SessionEdits::setMasterChannels (edits, 2) && ! edits.surround;
        const torq::TemporaryFile temp (".tqsession");
        SessionFile::save (placed, temp.getFile(), nullptr);
        const auto text = temp.getFile().loadFileAsString();
        const auto loaded = SessionFile::load (temp.getFile(), engine.formatManager);
        auto fiveOnly = placed;
        fiveOnly.sevenOne = false;
        SessionFile::save (fiveOnly, temp.getFile(), nullptr);
        const auto fiveText = temp.getFile().loadFileAsString();

        engine.session.reset (placed, {});
        MixerView view (engine);
        view.setSize (900, 400);
        const auto eightBars = view.getMasterMeterChannels() == 8;
        engine.getPlayer().getLevels().raiseMaster (6, 0.5f);
        TestUtils::runUntil ([&] { return view.getShownLevel (0, 6) > 0.4f; }, 2000);
        const auto shownLss = view.getShownLevel (0, 6);
        engine.session.reset (SessionState(), {});

        check (frozen.surround && ! frozen.sevenOne && turned && loaded.state.sevenOne && loaded.state.masterChannels() == 8 && text.contains ("sevenOne=\"1\"")
                   && ! fiveText.contains ("sevenOne") && eightBars && shownLss > 0.4f,
               "7.1 master: a 5.1 track in it freezes as 5.1; made 7.1, 5.1 and stereo as edits (other counts refused); the session file "
               "keeps it (a 5.1 one says nothing of it); the mixer's master meter has eight bars and shows Lss (" + torq::String (shownLss, 2) + ")");
    }
}

namespace
{
    /** A clip's eight channels (or a 5.1 one's six, its surrounds in the side pair) at its position, times gain. */
    torq::AudioBuffer<float> placedEight (const SessionClip& clip, float gain)
    {
        torq::AudioBuffer<float> raw (clip.audio->getNumChannels(), (int) clip.length), out (8, frames);
        clip.audio->read (raw, 0, 0, raw.getNumSamples());
        out.clear();

        for (int ch = 0; ch < raw.getNumChannels() && ch < 8; ++ch)
            for (int i = 0; i < raw.getNumSamples() && (int) clip.position + i < frames; ++i)
                out.setSample (raw.getNumChannels() == 6 && ch >= 4 ? ch + 2 : ch, (int) clip.position + i, raw.getSample (ch, i) * gain);

        return out;
    }

    SessionTrack& addSevenOneTrack (SessionState& s, int channels, torq::int64 position, int seed)
    {
        auto& t = addFiveOneTrack (s, channels, position, seed);
        t.fiveOne = false;
        t.sevenOne = true;
        return t;
    }

    /** What track `index` adds to the mix: the mix less the mix without its clips. */
    torq::AudioBuffer<float> trackOut (const SessionState& s, size_t index, int channels)
    {
        auto without = s;
        without.tracks[index].clips.clear();
        auto out = channels == 2 ? render (s, 2, -1) : render (s, channels, 2, -1);
        const auto rest = channels == 2 ? render (without, 2, -1) : render (without, channels, 2, -1);

        for (int ch = 0; ch < channels; ++ch)
            out.addFrom (ch, 0, rest, ch, 0, frames, -1.0f);

        return out;
    }

    SessionTrack& addSteadyTrack (SessionState& s, float value)
    {
        auto& t = s.addTrack();
        torq::AudioBuffer<float> b (2, frames);

        for (int ch = 0; ch < 2; ++ch)
            torq::FloatVectorOperations::fill (b.getWritePointer (ch), value, frames);

        SessionClip c;
        c.id = s.nextId++;
        c.audio = AudioEdits::fromBuffer (std::move (b));
        c.length = frames;
        t.clips.push_back (c);
        return t;
    }

    void testWideDucking()
    {
        // A 7.1 track (and a 5.1 one) ducking under a stereo voice from frame 1500, in a 7.1 master.
        const Ducking under { 0, -12.0f, -40.0f, 1.0f, 10.0f };
        const auto ducked = [&under] (int channels)
        {
            SessionState s;
            s.sampleRate = rate;
            SessionEdits::setMasterChannels (s, 8);
            const auto wide = (channels == 8 ? addSevenOneTrack (s, 8, 300, 91) : addFiveOneTrack (s, 6, 300, 92)).id;
            auto& voice = addClipTrack (s, 2, 1500, 93);
            const auto voiceId = voice.id;
            auto d = under;
            d.keyTrackId = voiceId;
            SessionEdits::setDucking (s, wide, d);
            return s;
        };

        // The gains it should come down by: a steady 0.25 ducked the same way, in a stereo master.
        SessionState steady;
        steady.sampleRate = rate;
        const auto music = addSteadyTrack (steady, 0.25f).id;
        auto steadyDucking = under;
        steadyDucking.keyTrackId = addClipTrack (steady, 2, 1500, 93).id;
        SessionEdits::setDucking (steady, music, steadyDucking);

        const auto gains = trackOut (steady, 0, 2);
        torq::String said;
        auto allRight = true;

        for (int channels : { 8, 6 })
        {
            const auto s = ducked (channels);
            const auto out = trackOut (s, 0, 8);
            const auto expected = placedEight (s.tracks[0].clips[0], 1.0f);
            auto err = 0.0f, before = 0.0f, deepest = 1.0f;

            for (int i = 0; i < frames; ++i)
            {
                const auto g = gains.getSample (0, i) / 0.25f;
                deepest = torq::jmin (deepest, g);

                for (int ch = 0; ch < 8; ++ch)
                {
                    const auto e = std::abs (out.getSample (ch, i) - g * expected.getSample (ch, i));
                    err = torq::jmax (err, e);

                    if (i < 1500)
                        before = torq::jmax (before, e);
                }
            }

            allRight = allRight && err < 1.0e-6f && torq::exactlyEqual (before, 0.0f) && torq::Decibels::gainToDecibels (deepest) < -11.0f;
            said << (channels == 8 ? "7.1" : "5.1") << ": within " << torq::String (err, 9) << ", deepest "
                 << torq::String (torq::Decibels::gainToDecibels (deepest), 2) << " dB; ";
        }

        check (allRight, "surround ducking: a 7.1 track, and a 5.1 one, ducked under a voice come down on every channel by the gains a stereo "
                         "track does, untouched before the voice (" + said.trimEnd() + ")");

        // A 7.1 track as the key: heard as its stereo fold-down.
        const auto keyed = [&under] (AudioDocument::Snapshot keyAudio, bool wideKey)
        {
            SessionState s;
            s.sampleRate = rate;
            SessionEdits::setMasterChannels (s, 8);
            const auto keyedMusic = addSteadyTrack (s, 0.25f).id;
            auto& key = wideKey ? addSevenOneTrack (s, 8, 1500, 94) : addFiveOneTrack (s, 2, 1500, 94);

            if (! wideKey)
            {
                key.fiveOne = false;
                key.clips[0].audio = std::move (keyAudio);
                key.clips[0].length = key.clips[0].audio->getNumFrames();
            }

            auto d = under;
            d.keyTrackId = key.id;
            SessionEdits::setDucking (s, keyedMusic, d);
            return s;
        };

        const auto wideKey = keyed (nullptr, true);
        const auto& kc = wideKey.tracks[1].clips[0];
        torq::AudioBuffer<float> raw (8, (int) kc.length), folded (2, (int) kc.length);
        kc.audio->read (raw, 0, 0, raw.getNumSamples());
        Surround::foldDown (raw.getArrayOfReadPointers(), 8, folded.getWritePointer (0), folded.getWritePointer (1), raw.getNumSamples());
        const auto stereoKey = keyed (AudioEdits::fromBuffer (std::move (folded)), false);
        const auto a = trackOut (wideKey, 0, 8), b = trackOut (stereoKey, 0, 8);
        auto keyErr = 0.0f, keyDeepest = 1.0f;

        for (int ch = 0; ch < 8; ++ch)
            keyErr = torq::jmax (keyErr, worst (a, ch, b, ch));

        for (int i = 0; i < frames; ++i)
            keyDeepest = torq::jmin (keyDeepest, a.getSample (0, i) / 0.25f);

        check (keyErr < 1.0e-6f && torq::Decibels::gainToDecibels (keyDeepest) < -11.0f,
               "surround ducking: a 7.1 track as the key ducks a stereo track as a stereo key of its fold-down does (within "
                   + torq::String (keyErr, 9) + ", deepest " + torq::String (torq::Decibels::gainToDecibels (keyDeepest), 2) + " dB)");
    }

    void testSevenOneTracks (AudioEngine& engine)
    {
        SessionState s;
        s.sampleRate = rate;
        SessionEdits::setMasterChannels (s, 8);
        const auto id = addSevenOneTrack (s, 8, 300, 81).id;
        const auto master = render (s, 8, 2, -1);
        const auto expected = placedEight (s.tracks[0].clips[0], 1.0f);
        auto exact = true;

        for (int ch = 0; ch < 8; ++ch)
            exact = exact && same (master, ch, expected, ch);

        auto fromFive = s;
        fromFive.tracks.clear();
        addSevenOneTrack (fromFive, 6, 300, 82);
        const auto five = render (fromFive, 8, 2, -1);
        const auto fiveExpected = placedEight (fromFive.tracks[0].clips[0], 1.0f);
        auto fiveExact = silent (five, 4) && silent (five, 5);

        for (int ch = 0; ch < 8; ++ch)
            fiveExact = fiveExact && same (five, ch, fiveExpected, ch);

        check (exact && fiveExact, "7.1 track: a 7.1 clip plays its eight channels to a 7.1 master's eight, bit for bit; a 5.1 clip on it "
                                   "plays L R C LFE as they are and its surrounds from the side pair, the rears silent");

        // Volume and polarity on all eight; its effects given all eight, in time.
        auto quieter = s;
        quieter.tracks[0].gainDb = -6.0f;
        quieter.tracks[0].invertPolarity = true;
        quieter.tracks[0].pan = 1.0f;
        const auto q = render (quieter, 8, 2, -1);
        const auto scaled = placedEight (s.tracks[0].clips[0], -torq::Decibels::decibelsToGain (-6.0f));
        Delays fx;
        fx.latency = 37;
        const auto withFx = render (s, 8, 2, -1, 97, &fx);
        auto volumes = true, halved = true;

        for (int ch = 0; ch < 8; ++ch)
        {
            volumes = volumes && worst (q, ch, scaled, ch) < 1.0e-7f;

            for (int i = 0; i < frames; ++i)
                halved = halved && withFx.getSample (ch, i) == 0.5f * master.getSample (ch, i);
        }

        check (volumes && halved && fx.channels[id] == 8,
               "7.1 track: its volume and polarity act on all eight channels and its pan does nothing; its effects are given all "
               "eight, and with 37 frames of latency they come out in time (bit for bit, in blocks of 97)");

        // In a 5.1 master: L R C LFE as they are, the rears and sides each into Ls and Rs at -3 dB.
        auto inFive = s;
        inFive.sevenOne = false;
        const auto six = render (inFive, 6, 2, -1);
        torq::AudioBuffer<float> surrounds (2, frames);

        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < frames; ++i)
                surrounds.setSample (side, i, Surround::foldGain * expected.getSample (4 + side, i) + Surround::foldGain * expected.getSample (6 + side, i));

        // In a stereo master: the 7.1 fold-down.
        auto plain = s;
        plain.surround = plain.sevenOne = false;
        const auto two = render (plain, 2, -1);
        torq::AudioBuffer<float> folded (2, frames);
        Surround::foldDown (expected.getArrayOfReadPointers(), 8, folded.getWritePointer (0), folded.getWritePointer (1), frames);

        check (same (six, 0, expected, 0) && same (six, 1, expected, 1) && same (six, 2, expected, 2) && same (six, 3, expected, 3)
                   && worst (six, 4, surrounds, 0) < 1.0e-6f && worst (six, 5, surrounds, 1) < 1.0e-6f
                   && same (two, 0, folded, 0) && same (two, 1, folded, 1),
               "7.1 track: in a 5.1 master L, R, C and LFE play as they are and each side's rear and side surround into Ls or Rs at "
               "-3 dB; in a stereo master it is folded down as a 7.1 file is, bit for bit");

        // Import, edits, the file, templates, freezing and bouncing.
        auto fresh = s;
        fresh.tracks.clear();
        SessionEdits::addClip (fresh, 99, torq::File(), noise (8, 100, 1), 0);
        SessionEdits::addClip (fresh, 99, torq::File(), noise (6, 100, 2), 0);
        auto stereoMaster = SessionState();
        SessionEdits::addClip (stereoMaster, 99, torq::File(), noise (8, 100, 3), 0);
        check (fresh.tracks.size() == 2 && fresh.tracks[0].sevenOne && ! fresh.tracks[0].fiveOne && fresh.tracks[1].fiveOne && ! fresh.tracks[1].sevenOne
                   && ! stereoMaster.tracks[0].isWide(),
               "7.1 track: eight-channel audio brought onto a new track in a surround master makes it a 7.1 track (six channels a "
               "5.1 one); in a stereo master, neither");

        auto edits = s;
        const auto busId = edits.addBus().id;      // ids, not references: the next addition moves the tracks
        const auto folderId = edits.addFolder().id;
        const auto changed = ! SessionEdits::setTrackChannels (edits, id, 8) && ! SessionEdits::setTrackChannels (edits, id, 4)
                             && SessionEdits::setTrackChannels (edits, id, 6) && edits.tracks[0].fiveOne && ! edits.tracks[0].sevenOne
                             && SessionEdits::setTrackChannels (edits, id, 8) && edits.tracks[0].sevenOne && ! edits.tracks[0].fiveOne
                             && SessionEdits::setTrackChannels (edits, id, 2) && ! edits.tracks[0].isWide()
                             && ! SessionEdits::setTrackChannels (edits, busId, 8) && ! SessionEdits::setTrackChannels (edits, folderId, 8);
        check (changed, "7.1 track edits: stereo, 5.1 and 7.1 in turn (never both wide kinds), other counts, buses and folders refused");

        const torq::TemporaryFile temp (".tqsession");
        SessionFile::save (s, temp.getFile(), nullptr);
        const auto loaded = SessionFile::load (temp.getFile(), engine.formatManager);
        const auto xml = TrackTemplate::create (s, id, nullptr);
        auto other = mixed();
        const auto added = TrackTemplate::add (other, *xml);
        auto bounced = s;
        const auto landed = Bounce::land (bounced, id, torq::File(), noise (8, 100, 6), 0);
        const auto landedSix = Bounce::land (bounced, id, torq::File(), noise (6, 100, 7), 0);
        check (loaded.state.tracks.size() == 1 && loaded.state.tracks[0].sevenOne && ! loaded.state.tracks[0].fiveOne
                   && temp.getFile().loadFileAsString().contains ("sevenOne=\"1\"") && other.findTrack (added.trackId)->sevenOne
                   && bounced.findTrack (landed)->sevenOne && ! bounced.findTrack (landedSix)->isWide(),
               "7.1 track: the session file and track templates keep it, and an eight-channel bounce lands on a 7.1 track");

        // Frozen: its eight channels rendered alone, then played from the file as the live track plays, in any master.
        const auto alone = SessionEdits::frozenSource (s, id);
        torq::AudioBuffer<float> rendered;
        OfflineRender::mixSession (alone, { 0, frames }, rendered, nullptr, nullptr);
        auto frozen = s;
        SessionEdits::freezeTrack (frozen, id, torq::File(), AudioEdits::fromBuffer (torq::AudioBuffer<float> (rendered)));
        auto frozenFive = frozen;
        frozenFive.sevenOne = false;
        const auto fromFile = render (frozen, 8, 2, -1), fromFileFive = render (frozenFive, 6, 2, -1);
        auto frozenSame = alone.sevenOne && rendered.getNumChannels() == 8 && frozen.tracks[0].isFrozen();

        for (int ch = 0; ch < 8; ++ch)
            frozenSame = frozenSame && same (fromFile, ch, master, ch);

        for (int ch = 0; ch < 6; ++ch)
            frozenSame = frozenSame && same (fromFileFive, ch, six, ch);

        check (frozenSame, "7.1 track: frozen, it renders its eight channels and plays them from the file as it played live, bit "
                           "for bit, in a 7.1 master and in a 5.1 one");
    }
}

void runSurroundSessionTests (AudioEngine& engine)
{
    testSevenOneTracks (engine);
    testWideDucking();
    testSevenOneMaster (engine);
    testFiveOneTracks (engine);
    testFiveOneControls (engine);
    testSurroundAutomation (engine);
    testMasterMeter (engine);
    testWritingSurround (engine);
    testGains();
    testMaster();
    testEdits (engine);
    testMixerStrips (engine);
}
