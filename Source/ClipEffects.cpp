#include "ClipEffects.h"
#include "AudioEdits.h"
#include "OfflineRender.h"
#include "TempoFollow.h"
#include "TimeStretch.h"

namespace ClipEffects
{
namespace
{
    torq::String address (const AudioDocument::Snapshot& s)
    {
        return torq::String::toHexString ((torq::pointer_sized_int) s.get());
    }

    std::unique_ptr<torq::XmlElement> parse (const torq::String& chain)
    {
        auto xml = chain.isNotEmpty() ? torq::parseXML (chain) : nullptr;
        return xml != nullptr && xml->hasTagName ("TORQWAVE_RACK") ? std::move (xml) : std::make_unique<torq::XmlElement> ("TORQWAVE_RACK");
    }

    torq::String text (const torq::XmlElement& rack)
    {
        return rack.getNumChildElements() > 0 ? rack.toString (torq::XmlElement::TextFormat().singleLine().withoutHeader()) : torq::String();
    }

    torq::XmlElement* slotAt (torq::XmlElement& rack, int index)
    {
        return torq::isPositiveAndBelow (index, rack.getNumChildElements()) ? rack.getChildElement (index) : nullptr;
    }
}

torq::String key (const SessionState& s, const SessionClip& c)
{
    if (! c.effects.isOn() || c.audio == nullptr)
        return {};

    torq::String k;
    k << torq::String (s.sampleRate, 1) << " st" << torq::String (c.effects.semitones, 6)
      << " fx" << torq::String::toHexString (c.effects.chain.hashCode64()) << ":" << c.effects.chain.length()
      << " n" << c.length;

    if (c.comp.empty() || c.takes.empty())
    {
        k << " a" << address (c.audio) << "@" << c.offset;
        return k;
    }

    // A comp: every take where it lies against take 0, the comp and its crossfades, from the
    // take-0 frame where the clip starts.
    k << " z" << c.takeZeroFrame (c.position) << " f" << c.compFade;

    for (auto& t : c.takes)
        k << " t" << address (t.audio) << "@" << t.shift;

    for (auto& seg : c.comp)
        k << " c" << seg.from << ":" << seg.take;

    return k;
}

bool isStale (const SessionState& s, const SessionClip& c)
{
    return c.effects.isOn() && c.audio != nullptr && (c.effects.rendered == nullptr || c.effects.renderedFor != key (s, c));
}

void dropStale (SessionState& s)
{
    for (auto& t : s.tracks)
        for (auto& c : t.clips)
            if (c.effects.rendered != nullptr && (! c.effects.isOn() || c.effects.renderedFor != key (s, c)))
            {
                c.effects.rendered = nullptr;
                c.effects.renderedFor = {};
            }
}

AudioDocument::Snapshot render (const SessionState& s, const SessionClip& c, torq::AudioPluginFormatManager& formats, torq::String& error,
                                const std::function<bool (float)>& progress)
{
    error = {};
    const auto dry = c.comp.empty() || c.takes.empty() ? SessionEdits::playedPart (c, c.audio) : SessionEdits::compAudio (c);

    if (dry == nullptr || ! c.effects.isOn())
        return nullptr;

    torq::AudioBuffer<float> audio (dry->getNumChannels(), (int) dry->getNumFrames());
    dry->read (audio, 0, 0, audio.getNumSamples());

    // The pitch first, then the chain, each its share of the progress.
    const auto shifting = ! torq::exactlyEqual (c.effects.semitones, 0.0);
    const auto chained = c.effects.chain.isNotEmpty();
    const auto pitchShare = shifting && chained ? 0.5f : 1.0f;

    if (shifting)
    {
        audio = TimeStretch::shiftPitch (audio, c.effects.semitones, s.sampleRate, [&progress, pitchShare] (float p)
        {
            return progress == nullptr || progress (pitchShare * p);
        });

        if (audio.getNumSamples() != dry->getNumFrames())
            return nullptr;
    }

    if (chained)
    {
        const auto rack = parse (c.effects.chain);
        const auto from = shifting ? pitchShare : 0.0f;
        error = OfflineRender::processThroughRack (*rack, formats, s.sampleRate, audio, [&progress, from] (float p)
        {
            return progress == nullptr || progress (from + (1.0f - from) * p);
        });

        if (error == "Cancelled.")
            error = {};

        if (error.isNotEmpty() || audio.getNumSamples() != dry->getNumFrames())
            return nullptr;
    }

    if (progress != nullptr && ! progress (1.0f))
        return nullptr;

    return AudioEdits::fromBuffer (std::move (audio));
}

torq::String renderAll (SessionState& s, torq::AudioPluginFormatManager& formats)
{
    torq::StringArray errors;

    for (auto& t : s.tracks)
        for (auto& c : t.clips)
            if (isStale (s, c))
            {
                torq::String error;

                if (auto audio = render (s, c, formats, error))
                {
                    c.effects.rendered = std::move (audio);
                    c.effects.renderedFor = key (s, c);
                }
                else if (error.isNotEmpty())
                {
                    errors.add (c.name + ": " + error);
                }
            }

    return errors.joinIntoString ("\n");
}

//==============================================================================
std::vector<Slot> slotsOf (const torq::String& chain)
{
    std::vector<Slot> slots;
    const auto rack = parse (chain);

    for (auto* slot : rack->getChildWithTagNameIterator ("SLOT"))
    {
        Slot s;

        if (auto* d = slot->getChildByName ("PLUGIN"))
            s.plugin.loadFromXml (*d);

        s.name = s.plugin.name.isNotEmpty() ? s.plugin.name : torq::String ("Unknown effect");
        s.bypassed = slot->getBoolAttribute ("bypassed");
        slots.push_back (std::move (s));
    }

    return slots;
}

torq::String withSlot (const torq::String& chain, const torq::PluginDescription& plugin, const torq::MemoryBlock& state)
{
    auto rack = parse (chain);
    rack->setAttribute ("version", 1);
    auto* slot = rack->createNewChildElement ("SLOT");
    slot->setAttribute ("bypassed", false);
    slot->addChildElement (plugin.createXml().release());

    if (state.getSize() > 0)
        slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());

