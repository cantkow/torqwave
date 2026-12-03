#include "SequencePreview.h"
#include "AudioEngine.h"
#include "BuiltInEffects.h"
#include "OfflineRender.h"
#include "SequenceLibrary.h"
#include "TrackEffects.h"

namespace
{
    bool isDrumSequence (const SequenceFile::Sequence& q) noexcept
    {
        return q.role.equalsIgnoreCase ("Drums") || q.channel == 10;
    }

    bool isDrumTrackTarget (const SessionTrack* track, const torq::AudioPluginInstance* instrument)
    {
        if (track == nullptr || instrument == nullptr)
            return false;
        if (track->drumGrid)
            return true;
        const auto desc = instrument->getPluginDescription();
        return desc.fileOrIdentifier == BuiltInEffects::basicDrumsId
            || desc.name.containsIgnoreCase ("Drum")
            || instrument->getName().containsIgnoreCase ("Drum");
    }

    bool trackHasActiveSongNotes (const SessionState& session, torq::uint32 trackId, torq::uint32 soloPatternId)
    {
        const auto* track = session.findTrack (trackId);
        if (track == nullptr || session.isMuted (*track))
            return false;

        if (soloPatternId != 0)
        {
            if (const auto* pat = session.findPattern (soloPatternId))
                if (const auto* ch = pat->findChannel (trackId); ch != nullptr && ! ch->muted)
                    return ! ch->notes.empty() || ! ch->lanes.empty();
            return false;
        }

        const bool patternSolo = session.anyPatternSolo();
        if (! patternSolo)
        {
            for (const auto& clip : track->noteClips)
                if (! clip.muted && ! clip.isPattern() && (! clip.notes.empty() || ! clip.lanes.empty()))
                    return true;
        }

        for (const auto& hostTrack : session.tracks)
        {
            if (session.isMuted (hostTrack))
                continue;
            if (patternSolo && (! hostTrack.isPattern || ! session.isSoloed (hostTrack)))
                continue;
            for (const auto& clip : hostTrack.noteClips)
                if (! clip.muted && clip.isPattern())
                    if (const auto* pat = session.findPattern (clip.patternId))
                        if (const auto* ch = pat->findChannel (trackId); ch != nullptr && ! ch->muted)
                            if (! ch->notes.empty() || ! ch->lanes.empty())
                                return true;
        }

        return false;
    }
}

//==============================================================================
/** The rendered pass, looped, after a wait of `delay` frames. Set and cleared on the message thread;
    the audio thread only reads, and plays silence for a block while it is being swapped. */
class SequencePreview::Loop final : public torq::AudioSource
{
public:
    void prepareToPlay (int, double) override {}
    void releaseResources() override {}

    void set (std::shared_ptr<const torq::AudioBuffer<float>> b, torq::int64 delay)
    {
        const torq::SpinLock::ScopedLockType sl (lock);
        buffer = std::move (b);
        position = -delay;
    }

    void clear()
    {
        std::shared_ptr<const torq::AudioBuffer<float>> old;
        {
            const torq::SpinLock::ScopedLockType sl (lock);
            old = std::move (buffer);
        }
    }

    void getNextAudioBlock (const torq::AudioSourceChannelInfo& info) override
    {
        info.clearActiveBufferRegion();
        const torq::SpinLock::ScopedTryLockType sl (lock);

        if (! sl.isLocked() || buffer == nullptr || buffer->getNumSamples() == 0 || buffer->getNumChannels() == 0)
            return;

        const auto length = (torq::int64) buffer->getNumSamples();

        for (int i = 0; i < info.numSamples;)
        {
            if (position < 0)
            {
                const auto wait = (int) torq::jmin (-position, (torq::int64) (info.numSamples - i));
                position += wait;
                i += wait;
                continue;
            }

            const auto at = (int) (position % length);
            const auto n = torq::jmin (info.numSamples - i, (int) length - at);

            for (int ch = 0; ch < torq::jmin (2, info.buffer->getNumChannels()); ++ch)
                info.buffer->addFrom (ch, info.startSample + i, *buffer, torq::jmin (ch, buffer->getNumChannels() - 1), at, n);

            position += n;
            i += n;
        }
    }

private:
    torq::SpinLock lock;
    std::shared_ptr<const torq::AudioBuffer<float>> buffer;
    torq::int64 position = 0;
};

