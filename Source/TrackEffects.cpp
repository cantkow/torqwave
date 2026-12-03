#include "TrackEffects.h"
#include "BuiltInEffects.h"

namespace
{
    // Set while an effect is given a value from an envelope, so its echo isn't taken for a touch.
    thread_local bool followingEnvelope = false;

    template <size_t N>
    void release (std::array<std::unique_ptr<torq::AudioPluginInstance>, N>& copies)
    {
        for (auto& c : copies)
            if (c != nullptr)
                c->releaseResources();
    }
}

TrackEffects::~TrackEffects()
{
    cancelPendingUpdate();
    clear();
}

//==============================================================================
TrackEffects::Watcher::Watcher (TrackEffects& o, torq::AudioPluginInstance& p, torq::uint32 track, torq::uint32 slot,
                                const std::map<torq::String, torq::AudioProcessorParameter*>& parameters)
    : owner (o), plugin (p), builtIn (dynamic_cast<BuiltInEffects::BuiltInEffect*> (&p) != nullptr), trackId (track), slotId (slot)
{
    for (auto& [id, parameter] : parameters)
    {
        byIndex[parameter->getParameterIndex()] = { parameter, id };
        parameter->addListener (this);
    }

    plugin.addListener (this);
}

TrackEffects::Watcher::~Watcher()
{
    plugin.removeListener (this);

    for (auto& [index, entry] : byIndex)
        entry.first->removeListener (this);
}

void TrackEffects::Watcher::parameterValueChanged (int index, float value)
{
    if (followingEnvelope)
        return;

    // A built-in effect's value set on the message thread is somebody's doing (its window, a
    // preset, a kit), unless it is a saved state coming back. Other plug-ins send values here
    // for reasons of their own (meters, their own modulation), so only a gesture counts for them.
    if (builtIn && ! BuiltInEffects::BuiltInEffect::isRestoringState() && torq::MessageManager::existsAndIsCurrentThread())
        edited();

    report (ParameterTouch::Kind::change, index, value);
}

void TrackEffects::Watcher::parameterGestureChanged (int index, bool starting)
{
    edited();

    if (const auto found = byIndex.find (index); found != byIndex.end())
        report (starting ? ParameterTouch::Kind::begin : ParameterTouch::Kind::end, index, found->second.first->getValue());
}

void TrackEffects::Watcher::audioProcessorChanged (torq::AudioProcessor*, const ChangeDetails& details)
{
    if (builtIn && details.nonParameterStateChanged && ! BuiltInEffects::BuiltInEffect::isRestoringState())
        edited();
}

void TrackEffects::Watcher::edited()
{
    {
        const torq::SpinLock::ScopedLockType sl (owner.touchesLock);
        if (std::find (owner.editedTracks.begin(), owner.editedTracks.end(), trackId) == owner.editedTracks.end())
            owner.editedTracks.push_back (trackId);
    }
    owner.editWaiting.store (true);
    owner.triggerAsyncUpdate();
}

void TrackEffects::Watcher::report (ParameterTouch::Kind kind, int index, float value)
{
    const auto found = byIndex.find (index);

    if (found == byIndex.end())
        return;

    // Effects may report from any thread, the audio thread included: queue it briefly.
    {
        const torq::SpinLock::ScopedLockType sl (owner.touchesLock);
        owner.touches.push_back ({ kind, trackId, slotId, found->second.second, value });
    }

    owner.triggerAsyncUpdate();
}

void TrackEffects::handleAsyncUpdate()
{
    std::vector<ParameterTouch> pending;
    std::vector<torq::uint32> pendingEdited;

    {
        const torq::SpinLock::ScopedLockType sl (touchesLock);
        std::swap (pending, touches);
        std::swap (pendingEdited, editedTracks);
    }

    if (editWaiting.exchange (false))
    {
        if (onTrackEdited != nullptr && ! pendingEdited.empty())
            for (const auto tid : pendingEdited)
                onTrackEdited (tid);
        else if (onEdited != nullptr)
            onEdited();
    }

    if (onParameterTouched != nullptr)
        for (auto& t : pending)
            onParameterTouched (t);
}

void TrackEffects::setTouched (torq::uint32 trackId, torq::uint32 slotId, const torq::String& parameterId, bool isTouched)
{
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);

    if (isTouched)
        touched.insert ({ trackId, slotId, parameterId });
    else
        touched.erase ({ trackId, slotId, parameterId });
}

void TrackEffects::prepareSlot (Slot& slot) const
{
    prepareInstance (*slot.plugin);

    for (auto& c : slot.copies)
        if (c != nullptr)
            prepareInstance (*c);

    auto& p = *slot.plugin;
    slot.work.setSize (torq::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), maxBlock);
}

void TrackEffects::prepareInstance (torq::AudioPluginInstance& p) const
{
    p.enableAllBuses();

    // Stereo in and out where the plug-in takes it; otherwise whatever it has.
    if (p.getBusCount (true) > 0)
        p.setChannelLayoutOfBus (true, 0, torq::AudioChannelSet::stereo());
    if (p.getBusCount (false) > 0)
        p.setChannelLayoutOfBus (false, 0, torq::AudioChannelSet::stereo());

    p.setPlayHead (&head);
    p.setRateAndBufferSizeDetails (rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);
}

void TrackEffects::setTiming (const Metronome::TempoMap& map, bool playing)
{
    timing.emplace (map);
    timingPlays = playing;
}

