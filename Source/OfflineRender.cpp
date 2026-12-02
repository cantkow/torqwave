#include "OfflineRender.h"
#include "PreviousName.h"
#include "AudioEdits.h"
#include "TrackEffects.h"
#include "BuiltInEffects.h"

namespace OfflineRender
{
bool runOnMessageThreadForPlugin (bool isBuiltIn, std::function<void()> fn)
{
    if (! fn)
        return true;

    if (isBuiltIn || torq::MessageManager::existsAndIsCurrentThread())
    {
        fn();
        return true;
    }

    struct Sync
    {
        std::function<void()> task;
        std::atomic<bool> done { false };
        std::atomic<bool> started { false };
        std::atomic<bool> abandoned { false };
        std::mutex mtx;
        std::condition_variable cv;
    };

    auto sync = std::make_shared<Sync>();
    sync->task = std::move (fn);

    torq::MessageManager::callAsync ([sync]
    {
        bool expected = false;
        if (sync->abandoned.load (std::memory_order_acquire)
            || ! sync->started.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
            return;

        sync->task();
        sync->task = {};

        {
            std::lock_guard<std::mutex> lock (sync->mtx);
            sync->done.store (true, std::memory_order_release);
        }
        sync->cv.notify_all();
    });

    std::unique_lock<std::mutex> lock (sync->mtx);
    while (! sync->done.load (std::memory_order_acquire))
    {
        sync->cv.wait_for (lock, std::chrono::milliseconds (20));
        if (sync->done.load (std::memory_order_acquire))
            break;

        const bool jobExit = []
        {
            if (auto* j = torq::ThreadPoolJob::getCurrentThreadPoolJob())
                return j->shouldExit();
            return false;
        }();
        const bool threadExit = []
        {
            if (auto* t = torq::Thread::getCurrentThread())
                return t->threadShouldExit();
            return false;
        }();
        if (jobExit || threadExit || tq::MessageLoop::instance().quitRequested())
        {
            // Only abandon if the message thread has not already started executing the task
            // (so we never destroy stack references held by `task` while it runs).
            if (! sync->started.load (std::memory_order_acquire))
            {
                sync->abandoned.store (true, std::memory_order_release);
                if (! sync->started.load (std::memory_order_acquire))
                    return false;
            }
        }
    }

    return true;
}

namespace
{
    constexpr int blockSize = 1024;

    struct Slot
    {
        std::unique_ptr<torq::AudioPluginInstance> plugin;
        torq::String name;
    };
}

namespace
{
    /** Runs `audio` (one or two channels) through one plug-in in place, lined up for its latency.
        progress gets 0..1 through it. */
    torq::String runThrough (Slot& slot, double sampleRate, torq::AudioBuffer<float>& audio, const std::function<bool (float)>& progress)
    {
        auto& plugin = *slot.plugin;
        plugin.enableAllBuses();
        plugin.setNonRealtime (true);
        plugin.setRateAndBufferSizeDetails (sampleRate, blockSize);
        plugin.prepareToPlay (sampleRate, blockSize);

        const auto docChannels = audio.getNumChannels();
        const auto numFrames = audio.getNumSamples();
        const auto ins  = plugin.getTotalNumInputChannels();
        const auto mainIns = plugin.getBusCount (true) > 0 ? plugin.getChannelCountOfBus (true, 0) : 0;   // a sidechain input stays silent
        const auto outs = plugin.getTotalNumOutputChannels();
        const auto latency = torq::jmax (0, plugin.getLatencySamples());

        if (outs == 0)
        {
            plugin.releaseResources();
            return slot.name + " has no audio outputs.";
        }

        // Feed the audio followed by `latency` frames of silence, and drop the first `latency`
        // output frames, so the result is time-aligned with the input.
        torq::AudioBuffer<float> work (torq::jmax (ins, outs), blockSize);
        torq::AudioBuffer<float> result (docChannels, numFrames);
        torq::MidiBuffer midi;
        const auto totalIn = (torq::int64) numFrames + latency;

        for (torq::int64 pos = 0; pos < totalIn; pos += blockSize)
        {
            const auto count = (int) torq::jmin ((torq::int64) blockSize, totalIn - pos);
            work.clear();

            // Input: the audio's channels mapped onto the plug-in's inputs.
            if (mainIns > 0 && pos < numFrames)
            {
                const auto available = (int) torq::jmin ((torq::int64) count, (torq::int64) numFrames - pos);
                torq::AudioBuffer<float> chunk (docChannels, available);

                for (int ch = 0; ch < docChannels; ++ch)
                    chunk.copyFrom (ch, 0, audio, ch, (int) pos, available);

                const auto fitted = AudioEdits::matchChannels (chunk, mainIns);

                for (int ch = 0; ch < mainIns; ++ch)
                    work.copyFrom (ch, 0, fitted, ch, 0, available);
            }

            torq::AudioBuffer<float> view (work.getArrayOfWritePointers(), work.getNumChannels(), count);
            midi.clear();
            plugin.processBlock (view, midi);

            // Output: the plug-in's outputs mapped back to the audio's channels, skipping latency.
            const auto outStart = pos - latency;
            const auto skip = (int) torq::jmax ((torq::int64) 0, -outStart);
            const auto writeFrom = torq::jmax ((torq::int64) 0, outStart);
            const auto toWrite = (int) torq::jmin ((torq::int64) count - skip, (torq::int64) numFrames - writeFrom);

            if (toWrite > 0)
            {
                torq::AudioBuffer<float> produced (outs, toWrite);

                for (int ch = 0; ch < outs; ++ch)
                    produced.copyFrom (ch, 0, work, ch, skip, toWrite);

                const auto fitted = AudioEdits::matchChannels (produced, docChannels);

                for (int ch = 0; ch < docChannels; ++ch)
                    result.copyFrom (ch, (int) writeFrom, fitted, ch, 0, toWrite);
            }

            if (progress != nullptr && ! progress ((float) (pos + count) / (float) totalIn))
            {
                plugin.releaseResources();
                return "Cancelled.";
            }
        }

        plugin.releaseResources();
        audio = std::move (result);
        return {};
    }

    /** Runs all of `audio`'s channels through a built-in effect that links them (as the rack plays
        them through it), in place and lined up for its latency. False, with nothing done, when the
        effect can't link them; error says why it stopped otherwise. */
    bool runLinked (Slot& slot, double sampleRate, torq::AudioBuffer<float>& audio, const std::function<bool (float)>& progress, torq::String& error)
    {
        auto* effect = dynamic_cast<BuiltInEffects::BuiltInEffect*> (slot.plugin.get());

        if (effect == nullptr || ! effect->linksChannels() || audio.getNumChannels() > BuiltInEffects::BuiltInEffect::mostLinkedChannels)
            return false;

        effect->enableAllBuses();
        effect->setNonRealtime (true);
        effect->setRateAndBufferSizeDetails (sampleRate, blockSize);
        effect->prepareToPlay (sampleRate, blockSize);

        const auto channels = audio.getNumChannels();
        const auto numFrames = audio.getNumSamples();
        const auto latency = torq::jmax (0, effect->getLatencySamples());
        const auto totalIn = (torq::int64) numFrames + latency;
        torq::AudioBuffer<float> work (channels, blockSize), result (channels, numFrames);

        for (torq::int64 pos = 0; pos < totalIn; pos += blockSize)
        {
            const auto count = (int) torq::jmin ((torq::int64) blockSize, totalIn - pos);
            work.clear();

            if (pos < numFrames)
                for (int ch = 0; ch < channels; ++ch)
                    work.copyFrom (ch, 0, audio, ch, (int) pos, (int) torq::jmin ((torq::int64) count, (torq::int64) numFrames - pos));

            torq::AudioBuffer<float> view (work.getArrayOfWritePointers(), channels, count);

            if (! effect->processLinked (view))
            {
                effect->releaseResources();
                return false;
            }

            const auto outStart = pos - latency;
            const auto skip = (int) torq::jmax ((torq::int64) 0, -outStart);
            const auto writeFrom = torq::jmax ((torq::int64) 0, outStart);
            const auto toWrite = (int) torq::jmin ((torq::int64) count - skip, (torq::int64) numFrames - writeFrom);

            for (int ch = 0; toWrite > 0 && ch < channels; ++ch)
                result.copyFrom (ch, (int) writeFrom, work, ch, skip, toWrite);

            if (progress != nullptr && ! progress ((float) (pos + count) / (float) totalIn))
            {
                effect->releaseResources();
                error = "Cancelled.";
                return true;
            }
        }

        effect->releaseResources();
        audio = std::move (result);
        return true;
    }
}

torq::String processThroughRack (const torq::XmlElement& rackXml,
                                 torq::AudioPluginFormatManager& formats,
                                 double sampleRate,
                                 torq::AudioBuffer<float>& audio,
                                 const std::function<bool (float)>& progress)
{
    std::vector<Slot> slots;

    // Some plug-ins must be destroyed on the message thread, so hand them over when we're done.
    const torq::ScopeGuard destroyOnMessageThread { [&slots]
    {
        auto doomed = std::make_shared<std::vector<Slot>> (std::move (slots));
        torq::MessageManager::callAsync ([doomed] { doomed->clear(); });
    } };

    std::vector<const torq::XmlElement*> wanted;

    for (auto* slotXml : rackXml.getChildWithTagNameIterator ("SLOT"))
        if (! slotXml->getBoolAttribute ("bypassed"))
            wanted.push_back (slotXml);

    // The rack is stereo: the channels go through it two at a time (L R, C LFE, Ls Rs for 5.1),
    // a mono file or a last odd channel alone, each group through plug-ins of its own; a built-in
    // effect that links channels (the compressor, the limiter) takes them all at once.
    const auto docChannels = audio.getNumChannels();
    const auto numFrames = audio.getNumSamples();
    const auto groups = torq::jmax (1, (docChannels + 1) / 2);
    slots.reserve (wanted.size() * (size_t) groups);   // create hands out pointers into it

    const auto create = [&] (const torq::XmlElement& slotXml, torq::String& error) -> Slot*
    {
        torq::PluginDescription description;

        if (auto* d = slotXml.getChildByName ("PLUGIN"); d == nullptr || ! description.loadFromXml (*d))
        {
            error = "The rack has a slot without a plug-in description.";
            return nullptr;
        }

        PreviousName::upgrade (description);

        const bool isBuiltIn = description.pluginFormatName == BuiltInEffects::formatName;
        std::unique_ptr<torq::AudioPluginInstance> plugin;
        const bool ran = runOnMessageThreadForPlugin (isBuiltIn, [&]
        {
            plugin = formats.createPluginInstance (description, sampleRate, blockSize, error);

            if (plugin == nullptr)
                return;

            if (auto* stateXml = slotXml.getChildByName ("STATE"))
            {
                torq::MemoryBlock state;

                if (state.fromBase64Encoding (stateXml->getAllSubText()))
                    plugin->setStateInformation (state.getData(), (int) state.getSize());
            }
        });

        if (! ran)
        {
            error = "Cancelled.";
            return nullptr;
        }

        if (plugin == nullptr)
        {
            error = description.name + ": " + (error.isNotEmpty() ? error : torq::String ("could not be created."));
            return nullptr;
        }

        slots.push_back ({ std::move (plugin), description.name });
        return &slots.back();
    };

    for (size_t index = 0; index < wanted.size(); ++index)
    {
        const auto step = (float) index, steps = (float) wanted.size();
        torq::String error;
        auto* first = create (*wanted[index], error);

        if (first == nullptr)
            return error;

        if (docChannels > 2)
        {
            const auto linked = runLinked (*first, sampleRate, audio, [&progress, step, steps] (float through)
                                           {
                                               return progress == nullptr || progress ((step + through) / steps);
                                           }, error);

            if (error.isNotEmpty())
                return error;

            if (linked)
                continue;
        }

        torq::AudioBuffer<float> result (docChannels, numFrames);

        for (int group = 0; group < groups; ++group)
        {
            const auto from = 2 * group, count = torq::jmin (2, docChannels - from);
            torq::AudioBuffer<float> part (count, numFrames);

            for (int ch = 0; ch < count; ++ch)
                part.copyFrom (ch, 0, audio, from + ch, 0, numFrames);

            auto* slot = group == 0 ? first : create (*wanted[index], error);

            if (slot == nullptr)
                return error;

            if (const auto failed = runThrough (*slot, sampleRate, part, [&progress, step, steps, group, groups] (float through)
                                                {
                                                    return progress == nullptr || progress ((step + ((float) group + through) / (float) groups) / steps);
                                                });
                failed.isNotEmpty())
                return failed;

            for (int ch = 0; ch < count; ++ch)
                result.copyFrom (from + ch, 0, part, ch, 0, numFrames);
        }

        audio = std::move (result);
    }

    return {};
}

torq::String loadTrackEffects (const std::map<torq::uint32, std::unique_ptr<torq::XmlElement>>& effects,
                               torq::AudioPluginFormatManager& formats,
                               double sampleRate,
                               TrackEffects& into)
{
    torq::StringArray errors;
    into.prepare (sampleRate);
    into.makeCopy = [&formats, sampleRate] (const torq::PluginDescription& d)
    {
        const bool isBuiltIn = d.pluginFormatName == BuiltInEffects::formatName;
        std::unique_ptr<torq::AudioPluginInstance> copy;
        runOnMessageThreadForPlugin (isBuiltIn, [&]
        {
            torq::String error;
            copy = formats.createPluginInstance (d, sampleRate, TrackEffects::maxBlock, error);

            if (copy != nullptr)
                copy->setNonRealtime (true);
        });
        return copy;
    };

    for (auto& [trackId, xml] : effects)
    {
        if (xml == nullptr)
            continue;

        for (auto* slotXml : xml->getChildWithTagNameIterator ("SLOT"))
        {
            torq::PluginDescription description;

            if (auto* d = slotXml->getChildByName ("PLUGIN"); d == nullptr || ! description.loadFromXml (*d))
            {
                errors.add ("A track effect is missing its plug-in description.");
                continue;
            }

            PreviousName::upgrade (description);

            const bool isBuiltIn = description.pluginFormatName == BuiltInEffects::formatName;
            torq::String error;
            bool created = false;
            const bool ran = runOnMessageThreadForPlugin (isBuiltIn, [&]
            {
                auto plugin = formats.createPluginInstance (description, sampleRate, TrackEffects::maxBlock, error);

                if (plugin == nullptr)
                    return;

                created = true;
                // State after preparing, as the live chains are restored.
                auto* instance = plugin.get();
                instance->setNonRealtime (true);
                into.add (trackId, std::move (plugin), (torq::uint32) slotXml->getIntAttribute ("id"));
                into.setBypassed (trackId, into.getNumSlots (trackId) - 1, slotXml->getBoolAttribute ("bypassed"));

                if (auto* stateXml = slotXml->getChildByName ("STATE"))
                {
                    torq::MemoryBlock state;

                    if (state.fromBase64Encoding (stateXml->getAllSubText()))
                        instance->setStateInformation (state.getData(), (int) state.getSize());
                }

                into.refreshCopies (*instance);
            });

            if (! ran)
            {
                errors.add ("Cancelled.");
                return errors.joinIntoString ("\n");
            }

            if (! created)
                errors.add (description.name + ": " + (error.isNotEmpty() ? error : torq::String ("could not be created.")));
        }
    }

    return errors.joinIntoString ("\n");
}

bool mixSession (const SessionState& state, torq::Range<torq::int64> range, torq::AudioBuffer<float>& dest,
                 SessionMixer::Inserts* inserts, const std::function<bool (float)>& progress)
{
    const auto total = (int) range.getLength();
    dest.setSize (state.masterChannels(), total);

    SessionMixer::Buffers buffers;
    buffers.reserve (blockSize);
    buffers.surroundChannel = 2;     // a 5.1 or 7.1 master's channels in file order
    buffers.interfaceChannel = -1;   // the mix alone

    if (inserts != nullptr)
    {
        inserts->setWideChannels (SessionMixer::wideChannels (state));
        SessionMixer::prime (state, range.getStart(), buffers, *inserts);
    }

    for (int done = 0; done < total; done += blockSize)
    {
        const auto count = torq::jmin (blockSize, total - done);
        SessionMixer::render (state, range.getStart() + done, dest, done, count, buffers, inserts);

        if (progress != nullptr && ! progress ((float) (done + count) / (float) total))
            return false;
    }

    return true;
}
}