//==============================================================================
SequencePreview::SequencePreview (AudioEngine& e) : engine (e), loop (std::make_unique<Loop>())
{
    player.setSource (loop.get());
    engine.deviceManager.addAudioCallback (&player);
}

SequencePreview::~SequencePreview()
{
    engine.getPreviewMidi().stop();
    renderer.removeAllJobs (true, 20000);
    cancelPendingUpdate();
    engine.deviceManager.removeAudioCallback (&player);
    player.setSource (nullptr);
}

torq::AudioSource& SequencePreview::getSource()
{
    return *loop;
}

torq::int64 SequencePreview::framesToNextBar (const Metronome::TempoMap& map, torq::int64 frame)
{
    const auto bar = map.barAt (frame);
    const auto start = map.barFrame (bar);
    return start == frame ? 0 : map.barFrame (bar + 1) - frame;
}

torq::String SequencePreview::render (const SequenceFile::Sequence& q, double tempo, int beatsPerBar, double sampleRate,
                                      torq::AudioPluginFormatManager& formats, torq::AudioBuffer<float>& out)
{
    return render (std::vector<SequenceFile::Sequence> { q }, tempo, beatsPerBar, sampleRate, formats, out);
}

torq::String SequencePreview::render (const std::vector<SequenceFile::Sequence>& all, double tempo, int beatsPerBar, double sampleRate,
                                      torq::AudioPluginFormatManager& formats, torq::AudioBuffer<float>& out)
{
    out.setSize (0, 0);
    std::vector<const SequenceFile::Sequence*> parts;

    for (auto& q : all)
        if (SequenceFile::instrumentOf (q).isNotEmpty())
            parts.push_back (&q);

    if (parts.empty())
        return all.size() > 1 ? "None of its parts has an instrument of its own: dropped into the session, they go on instrument tracks without one."
                              : "It has no instrument of its own: dropped on an instrument track, it plays on that track's.";

    // A session of its own at the tempo, each part twice in a row on a track made from its voice.
    SessionState s;
    s.sampleRate = sampleRate;
    s.tempo = tempo;
    s.beatsPerBar = beatsPerBar;
    std::vector<SequenceFile::Placed> placed;
    torq::int64 length = 0;

    for (auto* q : parts)
    {
        const auto p = SequenceFile::place (s, *q, -1, 0, false);
        const auto* track = s.findTrack (p.trackId);

        if (p.clipId == 0 || track == nullptr || track->noteClips.empty() || p.effects == nullptr)
            return "It could not be placed.";

        length = torq::jmax (length, track->noteClips.front().length);
        placed.push_back (p);
    }

    for (size_t i = 0; i < parts.size(); ++i)
        SessionEdits::addNoteClip (s, placed[i].trackId, SequenceFile::toClip (*parts[i], s, length));

    std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> chains;

    for (auto& p : placed)
        chains[p.trackId] = std::make_unique<torq::XmlElement> (*p.effects);

    // Some plug-ins must be deleted on the message thread, so they go there when done.
    auto inserts = std::make_shared<TrackEffects>();
    const torq::ScopeGuard release { [&inserts] { torq::MessageManager::callAsync ([doomed = std::move (inserts)] {}); } };
    const auto warnings = OfflineRender::loadTrackEffects (chains, formats, sampleRate, *inserts);

    for (size_t i = 0; i < parts.size(); ++i)
        if (inserts->getInstrument (placed[i].trackId) == nullptr)
            return SequenceFile::instrumentOf (*parts[i]) + " could not be loaded" + (warnings.isNotEmpty() ? ": " + warnings.trim() : torq::String ("."));

    torq::AudioBuffer<float> mix;

    if (! OfflineRender::mixSession (s, { 0, 2 * length }, mix, inserts.get(), {}))
        return "It could not be rendered.";

    out.setSize (mix.getNumChannels(), (int) length);

    for (int ch = 0; ch < mix.getNumChannels(); ++ch)
        out.copyFrom (ch, 0, mix, ch, (int) length, (int) length);

    // The join. The pass starts as the first pass ended, so what rings over comes in; but a note
    // held to the end on a free-running oscillator ends this pass at another point of its wave than
    // the first pass did, and going round would jump there: a click. The pass's last few
    // milliseconds are faded into the end of the pass before it, which its start follows on from.
    // Where the two ends are the same (drums, anything struck afresh each round), nothing changes.
    const auto fade = (int) torq::jmin ((torq::int64) std::llround (loopJoinMs / 1000.0 * sampleRate), length / 4);

    for (int ch = 0; ch < out.getNumChannels(); ++ch)
    {
        auto* into = out.getWritePointer (ch);
        const auto* before = mix.getReadPointer (ch);

        for (int i = 0; i < fade; ++i)
        {
            const auto t = (float) (i + 1) / (float) (fade + 1);
            const auto at = (int) length - fade + i;
            into[at] += t * (before[at] - into[at]);
        }
    }

    return {};
}

