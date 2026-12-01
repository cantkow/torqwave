// Delay compensation must line tracks up exactly, so mixes are compared bit for bit.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include <thread>
#include "../Source/AudioFileIO.h"
#include "../Source/AudioEngine.h"
#include "../Source/SessionMixer.h"
#include "../Source/TrackEffects.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "TrackEffectsTests.h"

namespace
{
    using TestUtils::check;
    using TestPlugins::DelayPlugin;

    constexpr double rate = 48000.0;

    /** Noise, so any misalignment shows. */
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

    SessionState twoTracks()
    {
        SessionState s;
        s.sampleRate = rate;

        for (int t = 0; t < 2; ++t)
        {
            auto& track = s.addTrack();
            track.pan = t == 0 ? -0.4f : 0.0f;
            track.gainDb = t == 0 ? -2.0f : 1.5f;

            SessionClip c;
            c.id = s.nextId++;
            c.audio = noise (t == 0 ? 1 : 2, 6000, 7 + t);
            c.position = t == 0 ? 50 : 700;
            c.length = c.audio->getNumFrames();
            c.fadeIn = 100;
            c.fadeOut = 200;
            track.clips.push_back (c);
        }

        return s;
    }

    /** Mixes frames [start, start + frames) in blocks of blockSize, primed for start first. */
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

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (a.getSample (ch, i) != b.getSample (ch, i))
                    return false;

        return true;
    }
}