    return text (*rack);
}

torq::String withoutSlot (const torq::String& chain, int index)
{
    auto rack = parse (chain);

    if (auto* slot = slotAt (*rack, index))
        rack->removeChildElement (slot, true);

    return text (*rack);
}

torq::String withBypass (const torq::String& chain, int index, bool bypassed)
{
    auto rack = parse (chain);

    if (auto* slot = slotAt (*rack, index))
        slot->setAttribute ("bypassed", bypassed);

    return text (*rack);
}

torq::String withState (const torq::String& chain, int index, const torq::MemoryBlock& state)
{
    auto rack = parse (chain);

    if (auto* slot = slotAt (*rack, index))
    {
        slot->deleteAllChildElementsWithTagName ("STATE");

        if (state.getSize() > 0)
            slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
    }

    return text (*rack);
}

torq::String withMove (const torq::String& chain, int from, int to)
{
    auto rack = parse (chain);
    const auto count = rack->getNumChildElements();

    if (! torq::isPositiveAndBelow (from, count) || ! torq::isPositiveAndBelow (to, count) || from == to)
        return text (*rack);

    std::vector<std::unique_ptr<torq::XmlElement>> slots;

    while (rack->getNumChildElements() > 0)
    {
        auto* first = rack->getChildElement (0);
        rack->removeChildElement (first, false);
        slots.emplace_back (first);
    }

    auto moving = std::move (slots[(size_t) from]);
    slots.erase (slots.begin() + from);
    slots.insert (slots.begin() + to, std::move (moving));

    for (auto& slot : slots)
        rack->addChildElement (slot.release());

    return text (*rack);
}

torq::MemoryBlock stateOf (const torq::String& chain, int index)
{
    const auto rack = parse (chain);
    torq::MemoryBlock state;

    if (auto* slot = slotAt (*rack, index))
        if (auto* stateXml = slot->getChildByName ("STATE"))
            state.fromBase64Encoding (stateXml->getAllSubText());

    return state;
}