struct SequencePreview::Job final : public torq::ThreadPoolJob
{
    Job (SequencePreview& p, torq::File f, std::vector<SequenceFile::Sequence> s, torq::String k, double t, int b, double r)
        : torq::ThreadPoolJob ("Sequence preview"), owner (&p), formats (p.engine.pluginFormatManager),
          file (std::move (f)), parts (std::move (s)), key (std::move (k)), tempo (t), beatsPerBar (b), rate (r) {}

    JobStatus runJob() override
    {
        auto audio = std::make_shared<torq::AudioBuffer<float>>();
        const auto failed = render (parts, tempo, beatsPerBar, rate, formats, *audio);

        if (auto* p = owner.get())
        {
            const torq::ScopedLock sl (p->pendingLock);
            p->pending.push_back ([weak = owner, f = file, k = key, a = std::shared_ptr<const torq::AudioBuffer<float>> (audio), failed, t = tempo]
            {
                if (auto* self = weak.get())
                    self->rendered (f, k, a, failed, t);
            });
            p->triggerAsyncUpdate();
        }

        return jobHasFinished;
    }

    torq::WeakReference<SequencePreview> owner;
    torq::AudioPluginFormatManager& formats;
    torq::File file;
    std::vector<SequenceFile::Sequence> parts;
    torq::String key;
    double tempo;
    int beatsPerBar;
    double rate;
};

void SequencePreview::handleAsyncUpdate()
{
    std::vector<std::function<void()>> taken;
    {
        const torq::ScopedLock sl (pendingLock);
        taken.swap (pending);
    }

    for (auto& f : taken)
        f();
}

SequencePreview::SelectedTarget SequencePreview::resolveSelectedTrack (const SessionState& session) const
{
    SelectedTarget target;

    if (getSelectedTrackId == nullptr)
        return target;

    const auto trackId = getSelectedTrackId();

    if (trackId == 0)
        return target;

    const auto* track = session.findTrack (trackId);
    const auto* instrument = track != nullptr ? engine.getTrackEffects().getInstrument (trackId) : nullptr;

    if (track == nullptr || instrument == nullptr)
        return target;

    target.trackId = trackId;
    target.track = track;
    target.instrument = instrument;
    target.frozen = track->isFrozen();
    target.muted = session.isMuted (*track);
    target.notSoloed = ! target.muted && session.anySolo() && ! session.isSoloed (*track) && ! session.isSoloSafe (*track);
    return target;
}

SequencePreview::SelectedTarget SequencePreview::effectiveSelectedTrack (const SessionState& session, bool drumSeq) const
{
    const auto target = resolveSelectedTrack (session);

    if (target.track == nullptr || target.instrument == nullptr)
        return {};

    // Never route GM drum MIDI into a non-drum instrument track.
    if (drumSeq && ! isDrumTrackTarget (target.track, target.instrument))
        return {};

    // While a song is already playing, never collide preview MIDI onto a track that is muted,
    // un-soloed, or already playing notes in the song; audition the pattern's own preset voice
    // in bar-sync parallel instead.
    if (engine.getPlayer().isPlaying()
        && (target.muted || target.notSoloed
            || trackHasActiveSongNotes (session, target.trackId, engine.getPlayer().getSoloPattern())))
        return {};

    return target;
}

