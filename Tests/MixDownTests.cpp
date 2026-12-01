// The mixdown must be the mix playback makes, so mixes are compared bit for bit.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include "../Source/AudioFileIO.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/OfflineRender.h"
#include "../Source/TrackEffects.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "MixDownTests.h"

namespace
{
    using TestUtils::check;
    using TestPlugins::DelayPlugin;

    constexpr double rate = 48000.0;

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

    /** A mono and a stereo track, a volume envelope, and a bus the first sends to. */
    SessionState session()
    {
        SessionState s;
        s.sampleRate = rate;

        for (int t = 0; t < 2; ++t)
        {
            auto& track = s.addTrack();
            track.pan = t == 0 ? -0.4f : 0.2f;
            track.gainDb = t == 0 ? -2.0f : 1.5f;

            SessionClip c;
            c.id = s.nextId++;
            c.audio = noise (t == 0 ? 1 : 2, 9000, 31 + t);
            c.position = t == 0 ? 100 : 1500;
            c.length = c.audio->getNumFrames();
            c.fadeIn = 300;
            c.fadeOut = 500;
            track.clips.push_back (c);
        }

        const auto bus = s.addBus().id;
        SessionEdits::setSend (s, s.tracks[0].id, { bus, -6.0f, false });
        SessionEdits::setEnvelope (s, s.tracks[1].id, AutomationParameter::volume, { { { 2000, -20.0f }, { 8000, 3.0f } } });
        return s;
    }

    /** Playback's mix: frames [start, start + frames) in blocks of blockSize, primed for start. */
    torq::AudioBuffer<float> play (const SessionState& s, torq::int64 start, int frames, int blockSize, SessionMixer::Inserts* inserts)
    {
        torq::AudioBuffer<float> out (2, frames);
        SessionMixer::Buffers buffers;
        buffers.reserve (blockSize);

        if (inserts != nullptr)
            SessionMixer::prime (s, start, buffers, *inserts);

        for (int p = 0; p < frames; p += blockSize)
            SessionMixer::render (s, start + p, out, p, torq::jmin (blockSize, frames - p), buffers, inserts);

        return out;
    }

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (a.getSample (ch, i) != b.getSample (ch, i))
                    return false;

        return true;
    }

    /** Runs fn on a background thread with the message loop going, as the app's jobs do. */
    void inBackground (const std::function<void()>& fn)
    {
        std::atomic<bool> done { false };
        std::thread thread ([&] { fn(); done = true; });
        TestUtils::runUntil ([&] { return done.load(); }, 60000);
        thread.join();
    }

    torq::AudioPluginFormat* findFormat (AudioEngine& engine, const torq::String& name)
    {
        for (auto* f : engine.pluginFormatManager.getFormats())
            if (f->getName() == name)
                return f;

        return nullptr;
    }
}