void TrackEffects::SessionHead::set (const Metronome::TempoMap& map, torq::int64 at, bool plays, torq::int64 loopFrom, torq::int64 loopTo) noexcept
{
    frame.store (at, std::memory_order_relaxed);
    bpm.store (map.tempoAt (at), std::memory_order_relaxed);
    beatsPerBar.store (map.beatsPerBarAt (at), std::memory_order_relaxed);
    beats.store (map.beatPosition (at), std::memory_order_relaxed);
    barStart.store ((double) map.barStartBeat (map.barAt (at)), std::memory_order_relaxed);
    playing.store (plays, std::memory_order_relaxed);
    const bool isLoop = plays && loopTo > loopFrom;
    looping.store (isLoop, std::memory_order_relaxed);
    if (isLoop)
    {
        loopStartBeats.store (map.beatPosition (loopFrom), std::memory_order_relaxed);
        loopEndBeats.store (map.beatPosition (loopTo), std::memory_order_relaxed);
    }
}

torq::Optional<torq::AudioPlayHead::PositionInfo> TrackEffects::SessionHead::getPosition() const
{
    PositionInfo info;
    info.setTimeInSamples (frame.load (std::memory_order_relaxed));
    info.setIsPlaying (playing.load (std::memory_order_relaxed));
    info.setBpm (bpm.load (std::memory_order_relaxed));
    info.setTimeSignature (TimeSignature { beatsPerBar.load (std::memory_order_relaxed), 4 });
    info.setPpqPosition (beats.load (std::memory_order_relaxed));
    info.setPpqPositionOfLastBarStart (barStart.load (std::memory_order_relaxed));
    if (looping.load (std::memory_order_relaxed))
    {
        info.setIsLooping (true);
        info.setLoopPoints ({ loopStartBeats.load (std::memory_order_relaxed), loopEndBeats.load (std::memory_order_relaxed) });
    }
    return info;
}

int TrackEffects::copiesFor (torq::uint32 trackId) const
{
    const auto found = wide.find (trackId);
    return found == wide.end() ? 0 : found->second / 2 - 1;
}

TrackEffects::Copies TrackEffects::copiesOf (Slot& slot, int count) const
{
    Copies made;

    if (makeCopy == nullptr || count <= 0)
        return made;

    torq::MemoryBlock state;
    slot.plugin->getStateInformation (state);

    for (int i = 0; i < torq::jmin (count, (int) made.size()); ++i)
    {
        auto& c = made[(size_t) i];
        c = makeCopy (slot.plugin->getPluginDescription());

        if (c == nullptr)
            return {};

        c->setNonRealtime (slot.plugin->isNonRealtime());
        prepareInstance (*c);
        c->setStateInformation (state.getData(), (int) state.getSize());
    }

    return made;
}

void TrackEffects::install (torq::uint32 trackId, Slot* slot, Copies made)
{
    {
        const torq::ScopedLock sl (lock);
        const torq::ScopedLock sr (readers);
        const auto* chain = find (trackId);

        // Only if the slot is still there, on a 5.1 or 7.1 track as wide as the copies are made for.
        const auto count = (int) std::count_if (made.begin(), made.end(), [] (auto& c) { return c != nullptr; });

        if (chain != nullptr && copiesFor (trackId) == count
            && std::any_of (chain->begin(), chain->end(), [slot] (auto& s) { return s.get() == slot; }))
            std::swap (slot->copies, made);
    }

    release (made);
}

torq::StringArray TrackEffects::setWideChannels (const std::map<torq::uint32, int>& tracks)
{
    std::vector<std::tuple<torq::uint32, Slot*, int>> needed;
    std::vector<Copies> dropped;

    {
        const torq::ScopedLock sl (lock);
        const torq::ScopedLock sr (readers);
        wide = tracks;

        // A track whose width changed has its copies dropped and made again, as many as it needs.
        for (auto& [id, chain] : chains)
            for (auto& s : chain)
            {
                const auto want = copiesFor (id);
                const auto have = (int) std::count_if (s->copies.begin(), s->copies.end(), [] (auto& c) { return c != nullptr; });

                if (have != want && have != 0)
                    dropped.push_back (std::move (s->copies));

                if (want != 0 && have != want && ! isInstrument (*s->plugin))
                    needed.emplace_back (id, s.get(), want);
            }
    }

    for (auto& c : dropped)
        release (c);

    // Made here, off the lock; slots are added and removed only on this thread.
    torq::StringArray failed;

    for (auto& [id, slot, count] : needed)
    {
        auto made = copiesOf (*slot, count);

        if (made[0] == nullptr)
            failed.add (slot->plugin->getName());
        else
            install (id, slot, std::move (made));
    }

    return failed;
}

void TrackEffects::refreshCopies (const torq::AudioProcessor& processor)
{
    torq::uint32 trackId = 0;
    Slot* found = nullptr;
    int count = 0;

    {
        const torq::ScopedLock sl (readers);

        for (auto& [id, chain] : chains)
            for (auto& s : chain)
                if (s->plugin.get() == &processor && s->copies[0] != nullptr)
                {
                    trackId = id;
                    found = s.get();
                    count = copiesFor (id);
                }
    }

    if (found != nullptr)
        if (auto made = copiesOf (*found, count); made[0] != nullptr)
            install (trackId, found, std::move (made));
}

void TrackEffects::followParameters (torq::AudioPluginInstance& original, torq::AudioPluginInstance& copy)
{
    const auto& from = original.getParameters();
    const auto& to = copy.getParameters();

    for (int i = 0; i < torq::jmin (from.size(), to.size()); ++i)
        if (const auto value = from[i]->getValue(); ! torq::exactlyEqual (value, to[i]->getValue()))
            to[i]->setValue (value);
}