torq::String SequencePreview::describeLiveTarget (const SelectedTarget& target)
{
    if (target.track == nullptr || target.instrument == nullptr)
        return {};

    const auto instName = target.instrument->getName();
    auto label = target.track->name.isNotEmpty() && target.track->name != instName
                     ? target.track->name + " (" + instName + ")"
                     : instName;

    if (target.muted)
        label << " (muted)";
    else if (target.notSoloed)
        label << " (not soloed)";

    return label;
}

void SequencePreview::play (const torq::File& file)
{
    loop->clear();
    current = file;
    error.clear();

    const bool isKit = file.hasFileExtension (SequenceKit::extension);
    torq::String loadError;
    std::vector<SequenceFile::Sequence> parts;

    if (isKit)
    {
        if (auto kit = SequenceKit::load (file, loadError))
            parts = std::move (kit->parts);

        if (parts.empty() && loadError.isEmpty())
            loadError = file.getFileName() + " has no parts.";
    }
    else if (auto q = SequenceFile::load (file, loadError))
    {
        parts.push_back (std::move (*q));
    }

    if (parts.empty())
    {
        engine.getPreviewMidi().stop();
        liveTrackId = 0;
        liveInstrument = nullptr;
        liveFrozen = false;
        activeIsKit = false;
        activeIsDrum = false;
        error = loadError;
        state = State::stopped;

        if (onChange != nullptr)
            onChange();

        return;
    }

    const auto session = engine.session.getState();   // held: the map refers to its tempo changes
    const auto map = session->tempoMap();
    const auto rate = engine.getOutputSampleRate() > 0.0 ? engine.getOutputSampleRate() : session->sampleRate;
    const auto frame = engine.getPlayer().getPositionFrames();
    const auto tempo = map.tempoAt (frame);
    const auto beatsPerBar = map.beatsPerBarAt (frame);
    const auto transposedKey = SequenceLibrary::transposesDrops() ? session->musicalKey : torq::String();

    if (transposedKey.isNotEmpty())
        for (auto& part : parts)
            part = SequenceFile::transposedTo (part, transposedKey);

    playingAt = torq::String (tempo, torq::exactlyEqual (tempo, std::round (tempo)) ? 0 : 2) + " BPM";
    activeTempo = tempo;
    activeBeatsPerBar = beatsPerBar;
    activeKey = transposedKey;
    activeIsKit = isKit;
    activeIsDrum = ! isKit && isDrumSequence (parts.front());

    // Live selected-track audition: play the sequence's MIDI straight through the currently selected
    // instrument track so the user hears their live instrument, patch, and track effects immediately.
    // Falls back to the sequence's preset sound when no compatible instrument track is selected,
    // when a playing song is already using or silencing that track, or offline rendering when frozen.
    std::unique_ptr<torq::XmlElement> selectedVoice;

    if (playOn.kind == PlayOn::Kind::selectedTrack && ! isKit)
    {
        const auto target = effectiveSelectedTrack (*session, activeIsDrum);

        if (target.track != nullptr && target.instrument != nullptr && ! target.frozen)
        {
            SessionState previewSession;
            previewSession.sampleRate = session->sampleRate > 0.0 ? session->sampleRate : 48000.0;
            previewSession.tempo = tempo;
            previewSession.beatsPerBar = beatsPerBar;

            auto clip = SequenceFile::toClip (parts.front(), previewSession, 0);
            torq::int64 delayFrames = 0;

            if (auto& transport = engine.getPlayer(); transport.isPlaying())
            {
                const auto phaseFrame = transport.getSoloPattern() != 0 ? transport.getPatternPlayheadFrame()
                                                                        : transport.getPositionFrames();
                delayFrames = framesToNextBar (map, phaseFrame);
            }

            engine.getPreviewMidi().start (target.trackId, std::move (clip), delayFrames);
            liveTrackId = target.trackId;
            liveInstrument = target.instrument;
            liveFrozen = false;
            playsOn = describeLiveTarget (target);
            state = State::playing;

            if (onChange != nullptr)
                onChange();

            return;
        }

        if (target.track != nullptr && target.instrument != nullptr && target.frozen)
        {
            liveTrackId = target.trackId;
            liveInstrument = target.instrument;
            liveFrozen = true;

            if (getSelectedTrackVoice != nullptr)
                selectedVoice = getSelectedTrackVoice();
        }
        else
        {
            liveTrackId = 0;
            liveInstrument = nullptr;
            liveFrozen = false;

            // Backwards compatibility for callers/tests that only wire getSelectedTrackVoice.
            if (! activeIsDrum && ! engine.getPlayer().isPlaying() && getSelectedTrackId == nullptr && getSelectedTrackVoice != nullptr)
                selectedVoice = getSelectedTrackVoice();
        }
    }
    else
    {
        liveTrackId = 0;
        liveInstrument = nullptr;
        liveFrozen = false;
    }

    engine.getPreviewMidi().stop();

    parts = voiced (std::move (parts), isKit, playOn, std::move (selectedVoice), playsOn);
    torq::String voices;

    for (auto& part : parts)
        voices << (part.voice != nullptr ? torq::String::toHexString (part.voice->toString().hashCode64()) : torq::String ("-")) << ",";

    const auto key = file.getFullPathName() + "|" + torq::String (file.getLastModificationTime().toMilliseconds()) + "|"
                     + torq::String (tempo, 4) + "|" + torq::String (beatsPerBar) + "|" + torq::String (rate) + "|"
                     + transposedKey + "|" + voices;

    for (auto& [k, audio] : cache)
        if (k == key)
        {
            start (audio);
            return;
        }

    state = State::rendering;
    renderer.addJob (new Job (*this, file, std::move (parts), key, tempo, beatsPerBar, rate), true);

    if (onChange != nullptr)
        onChange();
}