torq::String describe (const SessionClip::Effects& e)
{
    torq::StringArray parts;

    if (! torq::exactlyEqual (e.semitones, 0.0))
        parts.add ((e.semitones > 0.0 ? "+" : "") + torq::String (e.semitones, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " st");

    for (auto& slot : slotsOf (e.chain))
        parts.add (slot.bypassed ? slot.name + " (off)" : slot.name);

    return parts.joinIntoString (", ");
}

//==============================================================================
Renderer::Renderer (Session& s, torq::AudioPluginFormatManager& f) : torq::Thread ("Clip effects"), session (s), formats (f)
{
    session.addChangeListener (this);
    startThread (torq::Thread::Priority::low);
    look();
}

Renderer::~Renderer()
{
    session.removeChangeListener (this);
    signalThreadShouldExit();
    work.signal();
    stopThread (10000);
}

void Renderer::whenDone (std::function<void()> then)
{
    if (then == nullptr)
        return;

    waiting.push_back (std::move (then));
    look();
}

bool Renderer::isUpToDate() const
{
    const auto state = session.getState();

    for (auto& t : state->tracks)
        for (auto& c : t.clips)
            if (isStale (*state, c) && failed.count (key (*state, c)) == 0)
                return false;

    return true;
}

void Renderer::changeListenerCallback (torq::ChangeBroadcaster*)
{
    look();
}

void Renderer::look()
{
    const auto state = session.getState();
    std::optional<SessionState> next;
    std::vector<Job> wanting;
    std::set<torq::String> keys;

    for (size_t t = 0; t < state->tracks.size(); ++t)
        for (size_t i = 0; i < state->tracks[t].clips.size(); ++i)
        {
            const auto& c = state->tracks[t].clips[i];

            if (! isStale (*state, c))
                continue;

            const auto k = key (*state, c);

            if (failed.count (k) > 0)
                continue;

            const auto found = std::find_if (kept.begin(), kept.end(), [&k] (auto& e) { return e.key == k; });

            if (found == kept.end())
            {
                // A clip still being stretched to the tempo is rendered once it has been.
                if (! TempoFollow::isStale (*state, c) && keys.insert (k).second)
                    wanting.push_back ({ state, c.id, k });
                else
                    keys.insert (k);

                continue;
            }

            if (! next.has_value())
                next = *state;

            auto& clip = next->tracks[t].clips[i];
            clip.effects.rendered = found->render;
            clip.effects.renderedFor = k;
        }

    {
        const torq::ScopedLock sl (lock);

        // The one being rendered goes on if it is still wanted.
        wanting.erase (std::remove_if (wanting.begin(), wanting.end(), [this] (auto& j) { return j.key == working; }), wanting.end());
        jobs = std::move (wanting);
        wanted = keys;
    }

    if (! keys.empty())
        work.signal();

    // In place of the state as it is: not a step of its own, and nothing new to save.
    if (next.has_value())
        session.refresh (std::move (*next));

    // Everything rendered: what was waiting for it goes ahead (once each).
    if (! waiting.empty() && isUpToDate())
    {
        auto now = std::move (waiting);
        waiting.clear();

        for (auto& then : now)
            then();
    }
}

void Renderer::run()
{
    while (! threadShouldExit())
    {
        work.wait (-1);

        for (;;)
        {
            Job job;

            {
                const torq::ScopedLock sl (lock);

                if (jobs.empty())
                {
                    working = {};
                    break;
                }

                job = jobs.front();
                jobs.erase (jobs.begin());
                working = job.key;
            }

            const auto where = job.state->findClip (job.clipId);

            if (! where.has_value())
                continue;

            const auto& clip = job.state->tracks[(size_t) where->first].clips[(size_t) where->second];
            torq::String error;

            // Stops when no clip wants this any more.
            auto audio = render (*job.state, clip, formats, error, [this, &job] (float)
            {
                const torq::ScopedLock sl (lock);
                return ! threadShouldExit() && wanted.count (job.key) > 0;
            });

            if (threadShouldExit())
                return;

            if (audio == nullptr && error.isEmpty())
                continue;

            torq::MessageManager::callAsync ([safe = torq::WeakReference<Renderer> (this), k = job.key, audio, error, from = job.state,
                                              name = clip.name]
            {
                auto* r = safe.get();

                if (r == nullptr)
                    return;

                if (audio == nullptr)
                {
                    r->failed.insert (k);

                    if (r->onFailed != nullptr)
                        r->onFailed (name, error);
                }
                else
                {
                    r->kept.push_back ({ k, audio, from });

                    if (r->kept.size() > 16)
                        r->kept.erase (r->kept.begin());
                }

                r->look();
            });
        }
    }
}
}