int TrackEffects::getNumCopies (torq::uint32 trackId, int slot) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);

    if (chain == nullptr || ! torq::isPositiveAndBelow (slot, (int) chain->size()))
        return 0;

    const auto& copies = (*chain)[(size_t) slot]->copies;
    return (int) std::count_if (copies.begin(), copies.end(), [] (auto& c) { return c != nullptr; });
}

void TrackEffects::prepare (double sampleRate)
{
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);
    rate = sampleRate;
    midi.ensureSize (256);
    missedLive.ensureSize (1024);
    missedLive.clear();

    for (auto& [id, chain] : chains)
        for (auto& slot : chain)
        {
            slot->plugin->releaseResources();
            release (slot->copies);
            prepareSlot (*slot);
        }
}

void TrackEffects::clear()
{
    std::map<torq::uint32, Chain> old;

    {
        const torq::ScopedLock sl (lock);
        const torq::ScopedLock sr (readers);
        std::swap (old, chains);
    }

    for (auto& [id, chain] : old)
        for (auto& slot : chain)
        {
            slot->plugin->releaseResources();
            release (slot->copies);
        }

    // An edit of what is now gone is not one of whatever comes next (another session).
    old.clear();
    editWaiting.store (false);
}

TrackEffects::Chain* TrackEffects::find (torq::uint32 trackId)
{
    const auto it = chains.find (trackId);
    return it != chains.end() ? &it->second : nullptr;
}

const TrackEffects::Chain* TrackEffects::find (torq::uint32 trackId) const
{
    const auto it = chains.find (trackId);
    return it != chains.end() ? &it->second : nullptr;
}

int TrackEffects::getNumSlots (torq::uint32 trackId) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    return chain != nullptr ? (int) chain->size() : 0;
}

torq::AudioPluginInstance* TrackEffects::getPlugin (torq::uint32 trackId, int slot) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    return chain != nullptr && torq::isPositiveAndBelow (slot, (int) chain->size()) ? (*chain)[(size_t) slot]->plugin.get() : nullptr;
}

bool TrackEffects::isBypassed (torq::uint32 trackId, int slot) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    return chain != nullptr && torq::isPositiveAndBelow (slot, (int) chain->size()) && (*chain)[(size_t) slot]->bypassed;
}

std::vector<torq::AudioPluginInstance*> TrackEffects::getAllPlugins() const
{
    const torq::ScopedLock sl (readers);
    std::vector<torq::AudioPluginInstance*> all;

    for (auto& [id, chain] : chains)
        for (auto& slot : chain)
            all.push_back (slot->plugin.get());

    return all;
}

std::map<torq::String, torq::AudioProcessorParameter*> TrackEffects::parametersById (torq::AudioPluginInstance& plugin)
{
    std::map<torq::String, torq::AudioProcessorParameter*> byId;

    for (auto* p : plugin.getParameters())
    {
        const auto* hosted = dynamic_cast<torq::HostedAudioProcessorParameter*> (p);
        const auto id = hosted != nullptr ? hosted->getParameterID() : torq::String();
        byId[id.isNotEmpty() ? id : torq::String (p->getParameterIndex())] = p;
    }

    return byId;
}

torq::uint32 TrackEffects::add (torq::uint32 trackId, std::unique_ptr<torq::AudioPluginInstance> plugin, torq::uint32 slotId)
{
    auto slot = std::make_unique<Slot>();
    slot->plugin = std::move (plugin);
    slot->thirdPartyEffect = ! isInstrument (*slot->plugin) && ! isMidiFx (*slot->plugin)
                             && slot->plugin->getPluginDescription().pluginFormatName != BuiltInEffects::formatName;
    slot->parameters = parametersById (*slot->plugin);

    // Prepared before it joins the chain, so the audio thread waits only for the insertion.
    // The rate changes only on this thread, so it needs no lock here.
    prepareSlot (*slot);
    int count = 0;

    {
        const torq::ScopedLock sl (readers);
        count = copiesFor (trackId);
    }

    const auto instrument = isInstrument (*slot->plugin);
    const auto midiFx = isMidiFx (*slot->plugin);

    if (count > 0 && ! instrument && ! midiFx)
        slot->copies = copiesOf (*slot, count);

    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);
    slot->id = slotId != 0 ? slotId : nextSlotId;
    nextSlotId = torq::jmax (nextSlotId, slot->id + 1);
    slot->watcher = std::make_unique<Watcher> (*this, *slot->plugin, trackId, slot->id, slot->parameters);
    const auto id = slot->id;
    auto& chain = chains[trackId];

    if (midiFx)
    {
        // Insert MIDI FX after existing MIDI FX and before any instrument/audio FX.
        auto pos = chain.begin();
        while (pos != chain.end() && isMidiFx (*(*pos)->plugin))
            ++pos;
        chain.insert (pos, std::move (slot));
    }
    else if (instrument)
    {
        // Insert instrument right after any leading MIDI FX.
        auto pos = chain.begin();
        while (pos != chain.end() && isMidiFx (*(*pos)->plugin))
            ++pos;
        chain.insert (pos, std::move (slot));
    }
    else
        chain.push_back (std::move (slot));

    return id;
}

bool TrackEffects::isMidiFx (const torq::AudioPluginInstance& p)
{
    return p.acceptsMidi() && p.producesMidi() && p.isMidiEffect() && ! p.getPluginDescription().isInstrument;
}

bool TrackEffects::isInstrument (const torq::AudioPluginInstance& p)
{
    return p.acceptsMidi() && p.getPluginDescription().isInstrument;
}

void TrackEffects::setMidiSources (const std::set<torq::uint32>& trackIds)
{
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);

    for (auto it = routes.begin(); it != routes.end();)
        it = trackIds.count (it->first) > 0 ? std::next (it) : routes.erase (it);

    for (auto id : trackIds)
        if (routes.count (id) == 0)
            routes[id].events.reserve (routedRoom);
}