void SequencePreview::refreshTarget()
{
    if (state == State::stopped || current == torq::File())
        return;

    const auto session = engine.session.getState();
    const auto map = session->tempoMap();
    const auto frame = engine.getPlayer().getPositionFrames();
    const auto tempo = map.tempoAt (frame);
    const auto beatsPerBar = map.beatsPerBarAt (frame);
    const auto transposedKey = SequenceLibrary::transposesDrops() ? session->musicalKey : torq::String();

    if (playOn.kind == PlayOn::Kind::selectedTrack && ! activeIsKit)
    {
        const auto target = effectiveSelectedTrack (*session, activeIsDrum);

        if (target.trackId != liveTrackId || target.instrument != liveInstrument || target.frozen != liveFrozen
            || ! torq::exactlyEqual (tempo, activeTempo) || beatsPerBar != activeBeatsPerBar || transposedKey != activeKey)
        {
            play (current);
            return;
        }

        if (liveTrackId != 0 && ! liveFrozen)
        {
            const auto updatedLabel = describeLiveTarget (target);

            if (updatedLabel != playsOn)
            {
                playsOn = updatedLabel;

                if (onChange != nullptr)
                    onChange();
            }
        }
    }
    else if (! torq::exactlyEqual (tempo, activeTempo) || beatsPerBar != activeBeatsPerBar || transposedKey != activeKey)
    {
        play (current);
    }
}

void SequencePreview::rendered (const torq::File& file, torq::String key, std::shared_ptr<const torq::AudioBuffer<float>> audio, torq::String failed, double)
{
    if (failed.isEmpty())
    {
        cache.emplace_back (std::move (key), audio);

        while (cache.size() > 8)
            cache.erase (cache.begin());
    }

    // Only the sequence asked for last is played.
    if (file != current || state != State::rendering)
        return;

    if (failed.isNotEmpty())
    {
        error = failed;
        state = State::stopped;

        if (onChange != nullptr)
            onChange();

        return;
    }

    start (std::move (audio));
}

void SequencePreview::start (std::shared_ptr<const torq::AudioBuffer<float>> audio)
{
    // In time with the session: from its next bar while it plays.
    torq::int64 delay = 0;
    auto& transport = engine.getPlayer();

    if (transport.isPlaying())
    {
        const auto session = engine.session.getState();
        const auto rate = engine.getOutputSampleRate();
        const auto phaseFrame = transport.getSoloPattern() != 0 ? transport.getPatternPlayheadFrame()
                                                                : transport.getPositionFrames();
        const auto frames = framesToNextBar (session->tempoMap(), phaseFrame);
        delay = rate > 0.0 && session->sampleRate > 0.0 ? (torq::int64) std::llround ((double) frames * rate / session->sampleRate) : frames;
    }

    loop->set (std::move (audio), delay);
    state = State::playing;

    if (onChange != nullptr)
        onChange();
}