void runMixDownTests (AudioEngine& engine)
{
    const auto s = session();
    const auto length = s.getLength();
    const auto first = s.tracks[0].id, second = s.tracks[1].id, bus = s.tracks[2].id;

    // Without effects: the whole session, as playback mixes it.
    {
        torq::AudioBuffer<float> mix;
        const auto ok = OfflineRender::mixSession (s, { 0, length }, mix, nullptr, {});
        check (ok && mix.getNumChannels() == 2 && mix.getNumSamples() == (int) length && same (mix, play (s, 0, (int) length, 512, nullptr)),
               "mixdown: the whole session (" + torq::String (length) + " frames) is playback's mix bit for bit");
    }

    // The master track: the whole mix through its effects, then its volume, in playback and the
    // mixdown alike. At 0 dB without effects it changes nothing.
    {
        torq::AudioBuffer<float> plain;
        OfflineRender::mixSession (s, { 0, length }, plain, nullptr, {});
        const auto peakOf = [] (const torq::AudioBuffer<float>& b)
        {
            return torq::jmax (b.getMagnitude (0, 0, b.getNumSamples()), b.getMagnitude (1, 0, b.getNumSamples()));
        };

        auto withMaster = s;
        const auto masterId = withMaster.addMaster().id;
        torq::AudioBuffer<float> unity;
        OfflineRender::mixSession (withMaster, { 0, length }, unity, nullptr, {});

        auto quieter = withMaster;
        quieter.tracks.back().gainDb = -6.0f;
        torq::AudioBuffer<float> down, wantDown;
        OfflineRender::mixSession (quieter, { 0, length }, down, nullptr, {});
        wantDown.makeCopyOf (plain);
        wantDown.applyGain (torq::Decibels::decibelsToGain (-6.0f, -150.0f));

        check (same (unity, plain) && same (down, wantDown),
               "master track: at 0 dB with no effects the mix is as it was, bit for bit; at -6 dB it is the mix times that gain, bit for bit");

        // Its volume envelope: a dip in the middle, the same in playback (blocks of 256) and the mixdown.
        auto faded = withMaster;
        SessionEdits::setEnvelope (faded, masterId, AutomationParameter::volume, { { { 3000, 0.0f }, { 4000, -30.0f }, { 6000, -30.0f }, { 7000, 0.0f } } });
        torq::AudioBuffer<float> fadedMix;
        OfflineRender::mixSession (faded, { 0, length }, fadedMix, nullptr, {});
        const auto dip = torq::jmax (fadedMix.getMagnitude (0, 4200, 1600), fadedMix.getMagnitude (1, 4200, 1600));
        const auto plainDip = torq::jmax (plain.getMagnitude (0, 4200, 1600), plain.getMagnitude (1, 4200, 1600));
        check (same (fadedMix, play (faded, 0, (int) length, 256, nullptr)) && std::abs (torq::Decibels::gainToDecibels (dip / plainDip) + 30.0f) < 0.01f
                   && fadedMix.getSample (0, 1000) == plain.getSample (0, 1000),
               "master track: its volume envelope plays and mixes down sample for sample alike, 30 dB down in the dip and untouched before it");

        // A limiter on it, then -6 dB: the volume comes after the effects, so the peak is 6 dB under the ceiling.
        auto limited = quieter;
        TrackEffects effects;
        effects.prepare (rate);
        auto limiter = std::make_unique<BuiltInEffects::LimiterProcessor>();
        Dynamics::Limiter settings;
        settings.ceilingDb = -12.0;
        limiter->setSettings (settings);
        effects.add (masterId, std::move (limiter));
        torq::AudioBuffer<float> limitedMix;
        OfflineRender::mixSession (limited, { 0, length }, limitedMix, &effects, {});
        const auto ceiling = torq::Decibels::decibelsToGain (-18.0f) * 1.0001f;
        check (peakOf (plain) > torq::Decibels::decibelsToGain (-12.0f) && peakOf (limitedMix) <= ceiling && peakOf (limitedMix) > torq::Decibels::decibelsToGain (-19.0f),
               "master track: a limiter at -12 dB and the volume at -6 dB bring the mix's peak from " + torq::String (torq::Decibels::gainToDecibels (peakOf (plain)), 1)
                   + " to " + torq::String (torq::Decibels::gainToDecibels (peakOf (limitedMix)), 1) + " dB: the volume comes after the effects");

        // Latency on it is made up: a pure 700-frame delay leaves the mix as it was, from the start
        // and from part way in, and so does one on a bus feeding it.
        TrackEffects delayed;
        delayed.prepare (rate);
        delayed.add (masterId, std::make_unique<DelayPlugin> (700, 1.0f));
        delayed.add (s.tracks[2].id, std::make_unique<DelayPlugin> (300, 1.0f));
        torq::AudioBuffer<float> delayedMix, part;
        OfflineRender::mixSession (withMaster, { 0, length }, delayedMix, &delayed, {});
        OfflineRender::mixSession (withMaster, { 2345, length }, part, &delayed, {});
        torq::AudioBuffer<float> plainPart (2, (int) length - 2345);

        for (int ch = 0; ch < 2; ++ch)
            plainPart.copyFrom (ch, 0, plain, ch, 2345, (int) length - 2345);

        check (same (delayedMix, plain) && same (part, plainPart) && same (play (withMaster, 0, (int) length, 333, &delayed), plain),
               "master track: 700 frames of latency on it (and 300 on a bus) are made up, in playback and the mixdown, from the start and part way in");

        // An effect's parameter automated on it: the same in playback and the mixdown, and heard.
        TrackEffects gained, gainedLive;
        torq::uint32 slot = 0;

        for (auto* e : { &gained, &gainedLive })
        {
            e->prepare (rate);
            slot = e->add (masterId, std::make_unique<TestPlugins::GainPlugin>());
        }

        auto automated = withMaster;
        SessionEdits::setEnvelope (automated, masterId, AutomationTarget::effect (slot, "gain"), { { { 500, 0.1f }, { 8000, 0.9f } } });
        torq::AudioBuffer<float> automatedMix;
        OfflineRender::mixSession (automated, { 0, length }, automatedMix, &gained, {});
        check (same (automatedMix, play (automated, 0, (int) length, 256, &gainedLive)) && ! same (automatedMix, plain),
               "master track: an automated effect parameter on it plays and mixes down sample for sample alike");

        // A 5.1 session: the master's volume acts on all six channels.
        auto wide = withMaster;
        wide.surround = true;
        auto wideDown = wide;
        wideDown.tracks.back().gainDb = -6.0f;
        torq::AudioBuffer<float> widePlain, wideMix;
        OfflineRender::mixSession (wide, { 0, length }, widePlain, nullptr, {});
        OfflineRender::mixSession (wideDown, { 0, length }, wideMix, nullptr, {});
        widePlain.applyGain (torq::Decibels::decibelsToGain (-6.0f, -150.0f));
        check (wideMix.getNumChannels() == 6 && same (wideMix, widePlain),
               "master track: in a 5.1 session its volume acts on all six channels, bit for bit");
    }

    // With latent effects on a track and the bus, from part way in: primed, so it is in time.
    {
        TrackEffects live, offline;

        for (auto* e : { &live, &offline })
        {
            e->prepare (rate);
            e->add (first, std::make_unique<DelayPlugin> (300, 0.5f));
            e->add (bus, std::make_unique<DelayPlugin> (700, 1.0f));
            e->add (second, std::make_unique<DelayPlugin> (55, 2.0f));
        }

        const torq::Range<torq::int64> range { 2345, length + 4000 };
        torq::AudioBuffer<float> mix;
        OfflineRender::mixSession (s, range, mix, &offline, {});
        const auto whole = play (s, 0, (int) range.getEnd(), 256, &live);
        torq::AudioBuffer<float> expected (2, (int) range.getLength());

        for (int ch = 0; ch < 2; ++ch)
            expected.copyFrom (ch, 0, whole, ch, (int) range.getStart(), (int) range.getLength());

        check (same (mix, expected), "mixdown: a range with 300, 700 and 55 frames of effect latency matches playback from the start");

        auto cancelled = 0;
        const auto ok = OfflineRender::mixSession (s, range, mix, &offline, [&] (float p) { ++cancelled; return p < 0.5f; });
        check (! ok && cancelled > 1, "mixdown: progress can cancel it part way");
    }

    // Fresh effects from a session's saved chains: Apple's AUDelay, a bypassed copy, and one that can't load.
    if (auto* au = findFormat (engine, "AudioUnit"))
    {
        torq::OwnedArray<torq::PluginDescription> types;
        au->findAllTypesForFile (types, "AudioUnit:Effects/aufx,dely,appl");

        if (types.size() == 1)
        {
            std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> chains;
            auto xml = std::make_unique<torq::XmlElement> ("EFFECTS");

            for (auto bypassed : { false, true })
            {
                auto* slot = xml->createNewChildElement ("SLOT");
                slot->setAttribute ("bypassed", bypassed);
                slot->setAttribute ("id", bypassed ? 12 : 11);
                slot->addChildElement (types[0]->createXml().release());
            }

            torq::PluginDescription missing;
            missing.name = "Missing Effect";
            missing.pluginFormatName = "VST3";
            missing.fileOrIdentifier = "/nonexistent/Missing Effect.vst3";
            xml->createNewChildElement ("SLOT")->addChildElement (missing.createXml().release());
            chains[first] = std::move (xml);

            auto effects = std::make_unique<TrackEffects>();
            torq::String errors;
            torq::AudioBuffer<float> mix;
            inBackground ([&]
            {
                errors = OfflineRender::loadTrackEffects (chains, engine.pluginFormatManager, rate, *effects);
                OfflineRender::mixSession (s, { 0, length }, mix, effects.get(), {});
            });

            auto* plugin = effects->getPlugin (first, 0);
            check (effects->getNumSlots (first) == 2 && ! effects->isBypassed (first, 0) && effects->isBypassed (first, 1)
                       && plugin != nullptr && plugin->isNonRealtime(),
                   "mixdown: fresh effects load in order with their bypass, set for offline processing");
            check (errors.contains ("Missing Effect") && ! errors.containsChar ('\n'),
                   "mixdown: an effect that can't load is named and left out (" + errors + ")");
            check (! same (mix, play (s, 0, (int) length, 512, nullptr)), "mixdown: the loaded delay is heard in the mix");

            // The saved slot ids are kept, so envelopes on the effects' parameters find them: one
            // on each of AUDelay's parameters, from its lowest value to its highest, changes the mix.
            check (effects->getSlotId (first, 0) == 11 && effects->getSlotId (first, 1) == 12,
                   "mixdown: fresh effects keep their saved slot ids");

            auto automated = s;
            const auto parameters = TrackEffects::parametersById (*plugin);

            for (auto& [id, parameter] : parameters)
                SessionEdits::setEnvelope (automated, first, AutomationTarget::effect (11, id), { { { 0, 0.0f }, { length, 1.0f } } });

            torq::AudioBuffer<float> automatedMix;
            inBackground ([&] { OfflineRender::mixSession (automated, { 0, length }, automatedMix, effects.get(), {}); });
            check (! parameters.empty() && ! same (automatedMix, mix),
                   "mixdown: envelopes on AUDelay's " + torq::String ((int) parameters.size()) + " parameters change the mix");
        }
    }

    // To a file: 32-bit float keeps the mix exactly.
    {
        torq::AudioBuffer<float> mix;
        OfflineRender::mixSession (s, { 0, length }, mix, nullptr, {});
        const auto file = torq::File::createTempFile (".wav");
        const auto error = AudioFileIO::save (*AudioEdits::fromBuffer (torq::AudioBuffer<float> (mix)), rate, file, 32, engine.formatManager);
        const auto loaded = AudioFileIO::load (file, engine.formatManager);
        torq::AudioBuffer<float> back;

        if (loaded.snapshot != nullptr)
        {
            back.setSize (loaded.snapshot->getNumChannels(), (int) loaded.snapshot->getNumFrames());
            loaded.snapshot->read (back, 0, 0, back.getNumSamples());
        }

        check (error.isEmpty() && loaded.sampleRate == rate && same (back, mix), "mixdown: written as 32-bit float WAV and read back bit for bit");
        file.deleteFile();
    }
}