bool TrackEffects::hasInstrument (torq::uint32 trackId)
{
    const torq::ScopedTryLock sl (lock);

    if (! sl.isLocked())
        return true;

    const auto* chain = find (trackId);
    return chain != nullptr && std::any_of (chain->begin(), chain->end(), [] (auto& s)
    {
        return isInstrument (*s->plugin) || isMidiFx (*s->plugin);
    });
}

torq::AudioPluginInstance* TrackEffects::getInstrument (torq::uint32 trackId) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    if (chain == nullptr)
        return nullptr;

    for (auto& s : *chain)
        if (isInstrument (*s->plugin))
            return s->plugin.get();

    for (auto& s : *chain)
        if (isMidiFx (*s->plugin))
            return s->plugin.get();

    return nullptr;
}

torq::uint32 TrackEffects::getSlotId (torq::uint32 trackId, int slot) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    return chain != nullptr && torq::isPositiveAndBelow (slot, (int) chain->size()) ? (*chain)[(size_t) slot]->id : 0;
}

torq::AudioPluginInstance* TrackEffects::findSlot (torq::uint32 trackId, torq::uint32 slotId) const
{
    const torq::ScopedLock sl (readers);

    if (const auto* chain = find (trackId))
        for (auto& s : *chain)
            if (s->id == slotId)
                return s->plugin.get();

    return nullptr;
}

std::unique_ptr<torq::AudioPluginInstance> TrackEffects::remove (torq::uint32 trackId, int index)
{
    std::unique_ptr<Slot> slot;

    {
        const torq::ScopedLock sl (lock);
        const torq::ScopedLock sr (readers);
        auto* chain = find (trackId);

        if (chain == nullptr || ! torq::isPositiveAndBelow (index, (int) chain->size()))
            return {};

        slot = std::move ((*chain)[(size_t) index]);
        chain->erase (chain->begin() + index);

        if (chain->empty())
            chains.erase (trackId);
    }

    slot->plugin->releaseResources();
    release (slot->copies);
    return std::move (slot->plugin);
}

std::unique_ptr<torq::AudioPluginInstance> TrackEffects::replace (torq::uint32 trackId, int index,
                                                                  std::unique_ptr<torq::AudioPluginInstance> plugin,
                                                                  torq::uint32* newSlotIdOut)
{
    auto slot = std::make_unique<Slot>();
    slot->plugin = std::move (plugin);
    slot->thirdPartyEffect = ! isInstrument (*slot->plugin) && ! isMidiFx (*slot->plugin)
                             && slot->plugin->getPluginDescription().pluginFormatName != BuiltInEffects::formatName;
    slot->parameters = parametersById (*slot->plugin);

    prepareSlot (*slot);
    int count = 0;

    {
        const torq::ScopedLock sl (readers);
        count = copiesFor (trackId);
    }

    const auto instrument = isInstrument (*slot->plugin);
    const auto midiFx = isMidiFx (*slot->plugin);

    if (count > 0 && ! instrument && ! midiFx)
        slot->copies = copiesOf (*slot, count);

    std::unique_ptr<Slot> oldSlot;

    {
        const torq::ScopedLock sl (lock);
        const torq::ScopedLock sr (readers);
        slot->id = nextSlotId++;
        slot->watcher = std::make_unique<Watcher> (*this, *slot->plugin, trackId, slot->id, slot->parameters);
        if (newSlotIdOut != nullptr)
            *newSlotIdOut = slot->id;

        auto& chain = chains[trackId];
        if (torq::isPositiveAndBelow (index, (int) chain.size())
            && ! isInstrument (*chain[(size_t) index]->plugin))
        {
            oldSlot = std::move (chain[(size_t) index]);
            chain[(size_t) index] = std::move (slot);
        }
        else
        {
            chain.push_back (std::move (slot));
        }
    }

    if (oldSlot != nullptr)
    {
        oldSlot->plugin->releaseResources();
        release (oldSlot->copies);
        return std::move (oldSlot->plugin);
    }

    return {};
}

void TrackEffects::setBypassed (torq::uint32 trackId, int index, bool bypassed)
{
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);

    if (auto* chain = find (trackId); chain != nullptr && torq::isPositiveAndBelow (index, (int) chain->size()))
    {
        auto& slot = *(*chain)[(size_t) index];

        // Coming back in, it starts from silence rather than from where it was left.
        if (slot.bypassed && ! bypassed)
        {
            slot.plugin->reset();

            for (auto& c : slot.copies)
                if (c != nullptr)
                    c->reset();
        }

        slot.bypassed = bypassed;
    }
}

void TrackEffects::move (torq::uint32 trackId, int from, int to)
{
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);
    auto* chain = find (trackId);

    if (chain == nullptr || ! torq::isPositiveAndBelow (from, (int) chain->size()) || ! torq::isPositiveAndBelow (to, (int) chain->size()))
        return;

    // An instrument stays first: it can't be moved, and nothing moves above it.
    if (isInstrument (*(*chain)[(size_t) from]->plugin) || (to == 0 && isInstrument (*chain->front()->plugin)))
        return;

    auto slot = std::move ((*chain)[(size_t) from]);
    chain->erase (chain->begin() + from);
    chain->insert (chain->begin() + to, std::move (slot));
}

int TrackEffects::latencyOf (const Chain& chain) const
{
    int total = 0;

    for (auto& slot : chain)
        if (! slot->bypassed)
            total += torq::jmax (0, slot->plugin->getLatencySamples());

    return total;
}