void SequencePreview::stop()
{
    loop->clear();
    engine.getPreviewMidi().stop();
    liveTrackId = 0;
    liveInstrument = nullptr;
    liveFrozen = false;
    activeIsKit = false;
    activeIsDrum = false;
    const auto changed = state != State::stopped;
    state = State::stopped;

    if (changed && onChange != nullptr)
        onChange();
}

bool SequencePreview::PlayOn::operator== (const PlayOn& o) const
{
    if (kind != o.kind || forRole.size() != o.forRole.size())
        return false;

    for (auto& [role, d] : forRole)
        if (const auto it = o.forRole.find (role); it == o.forRole.end() || ! d.isDuplicateOf (it->second))
            return false;

    return true;
}

std::unique_ptr<torq::XmlElement> SequencePreview::PlayOn::toXml() const
{
    auto xml = std::make_unique<torq::XmlElement> ("PREVIEWON");
    xml->setAttribute ("kind", kind == Kind::selectedTrack ? "selectedTrack" : kind == Kind::perRole ? "perRole" : "own");

    for (auto& [role, d] : forRole)
    {
        auto* e = xml->createNewChildElement ("ROLE");
        e->setAttribute ("name", role);
        e->addChildElement (d.createXml().release());
    }

    return xml;
}

SequencePreview::PlayOn SequencePreview::PlayOn::fromXml (const torq::XmlElement* xml)
{
    PlayOn on;

    if (xml == nullptr || ! xml->hasTagName ("PREVIEWON"))
        return on;

    const auto kind = xml->getStringAttribute ("kind");
    on.kind = kind == "own" ? Kind::own : kind == "perRole" ? Kind::perRole : Kind::selectedTrack;

    for (auto* e : xml->getChildWithTagNameIterator ("ROLE"))
        if (auto* p = e->getChildElement (0); p != nullptr && e->getStringAttribute ("name").isNotEmpty())
            if (torq::PluginDescription d; d.loadFromXml (*p))
                on.forRole[e->getStringAttribute ("name")] = d;

    return on;
}

void SequencePreview::PlayOn::save (torq::PropertySet& settings) const
{
    settings.setValue (settingsKey, toXml().get());
}

SequencePreview::PlayOn SequencePreview::PlayOn::load (torq::PropertySet& settings)
{
    const auto xml = settings.getXmlValue (settingsKey);
    return fromXml (xml.get());
}

void SequencePreview::setPlayOn (const PlayOn& on)
{
    if (on == playOn)
        return;

    playOn = on;

    // What plays now plays on the new choice.
    if (state != State::stopped && current != torq::File())
        play (current);
}

std::vector<SequenceFile::Sequence> SequencePreview::voiced (std::vector<SequenceFile::Sequence> parts, bool kit, const PlayOn& on,
                                                            std::unique_ptr<torq::XmlElement> selectedTrackVoice, torq::String& playsOn)
{
    playsOn.clear();
    torq::StringArray names;

    if (on.kind == PlayOn::Kind::selectedTrack && ! kit && selectedTrackVoice != nullptr)
    {
        std::shared_ptr<const torq::XmlElement> voice (std::move (selectedTrackVoice));

        for (auto& part : parts)
            part.voice = voice;

        playsOn = "the selected track's " + SequenceFile::instrumentOf (parts.front());
        return parts;
    }

    if (on.kind == PlayOn::Kind::perRole)
        for (auto& part : parts)
            if (const auto it = on.forRole.find (part.role); it != on.forRole.end())
            {
                part.voice = std::shared_ptr<const torq::XmlElement> (SequenceFile::voiceFor (it->second));
                names.addIfNotAlreadyThere (it->second.name);
            }

    playsOn = names.joinIntoString (", ");
    return parts;
}

torq::String SequencePreview::describe() const
{
    const auto name = current.getFileNameWithoutExtension();

    switch (state)
    {
        case State::rendering: return "Rendering " + name + "...";
        case State::playing:   return name + " at " + playingAt + (playsOn.isNotEmpty() ? " on " + playsOn : torq::String());
        case State::stopped:   break;
    }

    return error;
}