void runTrackEffectsTests()
{
    // The window asking about the chains while it plays (as it does on every repaint) never makes
    // the audio thread run a track silent: only a change to a chain (or saving its state) may.
    {
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (7, std::make_unique<TestPlugins::ClickInstrument> (0));
        effects.add (7, std::make_unique<TestPlugins::GainPlugin>());
        SessionTrack track;
        track.id = 7;

        std::atomic<bool> stop { false };
        std::atomic<int> asked { 0 };
        std::thread window ([&]
        {
            while (! stop.load())
            {
                const auto any = effects.getNumSlots (7) + (effects.getPlugin (7, 1) != nullptr ? 1 : 0) + (effects.getInstrument (7) != nullptr ? 1 : 0)
                                 + (effects.isBypassed (7, 0) ? 1 : 0) + effects.getChainLatency (7) + (int) effects.getSlotId (7, 1);
                torq::ignoreUnused (any);
                asked.fetch_add (1);
            }
        });

        torq::AudioBuffer<float> block (2, 512);
        const auto started = torq::Time::getMillisecondCounterHiRes();
        int blocks = 0;

        while (torq::Time::getMillisecondCounterHiRes() - started < 400.0 || asked.load() < 1000)
        {
            block.clear();
            effects.process (track, (torq::int64) blocks * 512, block, 512, {});
            ++blocks;
        }

        stop = true;
        window.join();
        const auto quietWhileAsked = effects.getLockedOutBlocks();

        // A change to the chain (here, held by another thread) still holds the audio thread off while it is made.
        std::atomic<bool> held { false }, done { false };
        std::thread changer ([&]
        {
            const torq::ScopedLock changing (effects.getChangeLockForTests());
            held = true;

            while (! done.load())
                std::this_thread::yield();
        });

        while (! held.load())
            std::this_thread::yield();

        block.clear();
        effects.process (track, 0, block, 512, {});
        done = true;
        changer.join();

        check (quietWhileAsked == 0 && effects.getLockedOutBlocks() == 1,
               "track effects: " + torq::String (blocks) + " blocks played while another thread asked about the chain " + torq::String (asked.load())
                   + " times, none of them silent; a block during a change to the chain is (and counted)");
    }

    const auto s = twoTracks();
    const auto first = s.tracks[0].id, second = s.tracks[1].id;
    const auto dry = play (s, 0, 8000, 8000, nullptr);

    // A chain of two delays (300 + 77 frames) on one track: read ahead, the mix lines up exactly.
    {
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (first, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (first, std::make_unique<DelayPlugin> (77, 1.0f));

        check (effects.getChainLatency (first) == 377 && effects.getChainLatency (second) == 0,
               "track effects: a chain's latency is the sum of its plug-ins' (" + torq::String (effects.getChainLatency (first)) + ")");
        check (same (play (s, 0, 8000, 333, &effects), dry), "track effects: 377 frames of latency are compensated bit for bit");

        // Blocks longer than a plug-in is given are split.
        check (same (play (s, 0, 8000, 3000, &effects), dry), "track effects: 3000-frame blocks are split for the plug-ins");
        check (dynamic_cast<DelayPlugin*> (effects.getPlugin (first, 0))->maxSeen <= TrackEffects::maxBlock,
               "track effects: plug-ins never get more than " + torq::String (TrackEffects::maxBlock) + " frames");

        // After a jump, priming fills the chain so the first block is already in time.
        const auto later = play (s, 2500, 3000, 256, &effects);
        torq::AudioBuffer<float> dryLater (2, 3000);
        for (int ch = 0; ch < 2; ++ch)
            dryLater.copyFrom (ch, 0, dry, ch, 2500, 3000);
        check (same (later, dryLater), "track effects: playing from 2500 after priming matches the dry mix");

        // Effects on both tracks with different latencies.
        effects.add (second, std::make_unique<DelayPlugin> (1029, 1.0f));
        check (same (play (s, 0, 8000, 512, &effects), dry), "track effects: tracks with 377 and 1029 frames of latency line up");

        // A bypassed plug-in is skipped and its latency not counted.
        effects.setBypassed (first, 0, true);
        check (effects.getChainLatency (first) == 77 && effects.isBypassed (first, 0),
               "track effects: a bypassed plug-in's latency is not counted");
        check (same (play (s, 0, 8000, 512, &effects), dry), "track effects: the mix still lines up with one plug-in bypassed");

        // Moving a slot keeps the chain's sound; removing hands the plug-in back.
        effects.move (first, 0, 1);
        check (effects.isBypassed (first, 1) && ! effects.isBypassed (first, 0), "track effects: slots move with their bypass");
        auto removed = effects.remove (first, 1);
        check (removed != nullptr && effects.getNumSlots (first) == 1, "track effects: removing a slot hands the plug-in back");

        // Changing a parameter changes the sound.
        dynamic_cast<DelayPlugin*> (effects.getPlugin (first, 0))->gain = 0.5f;
        auto halfFirst = s;
        halfFirst.tracks[0].gainDb += torq::Decibels::gainToDecibels (0.5f);
        const auto expected = play (halfFirst, 0, 8000, 8000, nullptr);
        const auto wet = play (s, 0, 8000, 512, &effects);
        float worst = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 8000; ++i)
                worst = torq::jmax (worst, std::abs (wet.getSample (ch, i) - expected.getSample (ch, i)));
        check (worst < 1.0e-6f, "track effects: the effect's output is what the track plays (worst " + torq::String (worst, 9) + ")");

        // Muted tracks are not processed at all.
        auto muted = s;
        muted.tracks[0].mute = muted.tracks[1].mute = true;
        check (play (muted, 0, 4000, 512, &effects).getMagnitude (0, 4000) == 0.0f, "track effects: muted tracks stay silent");

        // The plug-ins' play head: the session's tempo, time signature and place at the frame they work on.
        {
            auto timed = s;
            timed.tempo = 140.0;
            timed.tempoChanges = { { 1, 90.0, 3 } };
            const auto map = timed.tempoMap();
            const auto barOne = map.barFrame (1);
            torq::AudioBuffer<float> into (2, 512);
            SessionMixer::Buffers b;
            b.reserve (512);
            SessionMixer::render (timed, 0, into, 0, 512, b, &effects);
            const auto start = effects.getPlugin (first, 0)->getPlayHead()->getPosition();
            const auto atStart = start.hasValue() && torq::exactlyEqual (start->getBpm().orFallback (0.0), 140.0)
                                 && start->getTimeSignature().hasValue() && start->getTimeSignature()->numerator == 4 && start->getIsPlaying();
            SessionMixer::render (timed, barOne + 1000, into, 0, 512, b, &effects);
            const auto past = effects.getPlugin (first, 0)->getPlayHead()->getPosition();
            const auto afterChange = past.hasValue() && torq::exactlyEqual (past->getBpm().orFallback (0.0), 90.0)
                                     && past->getTimeSignature().hasValue() && past->getTimeSignature()->numerator == 3
                                     && std::abs (past->getPpqPosition().orFallback (0.0) - map.beatPosition (barOne + 1000)) < 0.5   // the frame read ahead by the chains' latency
                                     && torq::exactlyEqual (past->getPpqPositionOfLastBarStart().orFallback (-1.0), 4.0);

            check (atStart && afterChange,
                   "track effects: plug-ins are given the session's tempo (140 BPM in 4/4, then 90 in 3/4 after a change at bar 2), its place in beats and its bar's start");
        }

        // Saved as rack-style slots.
        auto xml = effects.createXml (second);
        check (xml != nullptr && xml->getNumChildElements() == 1 && xml->getChildElement (0)->getChildByName ("PLUGIN") != nullptr
                   && xml->getChildElement (0)->getChildByName ("STATE") != nullptr && effects.createXml (9999) == nullptr,
               "track effects: a chain saves as EFFECTS slots with description and state");

        // A new rate re-prepares every plug-in.
        const auto before = dynamic_cast<DelayPlugin*> (effects.getPlugin (second, 0))->prepared;
        effects.prepare (44100.0);
        check (effects.getSampleRate() == 44100.0 && dynamic_cast<DelayPlugin*> (effects.getPlugin (second, 0))->prepared == before + 1,
               "track effects: a new session rate re-prepares the plug-ins");

        effects.clear();
        check (effects.getNumSlots (first) == 0 && effects.getNumSlots (second) == 0, "track effects: clear removes every chain");
    }

    // The player primes on its own when playback starts somewhere new.
    {
        AudioDocument document;
        Session session;
        session.reset (s, {});
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (first, std::make_unique<DelayPlugin> (300, 1.0f));
        effects.add (second, std::make_unique<DelayPlugin> (64, 1.0f));

        DocumentPlayerProcessor player (document, session, effects);
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 256);

        torq::AudioBuffer<float> block (2, 256);
        torq::MidiBuffer midi;

        // Play a little from the start, then jump to 3000.
        player.play (0, -1);
        for (int i = 0; i < 4; ++i)
            player.processBlock (block, midi);

        player.play (3000, -1);
        torq::AudioBuffer<float> out (2, 2048);

        for (int p = 0; p < 2048; p += 256)
        {
            player.processBlock (block, midi);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, p, block, ch, 0, 256);
        }

        float worst = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 2048; ++i)
                worst = torq::jmax (worst, std::abs (out.getSample (ch, i) - dry.getSample (ch, 3000 + i)));

        check (worst < 1.0e-6f, "track effects: after a jump the player plays in time (worst " + torq::String (worst, 9) + ")");
        player.releaseResources();
    }

    // Session files carry each track's EFFECTS through to its new id.
    {
        auto dir = torq::File::createTempFile ("fx");
        dir.createDirectory();
        torq::AudioFormatManager formats;
        AudioFileIO::registerFormats (formats);

        SessionState empty;
        empty.sampleRate = rate;
        empty.addTrack();
        empty.addTrack();
        const auto target = dir.getChildFile ("fx.tqsession");
        const auto error = SessionFile::save (empty, target, [&] (torq::uint32 id)
        {
            if (id != empty.tracks[1].id)
                return std::unique_ptr<torq::XmlElement>();

            auto xml = std::make_unique<torq::XmlElement> ("EFFECTS");
            xml->createNewChildElement ("SLOT")->setAttribute ("bypassed", true);
            return xml;
        });

        const auto loaded = SessionFile::load (target, formats);
        const auto secondId = loaded.state.tracks.size() == 2 ? loaded.state.tracks[1].id : 0u;
        check (error.isEmpty() && loaded.effects.size() == 1 && loaded.effects.count (secondId) == 1
                   && loaded.effects.at (secondId)->getChildElement (0)->getBoolAttribute ("bypassed"),
               "session file: track effects are saved and come back on their track");
        dir.deleteRecursively();
    }
}