int TrackEffects::getChainLatency (torq::uint32 trackId) const
{
    const torq::ScopedLock sl (readers);
    const auto* chain = find (trackId);
    return chain != nullptr ? latencyOf (*chain) : 0;
}

std::unique_ptr<torq::XmlElement> TrackEffects::createXml (torq::uint32 trackId) const
{
    // Not while the track plays: some plug-ins can't save their state in the middle of a block.
    const torq::ScopedLock sl (lock);
    const torq::ScopedLock sr (readers);
    const auto* chain = find (trackId);

    if (chain == nullptr)
        return {};

    auto xml = std::make_unique<torq::XmlElement> ("EFFECTS");

    for (auto& s : *chain)
    {
        auto* slot = xml->createNewChildElement ("SLOT");
        slot->setAttribute ("bypassed", s->bypassed);
        slot->setAttribute ("id", (int) s->id);
        slot->addChildElement (s->plugin->getPluginDescription().createXml().release());

        torq::MemoryBlock state;
        s->plugin->getStateInformation (state);
        slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
    }

    return xml;
}

//==============================================================================
void TrackEffects::setLiveMidi (torq::uint32 trackId, const torq::MidiBuffer* block)
{
    liveMidi = block != nullptr && ! block->isEmpty() ? block : nullptr;
    liveTrack = trackId;
    liveFrom = 0;
}

void TrackEffects::setPreviewMidi (torq::uint32 trackId, const torq::MidiBuffer* block)
{
    previewMidi = block != nullptr && ! block->isEmpty() ? block : nullptr;
    previewTrack = trackId;
    previewFrom = 0;
}

bool TrackEffects::isActive (torq::uint32 trackId)
{
    const torq::ScopedTryLock sl (lock);

    // While the chain is being changed the track still counts as active, so it plays silence
    // rather than its dry signal.
    if (! sl.isLocked())
        return true;

    const auto* chain = find (trackId);
    return chain != nullptr && std::any_of (chain->begin(), chain->end(), [] (auto& s) { return ! s->bypassed; });
}

int TrackEffects::getLatency (torq::uint32 trackId)
{
    const torq::ScopedTryLock sl (lock);
    const auto* chain = sl.isLocked() ? find (trackId) : nullptr;
    return chain != nullptr ? latencyOf (*chain) : 0;
}

bool TrackEffects::takesSidechain (const torq::AudioPluginInstance& p)
{
    return p.getBusCount (true) > 1 && p.getChannelCountOfBus (true, 1) > 0;
}

bool TrackEffects::hasSidechain (torq::uint32 trackId, int slot) const
{
    const auto* plugin = getPlugin (trackId, slot);
    return plugin != nullptr && takesSidechain (*plugin);
}

int TrackEffects::getLatencyBefore (torq::uint32 trackId, torq::uint32 slotId)
{
    const torq::ScopedTryLock sl (lock);
    const auto* chain = sl.isLocked() ? find (trackId) : nullptr;

    if (chain == nullptr)
        return -1;

    int before = 0;

    for (auto& slot : *chain)
    {
        if (slot->id == slotId)
            return slot->bypassed || ! takesSidechain (*slot->plugin) ? -1 : before;

        if (! slot->bypassed)
            before += torq::jmax (0, slot->plugin->getLatencySamples());
    }

    return -1;
}

void TrackEffects::reset (torq::uint32 trackId)
{
    const torq::ScopedTryLock sl (lock);

    if (auto* chain = sl.isLocked() ? find (trackId) : nullptr)
        for (auto& slot : *chain)
        {
            slot->plugin->reset();
            slot->allOff = true;
            slot->heldOff = false;
            slot->notesEnded = notesEnded;

            // Some third-party VST3/AU effects (such as amp sims, cabinet convolvers, and multi-FX
            // racks like Guitar Rig) ignore setProcessing(0->1) / AudioUnitReset and retain stale
            // audio in internal delay/filter buffers. Feed silent blocks until output decays below
            // -100 dBFS (capped at 32 blocks) so restarting playback never emits a residual pop.
            auto flushSilent = [&] (torq::AudioPluginInstance& inst)
            {
                if (! slot->thirdPartyEffect || slot->work.getNumChannels() <= 0 || slot->work.getNumSamples() <= 0)
                    return;

                const int flushN = torq::jmin (512, slot->work.getNumSamples());
                torq::AudioBuffer<float> flushBuf (slot->work.getArrayOfWritePointers(), slot->work.getNumChannels(), flushN);
                torq::MidiBuffer emptyMidi;

                for (int b = 0; b < 32; ++b)
                {
                    flushBuf.clear();
                    inst.processBlock (flushBuf, emptyMidi);
                    if (flushBuf.getMagnitude (0, flushN) < 1.0e-5f)
                        break;
                }
            };

            flushSilent (*slot->plugin);

            for (auto& c : slot->copies)
                if (c != nullptr)
                {
                    c->reset();
                    flushSilent (*c);
                }
        }
}

void TrackEffects::endHeldNotes (torq::uint32 trackId)
{
    const torq::ScopedTryLock sl (lock);

    if (auto* chain = sl.isLocked() ? find (trackId) : nullptr)
        for (auto& slot : *chain)
            slot->heldOff = true;
}

void TrackEffects::process (const SessionTrack& track, torq::int64 frame, torq::AudioBuffer<float>& buffer, int numFrames,
                            const std::vector<SessionMixer::KeyAudio>& keys)
{
    const torq::ScopedTryLock sl (lock);
    auto* chain = sl.isLocked() ? find (track.id) : nullptr;

    if (chain == nullptr)
    {
        if (! sl.isLocked())
            lockedOut.fetch_add (1, std::memory_order_relaxed);

        // Locked out: this block's live messages for the track wait for its next one.
        if (! sl.isLocked() && liveMidi != nullptr && track.id == liveTrack)
        {
            if (missedTrack != track.id)
                missedLive.clear();

            missedTrack = track.id;

            for (const auto meta : *liveMidi)
                if (meta.samplePosition >= liveFrom && meta.samplePosition < liveFrom + numFrames)
                    missedLive.addEvent (meta.getMessage(), 0);

            liveFrom += numFrames;
        }

        if (! sl.isLocked() && previewMidi != nullptr && track.id == previewTrack)
        {
            if (missedPreviewTrack != track.id)
                missedPreview.clear();

            missedPreviewTrack = track.id;

            for (const auto meta : *previewMidi)
                if (meta.samplePosition >= previewFrom && meta.samplePosition < previewFrom + numFrames)
                    missedPreview.addEvent (meta.getMessage(), 0);

            previewFrom += numFrames;
        }

        buffer.clear (0, numFrames);
        return;
    }

    // Multichannel tracks (5.1/7.1) and multichannel/spatial masters (up to 9.1.6 = 16 ch) process
    // as stereo pairs: L R, C LFE, ... using copies configured via setWideChannels().
    const auto foundWide = wide.find (track.id);
    const auto wideCh = track.isWide() ? track.wideChannels() : (foundWide != wide.end() ? foundWide->second : 2);
    const auto pairs = wideCh > 2 && buffer.getNumChannels() >= wideCh ? wideCh / 2 : 1;

    // Steps line up with session time, so the result doesn't depend on how the mix is split into blocks.
    // In Off, the parameters keep their settings.
    const auto automated = track.readsAutomation() && std::any_of (track.effectEnvelopes.begin(), track.effectEnvelopes.end(), [chain] (const EffectEnvelope& e)
    {
        return std::any_of (chain->begin(), chain->end(), [&e] (auto& s) { return s->id == e.slotId && ! s->bypassed; });
    });

    const auto modulated = std::any_of (track.modulators.begin(), track.modulators.end(), [chain] (const TrackModulator& m)
    {
        return m.enabled && m.targetSlotId != 0 && m.targetParameterId.isNotEmpty()
               && std::any_of (chain->begin(), chain->end(), [&m] (auto& s) { return s->id == m.targetSlotId && ! s->bypassed; });
    });

    const auto stepped = automated || modulated;

    // Gathers this step's incoming MIDI (reset/held offs, clip notes, live MIDI, routed MIDI) into `midi`.
    const auto gatherMidi = [&] (Slot& leadSlot, int n, torq::int64 at)
    {
        midi.clear();

        const auto wasReset = leadSlot.allOff.exchange (false);
        const auto playEnded = leadSlot.notesEnded != notesEnded;
        leadSlot.notesEnded = notesEnded;

        if (wasReset || playEnded)
        {
            for (int channel = 0; channel < 16; ++channel)
                for (int pitch = 0; pitch < 128; ++pitch)
                    if (leadSlot.held[(size_t) channel][(size_t) pitch])
                        midi.addEvent (torq::MidiMessage::noteOff (channel + 1, pitch), 0);

            midi.addEvent (torq::MidiMessage::allNotesOff (1), 0);
            midi.addEvent (torq::MidiMessage::allSoundOff (1), 0);
        }
        else if (leadSlot.heldOff.exchange (false))
        {
            for (int channel = 0; channel < 16; ++channel)
                for (int pitch = 0; pitch < 128; ++pitch)
                    if (leadSlot.held[(size_t) channel][(size_t) pitch])
                        midi.addEvent (torq::MidiMessage::noteOff (channel + 1, pitch), 0);
        }

        if (clipNotes && ! playEnded)
        {
            if (soloPatternId != 0 && patternState != nullptr)
            {
                if (const auto* pat = patternState->findPattern (soloPatternId))
                    if (const auto* ch = pat->findChannel (track.id); ch != nullptr && ! ch->muted)
                    {
                        const auto patLen = pat->lengthFrames (patternState->tempoMap());
                        NoteClip::addMidiFrom (pat->id, 0, 0, patLen, patLen, ch->channel, ch->notes, ch->lanes, at, n, midi);
                    }
            }
            else
            {
                const bool patternSolo = patternState != nullptr && patternState->anyPatternSolo();

                // When a Pattern Track is soloed, silence standalone Piano Roll clips so only the
                // soloed Pattern Track(s) drive the session's instruments.
                if (! patternSolo)
                    for (auto& clip : track.noteClips)
                        if (! clip.muted && ! clip.isPattern())
                            clip.addMidi (at, n, midi);

                if (patternState != nullptr && ! patternState->patterns.empty())
                {
                    for (auto& hostTrack : patternState->tracks)
                    {
                        if (patternState->isMuted (hostTrack))
                            continue;

                        if (patternSolo && (! hostTrack.isPattern || ! patternState->isSoloed (hostTrack)))
                            continue;

                        for (auto& clip : hostTrack.noteClips)
                            if (! clip.muted && clip.isPattern())
                                if (const auto* pat = patternState->findPattern (clip.patternId))
                                    if (const auto* ch = pat->findChannel (track.id); ch != nullptr && ! ch->muted)
                                        NoteClip::addMidiFrom (clip.id, clip.position, clip.offset, clip.length, clip.loopLength,
                                                               ch->channel, ch->notes, ch->lanes, at, n, midi);
                    }
                }
            }
        }

        if (track.id == missedTrack && ! missedLive.isEmpty())
        {
            for (const auto meta : missedLive)
                midi.addEvent (meta.getMessage(), 0);

            missedLive.clear();
        }

        if (liveMidi != nullptr && track.id == liveTrack)
        {
            for (const auto meta : *liveMidi)
                if (meta.samplePosition >= liveFrom && meta.samplePosition < liveFrom + n)
                    midi.addEvent (meta.getMessage(), meta.samplePosition - liveFrom);

            liveFrom += n;
        }

        if (track.id == missedPreviewTrack && ! missedPreview.isEmpty())
        {
            for (const auto meta : missedPreview)
                midi.addEvent (meta.getMessage(), 0);

            missedPreview.clear();
        }

        if (previewMidi != nullptr && track.id == previewTrack)
        {
            for (const auto meta : *previewMidi)
                if (meta.samplePosition >= previewFrom && meta.samplePosition < previewFrom + n)
                    midi.addEvent (meta.getMessage(), meta.samplePosition - previewFrom);

            previewFrom += n;
        }

        if (track.midiFromTrackId != 0)
            if (const auto found = routes.find (track.midiFromTrackId); found != routes.end())
            {
                auto& events = found->second.events;
                auto kept = events.begin();

                for (auto& e : events)
                {
                    if (e.frame >= at + n)
                        *kept++ = e;
                    else if (e.frame >= at - routedLate)
                        midi.addEvent (e.bytes, e.size, (int) torq::jmax ((torq::int64) 0, e.frame - at));
                }

                events.erase (kept, events.end());
            }
    };

    const auto recordHeld = [] (Slot& s, const torq::MidiBuffer& buf)
    {
        for (const auto meta : buf)
        {
            const auto m = meta.getMessage();
            auto& held = s.held[(size_t) torq::jlimit (0, 15, m.getChannel() - 1)];

            if (m.isNoteOn())
                held.set ((size_t) m.getNoteNumber());
            else if (m.isNoteOff())
                held.reset ((size_t) m.getNoteNumber());
            else if (m.isAllNotesOff() || m.isAllSoundOff())
                held.reset();
        }
    };

    const auto publishRoutedMidi = [&] (torq::int64 at, int n)
    {
        if (const auto found = routes.find (track.id); found != routes.end())
        {
            auto& routed = found->second;

            if (at != routed.nextFrame)
                routed.events.clear();

            routed.nextFrame = at + n;

            for (const auto meta : midi)
                if (meta.numBytes <= 3 && routed.events.size() < routed.events.capacity())
                {
                    Routed::Event e;
                    e.frame = at + meta.samplePosition;
                    e.size = meta.numBytes;
                    std::memcpy (e.bytes, meta.data, (size_t) meta.numBytes);
                    routed.events.push_back (e);
                }
        }
    };

    // One plug-in over one pair of the buffer's channels, from `first`; `at` is the session frame
    // of the audio it is given (what its notes, if it is an instrument, are taken at).
    const auto run = [&] (torq::AudioPluginInstance& p, Slot& s, int first, int done, int n, torq::int64 at, bool midiPrepared)
    {
        if (timing.has_value())
            head.set (*timing, at, timingPlays, loopStartFrame, loopEndFrame);

        torq::AudioBuffer<float> work (s.work.getArrayOfWritePointers(), s.work.getNumChannels(), n);
        work.clear();
        const auto ins = torq::jmin (2, torq::jmax (1, p.getBusCount (true) > 0 ? p.getChannelCountOfBus (true, 0) : 0));

        // Live MIDI FX: transforms `midi` in place before any downstream MIDI FX or instrument.
        if (isMidiFx (p))
        {
            if (! midiPrepared)
                gatherMidi (s, n, at);

            p.processBlock (work, midi);
            recordHeld (s, midi);
            return;
        }

        // An instrument: receives the track's (possibly MIDI-FX-transformed) MIDI and adds its audio.
        if (isInstrument (p))
        {
            if (! midiPrepared)
                gatherMidi (s, n, at);

            recordHeld (s, midi);
            p.processBlock (work, midi);
            const auto outs = p.getTotalNumOutputChannels();

            if (p.producesMidi())
                publishRoutedMidi (at, n);

            if (outs > 0)
            {
                buffer.addFrom (first, done, work, 0, 0, n);
                buffer.addFrom (first + 1, done, work, outs >= 2 ? 1 : 0, 0, n);
            }

            return;
        }

        // The key, if the slot has one, into the sidechain input (a mono one gets the average).
        if (takesSidechain (p))
        {
            const auto key = std::find_if (keys.begin(), keys.end(), [&s] (auto& k) { return k.slotId == s.id; });

            if (key != keys.end() && key->audio != nullptr)
            {
                const auto firstKey = p.getChannelIndexInProcessBlockBuffer (true, 1, 0);
                const auto count = p.getChannelCountOfBus (true, 1);

                if (count == 1)
                {
                    work.addFrom (firstKey, 0, *key->audio, 0, done, n, 0.5f);
                    work.addFrom (firstKey, 0, *key->audio, 1, done, n, 0.5f);
                }
                else
                {
                    work.copyFrom (firstKey, 0, *key->audio, 0, done, n);
                    work.copyFrom (firstKey + 1, 0, *key->audio, 1, done, n);
                }
            }
        }

        // A mono input gets the average of the two sides.
        work.copyFrom (0, 0, buffer, first, done, n);

        if (ins == 1)
        {
            work.addFrom (0, 0, buffer, first + 1, done, n);
            work.applyGain (0, 0, n, 0.5f);
        }
        else
        {
            work.copyFrom (1, 0, buffer, first + 1, done, n);
        }

        midi.clear();
        p.processBlock (work, midi);

        // A mono output plays on both sides.
        const auto outs = p.getTotalNumOutputChannels();
        buffer.copyFrom (first, done, work, 0, 0, n);
        buffer.copyFrom (first + 1, done, work, outs >= 2 ? 1 : 0, 0, n);
    };

    for (int done = 0; done < numFrames;)
    {
        auto n = torq::jmin (maxBlock, numFrames - done);
        const auto at = frame + done;
        auto stepStart = at;

        if (stepped)
        {
            const auto into = (int) (((stepStart % automationStep) + automationStep) % automationStep);
            stepStart -= into;
            n = torq::jmin (n, automationStep - into);
        }

        // Pre-compute track peak for any audio envelope follower modulator this step.
        float trackPeak = 0.0f;
        if (modulated)
            for (int ch = 0; ch < torq::jmin (2, buffer.getNumChannels()); ++ch)
                trackPeak = torq::jmax (trackPeak, buffer.getMagnitude (ch, done, n));

        // Effects earlier in the chain delay the audio, so each one is working on audio from
        // that much earlier, and its parameters follow their envelopes from there.
        torq::int64 delayed = 0;
        bool midiPrepared = false;
        bool sawMidiFx = false;
        bool sawInstrument = false;
        torq::int64 midiAt = at;

        for (auto& s : *chain)
        {
            if (s->bypassed)
                continue;

            if (automated)
                for (auto& e : track.effectEnvelopes)
                    if (e.slotId == s->id)
                        if (const auto found = s->parameters.find (e.parameterId); found != s->parameters.end())
                            if (touched.empty() || touched.count ({ track.id, s->id, e.parameterId }) == 0)
                            {
                                const auto v = e.envelope.valueAt (stepStart - delayed);
                                s->modBase[e.parameterId] = v;
                                const torq::ScopedValueSetter<bool> following (followingEnvelope, true);
                                found->second->setValue (v);
                            }

            if (modulated)
            {
                auto& rt = modRuntimes[track.id];
                const auto atFrame = stepStart - delayed;

                for (size_t mi = 0; mi < track.modulators.size() && mi < (size_t) TrackModulators::Runtime::maxModulators; ++mi)
                {
                    const auto& mod = track.modulators[mi];
                    if (! mod.enabled || mod.targetSlotId != s->id || mod.targetParameterId.isEmpty())
                        continue;

                    const auto found = s->parameters.find (mod.targetParameterId);
                    if (found == s->parameters.end())
                        continue;

                    if (! touched.empty() && touched.count ({ track.id, s->id, mod.targetParameterId }) > 0)
                    {
                        s->modBase[mod.targetParameterId] = found->second->getValue();
                        continue;
                    }

                    auto baseIt = s->modBase.find (mod.targetParameterId);
                    if (baseIt == s->modBase.end())
                        baseIt = s->modBase.emplace (mod.targetParameterId, found->second->getValue()).first;

                    float modSignal = 0.0f;
                    if (mod.kind == TrackModulator::Kind::lfo)
                    {
                        double cyclePhase = 0.0;
                        if (mod.sync && timing.has_value())
                            cyclePhase = (double) timing->beatAt (atFrame) / torq::jmax (0.0625, mod.divisionBeats);
                        else
                            cyclePhase = ((double) atFrame / torq::jmax (1.0, rate)) * mod.rateHz;

                        modSignal = TrackModulators::evaluateLfo (mod, cyclePhase);
                    }
                    else
                    {
                        modSignal = rt.advanceFollower ((int) mi, mod, trackPeak, rate, n);
                    }

                    const auto modulatedVal = torq::jlimit (0.0f, 1.0f, baseIt->second + modSignal * mod.amount);
                    const torq::ScopedValueSetter<bool> following (followingEnvelope, true);
                    found->second->setValue (modulatedVal);
                }
            }

            // The audio going into this slot is from `before` frames earlier than the chain's input.
            const auto before = delayed;
            delayed += torq::jmax (0, s->plugin->getLatencySamples());

            // A built-in effect that can link them all (the compressor and the limiter) hears them as one.
            if (pairs > 1)
                if (auto* builtIn = dynamic_cast<BuiltInEffects::BuiltInEffect*> (s->plugin.get()))
                {
                    torq::AudioBuffer<float> all (buffer.getArrayOfWritePointers(), 2 * pairs, done, n);

                    if (builtIn->processLinked (all))
                        continue;
                }

            const auto slotMidiFx = isMidiFx (*s->plugin);
            const auto slotInst = isInstrument (*s->plugin);
            if (slotMidiFx || slotInst)
            {
                if (! midiPrepared)
                {
                    gatherMidi (*s, n, at - before);
                    midiPrepared = true;
                    midiAt = at - before;
                }
                if (slotMidiFx) sawMidiFx = true;
                if (slotInst) sawInstrument = true;
            }

            // An instrument or MIDI FX runs once on the first pair only.
            const auto runPairs = (slotInst || slotMidiFx) ? 1 : pairs;

            for (int pair = 0; pair < runPairs; ++pair)
            {
                auto* p = pair == 0 ? s->plugin.get() : s->copies[(size_t) pair - 1].get();

                if (p == nullptr)
                {
                    buffer.clear (2 * pair, done, n);
                    buffer.clear (2 * pair + 1, done, n);
                    continue;
                }

                if (pair > 0)
                    followParameters (*s->plugin, *p);

                run (*p, *s, 2 * pair, done, n, at - before, midiPrepared);
            }
        }

        // If the track ran MIDI FX with no downstream instrument, publish its transformed MIDI for midiFromTrackId.
        if (sawMidiFx && ! sawInstrument)
            publishRoutedMidi (midiAt, n);

        done += n;
    }
}
