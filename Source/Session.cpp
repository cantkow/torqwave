#include "Session.h"
#include "PreviousName.h"
#include "Surround.h"
#include "TempoFollow.h"
#include "ClipEffects.h"
#include "NoteTools.h"

#include <numeric>
#include <map>
#include <set>

#include "AudioEdits.h"
#include "AudioFileIO.h"
#include "Metronome.h"
#include "SampleRateConverter.h"
#include "TimeStretch.h"
#include "TrackColours.h"
#include "Sampler.h"
#include "WaveSynth.h"

//==============================================================================
torq::int64 SessionState::getLength() const
{
    torq::int64 length = 0;

    for (auto& t : tracks)
    {
        for (auto& c : t.clips)
            length = torq::jmax (length, c.getEnd());

        for (auto& c : t.noteClips)
            length = torq::jmax (length, c.getEnd());
    }

    return length;
}

bool SessionState::anySolo() const
{
    return std::any_of (tracks.begin(), tracks.end(), [] (const SessionTrack& t) { return ! t.isPattern && t.solo; });
}

bool SessionState::anyPatternSolo() const
{
    return std::any_of (tracks.begin(), tracks.end(), [this] (const SessionTrack& t) { return t.isPattern && isSoloed (t); });
}

bool SessionState::isMuted (const SessionTrack& t) const
{
    const auto* folder = t.folderId != 0 ? findTrack (t.folderId) : nullptr;
    const auto* vca = vcaOf (t);
    return t.mute || (folder != nullptr && folder->mute) || (vca != nullptr && vca->mute);
}

bool SessionState::isSoloed (const SessionTrack& t) const
{
    const auto* folder = t.folderId != 0 ? findTrack (t.folderId) : nullptr;
    const auto* vca = vcaOf (t);
    return t.solo || (folder != nullptr && folder->solo) || (vca != nullptr && vca->solo);
}

const SessionTrack* SessionState::vcaOf (const SessionTrack& t) const
{
    const auto* vca = t.vcaId != 0 ? findTrack (t.vcaId) : nullptr;
    return vca != nullptr && vca->isVca ? vca : nullptr;
}

const std::vector<DrumSound>& DrumSound::generalMidi()
{
    static const std::vector<DrumSound> map = []
    {
        static const char* const names[] = {
            "Acoustic Bass Drum", "Bass Drum", "Side Stick", "Acoustic Snare", "Hand Clap", "Electric Snare",
            "Low Floor Tom", "Closed Hi-Hat", "High Floor Tom", "Pedal Hi-Hat", "Low Tom", "Open Hi-Hat",
            "Low-Mid Tom", "Hi-Mid Tom", "Crash Cymbal 1", "High Tom", "Ride Cymbal 1", "Chinese Cymbal",
            "Ride Bell", "Tambourine", "Splash Cymbal", "Cowbell", "Crash Cymbal 2", "Vibraslap",
            "Ride Cymbal 2", "Hi Bongo", "Low Bongo", "Mute Hi Conga", "Open Hi Conga", "Low Conga",
            "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas",
            "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block",
            "Low Wood Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle" };

        std::vector<DrumSound> sounds;

        for (int i = 0; i < (int) std::size (names); ++i)
            sounds.push_back ({ 35 + i, names[i] });

        return sounds;
    }();

    return map;
}

bool DrumSound::remaps (const std::vector<DrumSound>& map)
{
    return std::any_of (map.begin(), map.end(), [] (const DrumSound& d) { return d.standsFor >= 0 && d.standsFor != d.pitch; });
}

int DrumSound::toKit (const std::vector<DrumSound>& map, int generalMidiPitch)
{
    for (auto& d : map)
        if (d.standsFor == generalMidiPitch)
            return d.pitch;

    return generalMidiPitch;
}

int DrumSound::toGeneralMidi (const std::vector<DrumSound>& map, int kitPitch)
{
    for (auto& d : map)
        if (d.pitch == kitPitch && d.standsFor >= 0)
            return d.standsFor;

    return kitPitch;
}

void DrumSound::write (const std::vector<DrumSound>& map, torq::XmlElement& into)
{
    for (auto& d : map)
    {
        auto* sound = into.createNewChildElement ("SOUND");
        sound->setAttribute ("pitch", d.pitch);
        sound->setAttribute ("name", d.name);

        if (d.standsFor >= 0)
            sound->setAttribute ("gm", d.standsFor);
    }
}

std::vector<DrumSound> DrumSound::read (const torq::XmlElement& drumMap)
{
    std::vector<DrumSound> map;

    for (auto* sound : drumMap.getChildWithTagNameIterator ("SOUND"))
        if (const auto pitch = sound->getIntAttribute ("pitch", -1); torq::isPositiveAndBelow (pitch, 128))
        {
            const auto gm = sound->getIntAttribute ("gm", -1);
            map.push_back ({ pitch, sound->getStringAttribute ("name"), torq::isPositiveAndBelow (gm, 128) ? gm : -1 });
        }

    return map;
}

torq::String DrumSound::nameIn (const std::vector<DrumSound>& map, int pitch)
{
    for (auto& d : map)
        if (d.pitch == pitch)
            return d.name;

    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const auto p = torq::jlimit (0, 127, pitch);
    return torq::String (names[p % 12]) + torq::String (p / 12 - 1);
}

torq::String MidiBinding::kindName (Kind k)
{
    switch (k)
    {
        case Kind::volume: return "volume";
        case Kind::pan:    return "pan";
        case Kind::mute:   return "mute";
        case Kind::solo:   return "solo";
        case Kind::play:   return "play";
        case Kind::stop:   return "stop";
        case Kind::record: return "record";
    }

    return "volume";
}

std::optional<MidiBinding::Kind> MidiBinding::kindNamed (const torq::String& name)
{
    for (auto k : { Kind::volume, Kind::pan, Kind::mute, Kind::solo, Kind::play, Kind::stop, Kind::record })
        if (kindName (k) == name)
            return k;

    return std::nullopt;
}

torq::String automationModeName (AutomationMode m)
{
    switch (m)
    {
        case AutomationMode::off:   return "Off";
        case AutomationMode::read:  return "Read";
        case AutomationMode::touch: return "Touch";
        case AutomationMode::latch: return "Latch";
        case AutomationMode::write: return "Write";
    }

    return "Read";
}

std::optional<AutomationMode> automationModeNamed (const torq::String& name)
{
    for (auto m : { AutomationMode::off, AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
        if (automationModeName (m).equalsIgnoreCase (name.trim()))
            return m;

    return std::nullopt;
}

torq::String spatialRoleName (SpatialRole r)
{
    return r == SpatialRole::object ? "Object" : "Bed";
}

std::optional<SpatialRole> spatialRoleNamed (const torq::String& name)
{
    if (name.trim().equalsIgnoreCase ("Object"))
        return SpatialRole::object;
    if (name.trim().equalsIgnoreCase ("Bed"))
        return SpatialRole::bed;
    return std::nullopt;
}

torq::String binauralModeName (BinauralMode m)
{
    switch (m)
    {
        case BinauralMode::off:       return "Off";
        case BinauralMode::nearField: return "Near";
        case BinauralMode::mid:       return "Mid";
        case BinauralMode::farField:  return "Far";
    }
    return "Mid";
}

std::optional<BinauralMode> binauralModeNamed (const torq::String& name)
{
    for (auto m : { BinauralMode::off, BinauralMode::nearField, BinauralMode::mid, BinauralMode::farField })
        if (binauralModeName (m).equalsIgnoreCase (name.trim()))
            return m;
    return std::nullopt;
}

torq::String spatialMonitorModeName (SpatialMonitorMode m)
{
    switch (m)
    {
        case SpatialMonitorMode::stereo:     return "Stereo";
        case SpatialMonitorMode::binaural:   return "Binaural";
        case SpatialMonitorMode::surround51: return "5.1";
        case SpatialMonitorMode::spatial514: return "5.1.4";
        case SpatialMonitorMode::surround71: return "7.1";
        case SpatialMonitorMode::spatial712: return "7.1.2";
        case SpatialMonitorMode::spatial714: return "7.1.4";
        case SpatialMonitorMode::spatial916: return "9.1.6";
    }
    return "Binaural";
}

std::optional<SpatialMonitorMode> spatialMonitorModeNamed (const torq::String& name)
{
    for (auto m : { SpatialMonitorMode::stereo, SpatialMonitorMode::binaural, SpatialMonitorMode::surround51,
                    SpatialMonitorMode::spatial514, SpatialMonitorMode::surround71, SpatialMonitorMode::spatial712,
                    SpatialMonitorMode::spatial714, SpatialMonitorMode::spatial916 })
        if (spatialMonitorModeName (m).equalsIgnoreCase (name.trim()))
            return m;
    return std::nullopt;
}

int spatialMonitorChannels (SpatialMonitorMode m) noexcept
{
    switch (m)
    {
        case SpatialMonitorMode::stereo:
        case SpatialMonitorMode::binaural:   return 2;
        case SpatialMonitorMode::surround51: return Surround::fiveOneChannels;
        case SpatialMonitorMode::spatial514: return Surround::fiveOneFourChannels;
        case SpatialMonitorMode::surround71: return Surround::sevenOneChannels;
        case SpatialMonitorMode::spatial712: return Surround::sevenOneTwoChannels;
        case SpatialMonitorMode::spatial714: return Surround::sevenOneFourChannels;
        case SpatialMonitorMode::spatial916: return Surround::nineOneSixChannels;
    }
    return 2;
}

Surround::Layout spatialMonitorLayout (SpatialMonitorMode m) noexcept
{
    switch (m)
    {
        case SpatialMonitorMode::stereo:     return Surround::Layout::stereo;
        case SpatialMonitorMode::binaural:   return Surround::Layout::headphones;
        case SpatialMonitorMode::surround51: return Surround::Layout::fiveOne;
        case SpatialMonitorMode::spatial514: return Surround::Layout::fiveOneFour;
        case SpatialMonitorMode::surround71: return Surround::Layout::sevenOne;
        case SpatialMonitorMode::spatial712: return Surround::Layout::sevenOneTwo;
        case SpatialMonitorMode::spatial714: return Surround::Layout::sevenOneFour;
        case SpatialMonitorMode::spatial916: return Surround::Layout::nineOneSix;
    }
    return Surround::Layout::headphones;
}

bool SessionState::isSoloSafe (const SessionTrack& t) const
{
    const auto* folder = t.folderId != 0 ? findTrack (t.folderId) : nullptr;
    return t.soloSafe || (folder != nullptr && folder->soloSafe);
}

bool SessionState::hasSoloedMember (const SessionTrack& t) const
{
    if (t.isFolder)
        return std::any_of (tracks.begin(), tracks.end(), [id = t.id] (const SessionTrack& m) { return m.folderId == id && m.solo; });

    if (t.isVca)
        return std::any_of (tracks.begin(), tracks.end(), [id = t.id] (const SessionTrack& m) { return m.vcaId == id && m.solo; });

    return false;
}

bool SessionState::isSilencedBySolo (const SessionTrack& t) const
{
    if (t.isMaster || isMuted (t))
        return false;

    if (t.isPattern)
    {
        if (anyPatternSolo())
            return ! isSoloed (t);

        if (! anySolo())
            return false;

        if (isSoloed (t))
            return false;

        const auto chs = patternTrackChannels (t);
        for (const auto cid : chs)
            if (const auto* ch = findTrack (cid); ch != nullptr && ! isMuted (*ch) && ! isSilencedBySolo (*ch))
                return false;

        return true;
    }

    if (! anySolo())
        return false;

    if (t.isFolder)
    {
        if (t.solo || hasSoloedMember (t))
            return false;

        for (const auto& m : tracks)
            if (m.folderId == t.id && ! isMuted (m) && ! isSilencedBySolo (m))
                return false;

        return true;
    }

    if (t.isVca)
        return ! t.solo && ! hasSoloedMember (t);

    if (isSoloed (t) || isSoloSafe (t))
        return false;

    if (t.isBus && std::any_of (tracks.begin(), tracks.end(), [&] (const SessionTrack& src)
        {
            return &src != &t && isSoloed (src) && ! isMuted (src) && feeds (src, t.id);
        }))
        return false;

    if (std::any_of (tracks.begin(), tracks.end(), [&] (const SessionTrack& bus)
        {
            return bus.isBus && &bus != &t && isSoloed (bus) && feeds (t, bus.id);
        }))
        return false;

    return true;
}

float SessionState::folderGain (const SessionTrack& t) const
{
    const auto* folder = t.folderId != 0 ? findTrack (t.folderId) : nullptr;
    return folder != nullptr && ! torq::exactlyEqual (folder->gainDb, 0.0f) ? torq::Decibels::decibelsToGain (folder->gainDb, -150.0f) : 1.0f;
}

const SessionTrack* SessionState::outputBusOf (const SessionTrack& t) const
{
    const auto* bus = t.isControl() || t.outputBusId == 0 || t.outputBusId == t.id ? nullptr : findTrack (t.outputBusId);
    return bus != nullptr && bus->takesBusInput() ? bus : nullptr;
}

torq::uint32 SessionTrack::sidechainKey (torq::uint32 slotId) const
{
    for (auto& s : sidechains)
        if (s.slotId == slotId)
            return s.keyTrackId;

    return 0;
}

bool SessionState::listensTo (const SessionTrack& track, torq::uint32 otherId) const
{
    // Depth first through the keys; no longer than the session, so a loop can't hang it.
    std::vector<std::pair<const SessionTrack*, size_t>> stack { { &track, 0 } };

    while (! stack.empty() && stack.size() <= tracks.size() + 1)
    {
        auto [t, depth] = stack.back();
        stack.pop_back();
        std::vector<torq::uint32> keys;

        if (t->ducking.isOn())
            keys.push_back (t->ducking.keyTrackId);

        for (auto& s : t->sidechains)
            keys.push_back (s.keyTrackId);

        for (const auto k : keys)
        {
            if (k == otherId)
                return true;

            if (const auto* key = findTrack (k); key != nullptr && depth < tracks.size())
                stack.push_back ({ key, depth + 1 });
        }
    }

    return false;
}

bool SessionState::feeds (const SessionTrack& from, torq::uint32 busId) const
{
    if (busId == 0 || from.isControl() || from.isMaster || from.isPattern)
        return false;

    const auto n = tracks.size();

    if (n == 0)
        return false;

    // Depth-first traversal across both outputBusId and sends on tracks and buses.
    // Uses fixed stack storage for sessions up to 256 tracks so calls from the audio thread
    // (SessionMixer solo checks) never allocate on the heap.
    auto search = [&] (auto& visited, auto& stack) -> bool
    {
        size_t top = 0;

        auto push = [&] (const SessionTrack* bus) -> bool
        {
            if (bus == nullptr || ! bus->takesBusInput())
                return false;

            if (bus->id == busId)
                return true;

            const auto idx = (size_t) (bus - tracks.data());

            if (bus >= tracks.data() && idx < n && ! visited[idx])
            {
                visited[idx] = 1;
                stack[top++] = bus;
            }

            return false;
        };

        if (push (outputBusOf (from)))
            return true;

        for (auto& send : from.sends)
        {
            const auto* bus = findTrack (send.busId);

            if (bus != nullptr && bus->id != from.id && push (bus))
                return true;
        }

        while (top > 0)
        {
            const auto* cur = stack[--top];

            if (push (outputBusOf (*cur)))
                return true;

            for (auto& send : cur->sends)
            {
                const auto* bus = findTrack (send.busId);

                if (bus != nullptr && bus->id != cur->id && push (bus))
                    return true;
            }
        }

        return false;
    };

    constexpr size_t stackCap = 256;

    if (n <= stackCap)
    {
        std::array<uint8_t, stackCap> visited;
        std::array<const SessionTrack*, stackCap> stack;
        std::fill_n (visited.data(), n, (uint8_t) 0);
        return search (visited, stack);
    }

    std::vector<uint8_t> visited (n, 0);
    std::vector<const SessionTrack*> stack (n, nullptr);
    return search (visited, stack);
}

std::vector<torq::uint32> SessionState::patternTrackChannels (const SessionTrack& patTrack) const
{
    std::vector<torq::uint32> ids;
    if (! patTrack.isPattern)
        return ids;

    const bool isFirstPatTrack = [&]
    {
        for (const auto& tr : tracks)
            if (tr.isPattern)
                return tr.id == patTrack.id;
        return false;
    }();

    std::set<torq::uint32> referenced;
    bool hasPlacedPatterns = false;
    for (const auto& c : patTrack.noteClips)
    {
        if (! c.isPattern())
            continue;
        hasPlacedPatterns = true;
        if (const auto* pat = findPattern (c.patternId))
            for (const auto& ch : pat->channels)
                if (! ch.notes.empty() || ! ch.lanes.empty())
                    referenced.insert (ch.trackId);
    }

    if (isFirstPatTrack && ! hasPlacedPatterns)
    {
        for (const auto& pat : patterns)
            for (const auto& ch : pat.channels)
                if (! ch.notes.empty() || ! ch.lanes.empty())
                    referenced.insert (ch.trackId);
    }

    for (const auto& tr : tracks)
    {
        if (! tr.isInstrument || tr.isBus || tr.isControl() || tr.isPattern)
            continue;

        const bool rackMember = isFirstPatTrack && tr.rackOnly && tr.clips.empty() && tr.noteClips.empty();
        if (referenced.count (tr.id) > 0 || rackMember)
            ids.push_back (tr.id);
    }

    return ids;
}

bool SessionState::isPatternLinkedChannel (const SessionTrack& t) const
{
    if (! t.isInstrument || t.isBus || t.isControl() || t.isPattern || t.folderId != 0
        || ! t.clips.empty() || ! t.noteClips.empty())
        return false;

    for (const auto& pt : tracks)
    {
        if (! pt.isPattern)
            continue;
        const auto chs = patternTrackChannels (pt);
        if (std::find (chs.begin(), chs.end(), t.id) != chs.end())
            return true;
    }
    return false;
}

bool SessionState::isPatternCollapsedChannel (const SessionTrack& t) const
{
    if (! t.isInstrument || t.isBus || t.isControl() || t.isPattern || t.folderId != 0
        || ! t.clips.empty() || ! t.noteClips.empty())
        return false;

    bool ownedByAny = false;
    for (const auto& pt : tracks)
    {
        if (! pt.isPattern)
            continue;
        const auto chs = patternTrackChannels (pt);
        if (std::find (chs.begin(), chs.end(), t.id) != chs.end())
        {
            ownedByAny = true;
            if (! pt.collapsed)
                return false;
        }
    }
    return ownedByAny;
}

bool SessionState::isShown (const SessionTrack& t) const
{
    const auto* folder = t.folderId != 0 ? findTrack (t.folderId) : nullptr;
    return ! t.hidden && (folder == nullptr || ! folder->collapsed) && ! isPatternCollapsedChannel (t);
}

namespace
{
    /** prefix + n, counting up from n past names already in use. */
    torq::String freeName (const SessionState& s, const torq::String& prefix, int n)
    {
        const auto taken = [&] (const torq::String& name)
        {
            return std::any_of (s.tracks.begin(), s.tracks.end(), [&] (auto& t) { return t.name == name; });
        };

        while (taken (prefix + torq::String (n)))
            ++n;

        return prefix + torq::String (n);
    }
}

SessionTrack& SessionState::addTrack()
{
    SessionTrack t;
    t.id = nextId++;
    t.name = freeName (*this, "Track ", (int) std::count_if (tracks.begin(), tracks.end(), [] (auto& x) { return ! x.isBus && ! x.isControl() && ! x.isPattern; }) + 1);
    tracks.push_back (std::move (t));
    return tracks.back();
}

SessionTrack& SessionState::addInstrumentTrack()
{
    auto& t = addTrack();
    t.isInstrument = true;
    t.musical = true;
    return t;
}

SessionTrack& SessionState::addPatternTrack (const torq::String& name)
{
    SessionTrack t;
    t.id = nextId++;
    t.isPattern = true;
    t.musical = true;
    t.collapsed = true;
    const auto count = (int) std::count_if (tracks.begin(), tracks.end(), [] (auto& x) { return x.isPattern; });
    t.name = name.isNotEmpty() ? name : freeName (*this, "Pattern Track ", count + 1);
    t.colour = (count % (int) TrackColours::palette.size());
    tracks.push_back (std::move (t));
    return tracks.back();
}

SessionTrack& SessionState::addFolder()
{
    SessionTrack t;
    t.id = nextId++;
    t.isFolder = true;
    t.name = freeName (*this, "Folder ", (int) std::count_if (tracks.begin(), tracks.end(), [] (auto& x) { return x.isFolder; }) + 1);
    tracks.push_back (std::move (t));
    return tracks.back();
}

SessionTrack& SessionState::addVca()
{
    SessionTrack t;
    t.id = nextId++;
    t.isVca = true;
    t.name = freeName (*this, "VCA ", (int) std::count_if (tracks.begin(), tracks.end(), [] (auto& x) { return x.isVca; }) + 1);
    tracks.push_back (std::move (t));
    return tracks.back();
}

SessionTrack& SessionState::addBus()
{
    SessionTrack t;
    t.id = nextId++;
    t.isBus = true;
    t.name = freeName (*this, "Bus ", (int) std::count_if (tracks.begin(), tracks.end(), [] (auto& x) { return x.takesBusInput(); }) + 1);
    tracks.push_back (std::move (t));
    return tracks.back();
}

SessionTrack& SessionState::addMaster()
{
    for (auto& t : tracks)
        if (t.isMaster)
            return t;

    SessionTrack t;
    t.id = nextId++;
    t.isBus = true;
    t.isMaster = true;
    t.name = "Master";
    tracks.push_back (std::move (t));
    return tracks.back();
}

const SessionTrack* SessionState::findMaster() const
{
    for (auto it = tracks.rbegin(); it != tracks.rend(); ++it)
        if (it->isMaster)
            return &*it;

    return nullptr;
}

void SessionState::tidyMaster()
{
    const auto first = std::find_if (tracks.begin(), tracks.end(), [] (auto& t) { return t.isMaster; });

    if (first == tracks.end())
        return;

    // One master: any other is an ordinary bus.
    for (auto it = std::next (first); it != tracks.end(); ++it)
        it->isMaster = false;

    if (std::next (first) != tracks.end())
        std::rotate (first, std::next (first), tracks.end());

    auto& m = tracks.back();
    m.isBus = true;
    m.folderId = m.vcaId = m.outputBusId = 0;
    m.sends.clear();
    m.solo = false;
    m.soloSafe = false;
    m.pan = 0.0f;
    m.panEnvelope = {};
    m.hidden = false;

    // Nothing sends or plays into it.
    for (auto& t : tracks)
    {
        if (t.outputBusId == m.id)
            t.outputBusId = 0;

        t.sends.erase (std::remove_if (t.sends.begin(), t.sends.end(), [&m] (auto& send) { return send.busId == m.id; }), t.sends.end());
    }
}

const ArrangerSection* SessionState::findSection (torq::uint32 id) const
{
    const auto found = std::find_if (sections.begin(), sections.end(), [id] (auto& sec) { return sec.id == id; });
    return found != sections.end() ? &*found : nullptr;
}

const SessionTrack* SessionState::findTrack (torq::uint32 trackId) const
{
    for (auto& t : tracks)
        if (t.id == trackId)
            return &t;

    return nullptr;
}

const SessionSend* SessionTrack::findSend (torq::uint32 busId) const
{
    for (auto& send : sends)
        if (send.busId == busId)
            return &send;

    return nullptr;
}

std::optional<std::pair<int, int>> SessionState::findClip (torq::uint32 clipId) const
{
    for (size_t t = 0; t < tracks.size(); ++t)
        for (size_t c = 0; c < tracks[t].clips.size(); ++c)
            if (tracks[t].clips[c].id == clipId)
                return std::pair<int, int> { (int) t, (int) c };

    return std::nullopt;
}

torq::int64 SessionTrack::clipsEnd() const noexcept
{
    torq::int64 end = 0;

    for (auto& c : clips)
        end = torq::jmax (end, c.getEnd());

    for (auto& c : noteClips)
        end = torq::jmax (end, c.getEnd());

    return end;
}

std::optional<std::pair<int, int>> SessionState::findNoteClip (torq::uint32 clipId) const
{
    for (size_t t = 0; t < tracks.size(); ++t)
        for (size_t c = 0; c < tracks[t].noteClips.size(); ++c)
            if (tracks[t].noteClips[c].id == clipId)
                return std::pair<int, int> { (int) t, (int) c };

    return std::nullopt;
}

const SessionPattern* SessionState::findPattern (torq::uint32 id) const
{
    for (auto& p : patterns)
        if (p.id == id)
            return &p;

    return nullptr;
}

SessionPattern* SessionState::findPattern (torq::uint32 id)
{
    for (auto& p : patterns)
        if (p.id == id)
            return &p;

    return nullptr;
}

SessionPattern& SessionState::addPattern (const torq::String& name)
{
    SessionPattern p;
    p.id = nextId++;
    p.name = name.isNotEmpty() ? name : "Pattern " + torq::String ((int) patterns.size() + 1);
    p.colour = (int) (patterns.size() % TrackColours::palette.size());
    patterns.push_back (std::move (p));
    return patterns.back();
}

//==============================================================================
torq::int64 SessionPattern::lengthFrames (const Metronome::TempoMap& map) const noexcept
{
    const auto b = torq::jlimit (1, maxBars, bars);
    const auto beats = (double) b * (double) torq::jmax (1, map.beatsPerBarAt (0));
    return torq::jmax ((torq::int64) 1, map.frameAtBeatPosition (beats));
}

torq::int64 SessionPattern::stepDuration (const Metronome::TempoMap& map) const noexcept
{
    const auto total = totalSteps();
    return torq::jmax ((torq::int64) 1, lengthFrames (map) / (torq::int64) total);
}

torq::int64 SessionPattern::stepFrame (int step, const Metronome::TempoMap& map) const noexcept
{
    const auto total = totalSteps();
    step = torq::jlimit (0, total, step);
    const auto spb = torq::jmax (1, stepsPerBar);
    const auto beatsPerStep = (double) torq::jmax (1, map.beatsPerBarAt (0)) / (double) spb;
    double beat = (double) step * beatsPerStep;

    if ((spb == 8 || spb == 16) && swing > 0.5 && (step & 1) == 1)
    {
        const auto s = torq::jlimit (0.5, NoteQuantize::maxSwing, swing);
        beat += (s - 0.5) * 2.0 * beatsPerStep;
    }

    return torq::jmax ((torq::int64) 0, map.frameAtBeatPosition (beat));
}

const PatternChannel* SessionPattern::findChannel (torq::uint32 trackId) const noexcept
{
    for (auto& ch : channels)
        if (ch.trackId == trackId)
            return &ch;

    return nullptr;
}

PatternChannel* SessionPattern::findChannel (torq::uint32 trackId) noexcept
{
    for (auto& ch : channels)
        if (ch.trackId == trackId)
            return &ch;

    return nullptr;
}

PatternChannel& SessionPattern::getOrAddChannel (torq::uint32 trackId)
{
    if (auto* existing = findChannel (trackId))
        return *existing;

    PatternChannel ch;
    ch.trackId = trackId;
    channels.push_back (std::move (ch));
    return channels.back();
}

bool SessionPattern::isEmpty() const noexcept
{
    for (auto& ch : channels)
        if (! ch.notes.empty() || ! ch.lanes.empty())
            return false;

    return true;
}

int SessionPattern::activeChannelCount() const noexcept
{
    int count = 0;

    for (auto& ch : channels)
        if (! ch.notes.empty() || ! ch.lanes.empty())
            ++count;

    return count;
}

//==============================================================================
torq::String ControllerLane::nameOf (int controller)
{
    switch (controller)
    {
        case pitchBend: return "Pitch bend";
        case 1:  return "Mod wheel (CC 1)";
        case 2:  return "Breath (CC 2)";
        case 7:  return "Volume (CC 7)";
        case 10: return "Pan (CC 10)";
        case 11: return "Expression (CC 11)";
        case 64: return "Sustain (CC 64)";
        case 71: return "Resonance (CC 71)";
        case 74: return "Cutoff (CC 74)";
        default: return "CC " + torq::String (controller);
    }
}

int NoteClip::mergeDuplicateNotes()
{
    std::map<std::pair<int, torq::int64>, size_t> first;
    std::vector<ClipNote> kept;
    kept.reserve (notes.size());

    for (auto& n : notes)
    {
        const auto [it, isNew] = first.try_emplace ({ n.pitch, n.start }, kept.size());

        if (isNew)
        {
            kept.push_back (n);
            continue;
        }

        auto& k = kept[it->second];
        k.length = torq::jmax (k.length, n.length);
        k.velocity = torq::jmax (k.velocity, n.velocity);
        k.probability = torq::jmax (k.probability, n.probability);
    }

    const auto removed = (int) (notes.size() - kept.size());
    notes = std::move (kept);
    return removed;
}

const ControllerLane* NoteClip::findLane (int controller) const noexcept
{
    for (auto& l : lanes)
        if (l.controller == controller)
            return &l;

    return nullptr;
}

std::optional<float> NoteClip::laneValueAt (const ControllerLane& lane, torq::int64 frame) const noexcept
{
    if (lane.envelope.isEmpty() || frame < position || frame >= getEnd())
        return std::nullopt;

    const auto period = torq::jmax ((torq::int64) 1, getPeriod());
    return torq::jlimit (0.0f, 1.0f, lane.envelope.valueAt ((frame - getOrigin()) % period));
}

double NoteQuantize::lineBeat (torq::int64 k) const noexcept
{
    const auto d = (double) torq::jmax (1, division);

    if (! swings() || k % 2 == 0)
        return (double) k / d;

    const auto pair = (k >= 0 ? k / 2 : (k - 1) / 2);
    return ((double) pair * 2.0 + torq::jlimit (0.5, maxSwing, swing) * 2.0) / d;
}

double NoteQuantize::nearestLine (double beat) const noexcept
{
    const auto d = (double) torq::jmax (1, division);

    if (! swings())
        return std::round (beat * d) / d;

    // The pair the beat is in: its first line, its swung second, and the next pair's first.
    const auto pair = (torq::int64) std::floor (beat * d / 2.0);
    auto best = lineBeat (2 * pair);

    for (auto k : { 2 * pair + 1, 2 * pair + 2 })
        if (std::abs (lineBeat (k) - beat) < std::abs (best - beat))
            best = lineBeat (k);

    return best;
}

torq::MidiMessage NoteClip::laneMessage (int controller, float value, int channel)
{
    const auto v = torq::jlimit (0.0f, 1.0f, value);
    channel = torq::jlimit (1, 16, channel);

    if (controller == ControllerLane::pitchBend)
        return torq::MidiMessage::pitchWheel (channel, torq::jlimit (0, 16383, (int) std::lround (v * 16383.0f)));

    return torq::MidiMessage::controllerEvent (channel, torq::jlimit (0, 127, controller), torq::jlimit (0, 127, (int) std::lround (v * 127.0f)));
}

void NoteClip::addMidi (torq::int64 from, int count, torq::MidiBuffer& midi) const
{
    addMidiFrom (id, position, offset, length, loopLength, channel, notes, lanes, from, count, midi);
}

void NoteClip::addMidiFrom (torq::uint32 clipId, torq::int64 position, torq::int64 offset,
                            torq::int64 length, torq::int64 loopLength, int channel,
                            const std::vector<ClipNote>& notes, const std::vector<ControllerLane>& lanes,
                            torq::int64 from, int count, torq::MidiBuffer& midi)
{
    const auto to = from + count, end = position + length, origin = position - offset;

    // A note cut by the clip's end turns off at the end frame itself, so a block starting there still counts.
    if (count <= 0 || to <= position || from > end)
        return;

    const auto period = torq::jmax ((torq::int64) 1, loopLength > 0 ? loopLength : offset + length);
    const auto firstPass = torq::jmax ((torq::int64) 0, (from - origin) / period - 1);

    const auto laneAt = [&] (const ControllerLane& lane, torq::int64 frame) -> std::optional<float>
    {
        if (lane.envelope.isEmpty() || frame < position || frame >= end)
            return std::nullopt;

        const auto local = frame - origin;
        return lane.envelope.valueAt (loopLength > 0 ? local % loopLength : local);
    };

    // The lanes first, so a note starting at a frame hears the controller's value there: at the
    // clip's start, at each pass's start, and at each step where the rounded value changed.
    for (auto& lane : lanes)
    {
        if (lane.envelope.isEmpty())
            continue;

        const auto steps = (torq::int64) automationStepFrames;
        const auto rounded = [&] (torq::int64 frame) -> int
        {
            const auto v = laneAt (lane, frame);
            return v.has_value() ? (int) std::lround (*v * (lane.controller == ControllerLane::pitchBend ? 16383.0f : 127.0f)) : -1;
        };

        // The latest of the clip's start and the pass starts at or before a frame.
        const auto anchorBefore = [&] (torq::int64 frame) { return torq::jmax (position, origin + ((frame - origin) / period) * period); };
        const auto send = [&] (torq::int64 frame) { midi.addEvent (laneMessage (lane.controller, *laneAt (lane, frame), channel), (int) (frame - from)); };

        if (position >= from && position < to)
            send (position);

        for (auto pass = origin + (firstPass + 1) * period; pass < torq::jmin (to, end); pass += period)
            if (pass > position && pass >= from)
                send (pass);

        for (auto f = ((torq::jmax (from, position + 1) + steps - 1) / steps) * steps; f < torq::jmin (to, end); f += steps)
        {
            const auto anchor = anchorBefore (f);

            if (f == anchor)
                continue;   // sent above

            if (rounded (f) != rounded (torq::jmax (f - steps, anchor)))
                send (f);
        }
    }

    for (auto pass = firstPass; origin + pass * period < torq::jmin (to, end); ++pass)
    {
        const auto passStart = origin + pass * period;

        for (auto& n : notes)
        {
            const auto rawOn = passStart + n.start + (torq::int64) n.microTiming;
            const auto on = torq::jmax (position, rawOn);
            const auto off = torq::jmin (on + torq::jmax ((torq::int64) 1, n.length), end);

            if (n.start >= period || rawOn < position - std::abs ((torq::int64) n.microTiming) || on >= end || off <= on
                || ! playsNote (clipId, n.probability, (size_t) (&n - notes.data()), pass))
                continue;

            const auto reps = torq::jlimit (1, 8, n.ratchets);
            if (reps == 1)
            {
                if (off >= from && off < to)
                    midi.addEvent (torq::MidiMessage::noteOff (torq::jlimit (1, 16, channel), torq::jlimit (0, 127, n.pitch)), (int) (off - from));
            }
            else
            {
                const auto total = off - on;
                for (int r = 0; r < reps; ++r)
                {
                    const auto subOn = on + (total * r) / reps;
                    const auto subOff = torq::jmax (subOn + 1, on + (total * (r + 1)) / reps - (r + 1 < reps ? 1 : 0));
                    if (subOff >= from && subOff < to)
                        midi.addEvent (torq::MidiMessage::noteOff (torq::jlimit (1, 16, channel), torq::jlimit (0, 127, n.pitch)), (int) (subOff - from));
                }
            }
        }

        for (auto& n : notes)
        {
            const auto rawOn = passStart + n.start + (torq::int64) n.microTiming;
            const auto on = torq::jmax (position, rawOn);
            const auto off = torq::jmin (on + torq::jmax ((torq::int64) 1, n.length), end);

            if (n.start >= period || rawOn < position - std::abs ((torq::int64) n.microTiming) || on >= end || off <= on
                || ! playsNote (clipId, n.probability, (size_t) (&n - notes.data()), pass))
                continue;

            const auto reps = torq::jlimit (1, 8, n.ratchets);
            if (reps == 1)
            {
                if (on >= from && on < to)
                    midi.addEvent (torq::MidiMessage::noteOn (torq::jlimit (1, 16, channel), torq::jlimit (0, 127, n.pitch), torq::jlimit (0.0f, 1.0f, n.velocity)), (int) (on - from));
            }
            else
            {
                const auto total = off - on;
                for (int r = 0; r < reps; ++r)
                {
                    const auto subOn = on + (total * r) / reps;
                    if (subOn >= from && subOn < to)
                        midi.addEvent (torq::MidiMessage::noteOn (torq::jlimit (1, 16, channel), torq::jlimit (0, 127, n.pitch), torq::jlimit (0.0f, 1.0f, n.velocity)), (int) (subOn - from));
                }
            }
        }
    }
}

bool NoteClip::playsNote (torq::uint32 clipId, float probability, size_t index, torq::int64 pass) noexcept
{
    if (probability >= 1.0f)
        return true;

    if (probability <= 0.0f)
        return false;

    // A hash of the id, pass and place (MurmurHash3's finalizer), its top 24 bits as the draw.
    auto h = (torq::uint64) clipId * 0x9E3779B97F4A7C15ull ^ (torq::uint64) pass * 0xC2B2AE3D27D4EB4Full ^ (torq::uint64) index * 0x165667B19E3779F9ull;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return (float) (h >> 40) / (float) (1 << 24) < probability;
}

bool NoteClip::plays (size_t index, torq::int64 pass) const noexcept
{
    return playsNote (id, notes[index].probability, index, pass);
}

torq::Range<torq::int64> NoteClip::notesRange() const noexcept
{
    torq::Range<torq::int64> r;
    auto first = true;

    for (auto& n : notes)
    {
        const auto whole = offset + length;
        const torq::Range<torq::int64> span (torq::jlimit ((torq::int64) 0, whole, n.start), torq::jlimit ((torq::int64) 0, whole, n.start + n.length));
        r = first ? span : r.getUnionWith (span);
        first = false;
    }

    return r;
}

//==============================================================================
namespace
{
    /** The value on the line from a to b at frame (a.frame <= frame < b.frame). */
    float between (const AutomationPoint& a, const AutomationPoint& b, torq::int64 frame)
    {
        return a.value + (b.value - a.value) * (float) ((double) (frame - a.frame) / (double) (b.frame - a.frame));
    }

    /** The value at frame, given the index of the first point after it. */
    float valueWith (const std::vector<AutomationPoint>& points, size_t next, torq::int64 frame)
    {
        if (next == 0)
            return points.front().value;

        if (next == points.size())
            return points.back().value;

        return between (points[next - 1], points[next], frame);
    }

    size_t firstAfter (const std::vector<AutomationPoint>& points, torq::int64 frame)
    {
        return (size_t) (std::upper_bound (points.begin(), points.end(), frame,
                                           [] (torq::int64 f, const AutomationPoint& p) { return f < p.frame; })
                         - points.begin());
    }
}

namespace FadeShapes
{
float level (FadeShape shape, torq::int64 frame, torq::int64 length)
{
    if (frame >= length)
        return 1.0f;

    const auto t = (float) frame / (float) length;

    switch (shape)
    {
        case FadeShape::linear:     return t;
        case FadeShape::equalPower: return std::sin (torq::MathConstants<float>::halfPi * t);
        case FadeShape::slow:       return t * t;
        case FadeShape::fast:       return 1.0f - (1.0f - t) * (1.0f - t);
        case FadeShape::sCurve:
        default:                    return 0.5f - 0.5f * std::cos (torq::MathConstants<float>::pi * (float) frame / (float) length);
    }
}

float clipLevel (FadeShape inShape, torq::int64 fadeIn, FadeShape outShape, torq::int64 fadeOut, torq::int64 frame, torq::int64 length)
{
    return level (inShape, frame + 1, fadeIn) * level (outShape, length - 1 - frame, fadeOut);
}

torq::String displayName (FadeShape shape)
{
    switch (shape)
    {
        case FadeShape::linear:     return "Linear";
        case FadeShape::equalPower: return "Equal Power";
        case FadeShape::slow:       return "Slow Start";
        case FadeShape::fast:       return "Fast Start";
        case FadeShape::sCurve:
        default:                    return "S-Curve";
    }
}

torq::String id (FadeShape shape)
{
    switch (shape)
    {
        case FadeShape::linear:     return "linear";
        case FadeShape::equalPower: return "equalPower";
        case FadeShape::slow:       return "slow";
        case FadeShape::fast:       return "fast";
        case FadeShape::sCurve:
        default:                    return "sCurve";
    }
}

FadeShape fromId (const torq::String& name)
{
    for (auto shape : all)
        if (id (shape) == name)
            return shape;

    return FadeShape::sCurve;
}
}

float Envelope::valueAt (torq::int64 frame) const
{
    return points.empty() ? 0.0f : valueWith (points, firstAfter (points, frame), frame);
}

void Envelope::fill (torq::int64 start, float* out, int n) const
{
    if (points.empty())
    {
        std::fill (out, out + n, 0.0f);
        return;
    }

    auto next = firstAfter (points, start);

    for (int i = 0; i < n; ++i)
    {
        const auto frame = start + i;

        while (next < points.size() && points[next].frame <= frame)
            ++next;

        out[i] = valueWith (points, next, frame);
    }
}

int Envelope::add (torq::int64 frame, float value)
{
    frame = torq::jmax ((torq::int64) 0, frame);
    const auto at = firstAfter (points, frame);
    points.insert (points.begin() + (std::ptrdiff_t) at, { frame, value });
    return (int) at;
}

int Envelope::move (int index, torq::int64 frame, float value)
{
    if (! torq::isPositiveAndBelow (index, (int) points.size()))
        return index;

    const auto i = (size_t) index;
    const auto lowest = i > 0 ? points[i - 1].frame : (torq::int64) 0;
    const auto highest = i + 1 < points.size() ? points[i + 1].frame : std::numeric_limits<torq::int64>::max();
    points[i] = { torq::jlimit (lowest, highest, frame), value };
    return index;
}

void Envelope::remove (int index)
{
    if (torq::isPositiveAndBelow (index, (int) points.size()))
        points.erase (points.begin() + index);
}

torq::Range<float> automationRange (AutomationParameter p)
{
    switch (p)
    {
        case AutomationParameter::volume: return { -60.0f, 12.0f };
        case AutomationParameter::pan:    return { -1.0f, 1.0f };
        case AutomationParameter::effect: return { 0.0f, 1.0f };
        case AutomationParameter::surroundX:
        case AutomationParameter::surroundY:
        case AutomationParameter::surroundZ:     return { -1.0f, 1.0f };
        case AutomationParameter::surroundWidth:
        case AutomationParameter::surroundSize:  return { 0.0f, 1.0f };
        case AutomationParameter::lfe:           return { -60.0f, SurroundPan::maxLfeDb };
    }

    return {};
}

const Envelope& SessionTrack::envelope (const AutomationTarget& t) const
{
    static const Envelope none;

    switch (t.parameter)
    {
        case AutomationParameter::volume: return volumeEnvelope;
        case AutomationParameter::pan:    return panEnvelope;
        case AutomationParameter::effect:
            for (auto& e : effectEnvelopes)
                if (e.slotId == t.slotId && e.parameterId == t.parameterId)
                    return e.envelope;

            return none;
        case AutomationParameter::surroundX:
        case AutomationParameter::surroundY:
        case AutomationParameter::surroundWidth:
        case AutomationParameter::lfe:
        case AutomationParameter::surroundZ:
        case AutomationParameter::surroundSize:
            return surroundEnvelopes[(size_t) ((int) t.parameter - (int) AutomationParameter::surroundX)];
    }

    return none;
}

SurroundPan SessionTrack::surroundPanAt (torq::int64 frame) const
{
    auto p = surroundPan;

    if (! readsAutomation())
        return p;

    const auto at = [&] (int i, float setting) { return surroundEnvelopes[(size_t) i].isEmpty() ? setting : surroundEnvelopes[(size_t) i].valueAt (frame); };
    p.x = at (0, p.x);
    p.y = at (1, p.y);
    p.width = at (2, p.width);

    if (! surroundEnvelopes[3].isEmpty())
    {
        const auto db = surroundEnvelopes[3].valueAt (frame);
        p.lfeDb = db <= -60.0f ? SurroundPan::lfeOff : db;
    }

    p.z = at (4, p.z);
    p.size = at (5, p.size);
    return p;
}

float SessionTrack::valueAt (const AutomationTarget& t, torq::int64 frame) const
{
    if (follows (t))
        return envelope (t).valueAt (frame);

    switch (t.parameter)
    {
        case AutomationParameter::volume:        return gainDb;
        case AutomationParameter::pan:           return pan;
        case AutomationParameter::surroundX:     return surroundPan.x;
        case AutomationParameter::surroundY:     return surroundPan.y;
        case AutomationParameter::surroundWidth: return surroundPan.width;
        case AutomationParameter::lfe:           return torq::jmax (-60.0f, surroundPan.lfeDb);
        case AutomationParameter::surroundZ:     return surroundPan.z;
        case AutomationParameter::surroundSize:  return surroundPan.size;
        case AutomationParameter::effect:        break;
    }

    return 0.0f;
}

//==============================================================================
namespace Comp
{
void read (const SessionClip& c, torq::int64 takeZero, int count, torq::AudioBuffer<float>& dest, torq::AudioBuffer<float>& other)
{
    const auto end = takeZero + count;
    constexpr auto lowest = std::numeric_limits<torq::int64>::min(), highest = std::numeric_limits<torq::int64>::max();

    auto readTake = [&c] (int take, torq::AudioBuffer<float>& into, int at, torq::int64 from, int frames)
    {
        const auto* t = torq::isPositiveAndBelow (take, (int) c.takes.size()) ? &c.takes[(size_t) take] : nullptr;

        if (t == nullptr || t->audio == nullptr)
            into.clear (at, frames);
        else
            t->audio->read (into, at, from + t->shift, frames);
    };

    auto segmentStart = [&c] (size_t i) { return i == 0 ? lowest : c.comp[i].from; };
    auto segmentEnd = [&c] (size_t i) { return i + 1 < c.comp.size() ? c.comp[i + 1].from : highest; };

    // Each segment's take, where it plays.
    for (size_t i = 0; i < c.comp.size(); ++i)
    {
        const auto from = torq::jmax (takeZero, segmentStart (i)), to = torq::jmin (end, segmentEnd (i));

        if (from < to)
            readTake (c.comp[i].take, dest, (int) (from - takeZero), from, (int) (to - from));
    }

    if (c.compFade <= 0)
        return;

    // Each join, crossfaded with equal power over compFade frames centred on it (less where a
    // segment beside it is shorter, so no two crossfades meet).
    for (size_t i = 1; i < c.comp.size(); ++i)
    {
        const auto join = c.comp[i].from;
        auto limit = highest;

        if (i > 1)
            limit = torq::jmin (limit, (join - c.comp[i - 1].from) / 2);

        if (i + 1 < c.comp.size())
            limit = torq::jmin (limit, (c.comp[i + 1].from - join) / 2);

        const auto before = torq::jmin (c.compFade / 2, limit), after = torq::jmin (c.compFade - c.compFade / 2, limit);

        const auto width = before + after;
        const auto from = torq::jmax (takeZero, join - before), to = torq::jmin (end, join + after);

        if (width <= 0 || from >= to)
            continue;

        const auto outgoing = c.comp[i - 1].take, incoming = c.comp[i].take;
        const auto at = (int) (from - takeZero), frames = (int) (to - from);

        // dest holds the outgoing take before the join and the incoming after it; other gets
        // the side that is missing.
        if (from < join)
            readTake (incoming, other, at, from, (int) (torq::jmin (to, join) - from));

        if (to > join)
        {
            const auto start = torq::jmax (from, join);
            readTake (outgoing, other, (int) (start - takeZero), start, (int) (to - start));
        }

        for (int ch = 0; ch < dest.getNumChannels(); ++ch)
        {
            auto* d = dest.getWritePointer (ch, at);
            const auto* o = other.getReadPointer (ch, at);

            for (int k = 0; k < frames; ++k)
            {
                const auto frame = from + k;
                const auto x = ((double) (frame - (join - before)) + 0.5) / (double) width;
                const auto gainOut = (float) std::cos (x * torq::MathConstants<double>::halfPi);
                const auto gainIn = (float) std::sin (x * torq::MathConstants<double>::halfPi);
                d[k] = frame < join ? d[k] * gainOut + o[k] * gainIn : o[k] * gainOut + d[k] * gainIn;
            }
        }
    }
}
}

namespace SessionEdits
{
namespace
{
    SessionClip* find (SessionState& s, torq::uint32 clipId)
    {
        const auto where = s.findClip (clipId);
        return where.has_value() ? &s.tracks[(size_t) where->first].clips[(size_t) where->second] : nullptr;
    }

    // A clip the edits may change: there, not locked, and not on a frozen track.
    SessionClip* findUnlocked (SessionState& s, torq::uint32 clipId)
    {
        const auto where = s.findClip (clipId);

        if (! where.has_value() || s.tracks[(size_t) where->first].isFrozen())
            return nullptr;

        auto* c = &s.tracks[(size_t) where->first].clips[(size_t) where->second];
        return ! c->locked ? c : nullptr;
    }

    void limitFades (SessionClip& c)
    {
        c.fadeIn = torq::jlimit ((torq::int64) 0, c.length, c.fadeIn);
        c.fadeOut = torq::jlimit ((torq::int64) 0, c.length - c.fadeIn, c.fadeOut);
    }
}

torq::uint32 addClip (SessionState& s, int track, const torq::File& source, AudioDocument::Snapshot audio, torq::int64 position)
{
    if (track < 0 || track >= (int) s.tracks.size() || ! s.tracks[(size_t) track].takesAudioClips())
    {
        // Six- or eight-channel audio makes a 5.1 or 7.1 track, in a surround master.
        auto& added = s.addTrack();
        added.fiveOne = s.surround && audio != nullptr && audio->getNumChannels() == Surround::fiveOneChannels;
        added.sevenOne = s.surround && audio != nullptr && audio->getNumChannels() == Surround::sevenOneChannels;
        track = (int) s.tracks.size() - 1;
    }

    SessionClip c;
    c.id = s.nextId++;
    c.name = source.getFileNameWithoutExtension();
    c.source = source;
    c.length = audio != nullptr ? audio->getNumFrames() : 0;
    c.audio = std::move (audio);
    c.position = torq::jmax ((torq::int64) 0, position);
    s.tracks[(size_t) track].clips.push_back (std::move (c));
    return s.tracks[(size_t) track].clips.back().id;
}

bool setTrackKind (SessionState& s, torq::uint32 trackId, bool instrument)
{
    const auto t = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& x) { return x.id == trackId; });

    if (t == s.tracks.end() || ! t->takesClips() || t->isPattern || t->isWide() || t->isInstrument == instrument
        || (instrument ? ! t->clips.empty() : ! t->noteClips.empty()))
        return false;

    t->isInstrument = instrument;

    if (instrument)
        t->musical = true;

    return true;
}

bool setTrackMusical (SessionState& s, torq::uint32 trackId, bool musical)
{
    const auto t = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& x) { return x.id == trackId; });

    if (t == s.tracks.end() || t->isBus || t->isControl() || t->isPattern || t->musical == musical)
        return false;

    t->musical = musical;
    return true;
}

int separateClipKinds (SessionState& s)
{
    int added = 0;

    for (size_t i = 0; i < s.tracks.size(); ++i)
    {
        auto& t = s.tracks[i];
        if (t.isPattern)
            continue;

        const auto wrongAudio = t.isInstrument && ! t.clips.empty();
        const auto hasStandaloneNotes = std::any_of (t.noteClips.begin(), t.noteClips.end(), [] (auto& c) { return ! c.isPattern(); });
        const auto wrongNotes = ! t.isInstrument && ! t.isBus && ! t.isControl() && hasStandaloneNotes;

        if (! wrongAudio && ! wrongNotes)
            continue;

        SessionTrack moved;
        moved.id = s.nextId++;
        moved.name = t.name;
        moved.isInstrument = wrongNotes;
        moved.folderId = t.folderId;
        moved.colour = t.colour;

        if (wrongAudio)
            std::swap (moved.clips, t.clips);

        if (wrongNotes)
            std::swap (moved.noteClips, t.noteClips);

        s.tracks.insert (s.tracks.begin() + (long) i + 1, std::move (moved));
        ++added;
        ++i;
    }

    return added;
}

bool moveClip (SessionState& s, torq::uint32 clipId, int toTrack, torq::int64 position)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value() || toTrack < 0 || findUnlocked (s, clipId) == nullptr)
        return false;

    auto& from = s.tracks[(size_t) where->first].clips;
    auto clip = from[(size_t) where->second];

    // A clip that follows the tempo plays the same part of its original from its new beat, at
    // the tempo there (stretched anew).
    const auto span = clip.tempoFollow.follows() ? std::optional<TempoFollow::Span> (TempoFollow::spanOf (s, clip)) : std::nullopt;
    clip.position = torq::jmax ((torq::int64) 0, position);

    if (span.has_value())
        TempoFollow::place (s, clip, *span, s.tempoMap().beatPosition (clip.position));

    if (toTrack < (int) s.tracks.size() && ! s.tracks[(size_t) toTrack].takesAudioClips())
        toTrack = where->first;

    if (toTrack == where->first)
    {
        from[(size_t) where->second] = std::move (clip);
        return true;
    }

    from.erase (from.begin() + where->second);

    if (toTrack >= (int) s.tracks.size())
    {
        s.addTrack();
        toTrack = (int) s.tracks.size() - 1;
    }

    s.tracks[(size_t) toTrack].clips.push_back (std::move (clip));
    return true;
}

bool trimClip (SessionState& s, torq::uint32 clipId, torq::int64 start, torq::int64 end)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || c->audio == nullptr)
        return false;

    // Session frame of audio frame 0; the clip can show any part of the audio from there on.
    const auto audioStart = c->position - c->offset;
    start = torq::jlimit (torq::jmax ((torq::int64) 0, audioStart), audioStart + c->audio->getNumFrames() - 1, start);
    end = torq::jlimit (start + 1, audioStart + c->audio->getNumFrames(), end);

    c->offset = start - audioStart;
    c->position = start;
    c->length = end - start;
    limitFades (*c);
    return true;
}

bool splitClip (SessionState& s, torq::uint32 clipId, torq::int64 frame)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value() || findUnlocked (s, clipId) == nullptr)
        return false;

    auto& clips = s.tracks[(size_t) where->first].clips;
    auto first = clips[(size_t) where->second];

    if (frame <= first.position || frame >= first.getEnd())
        return false;

    auto second = first;
    second.id = s.nextId++;
    first.length = frame - first.position;
    first.fadeOut = 0;
    second.offset += frame - second.position;
    second.length -= frame - second.position;
    second.position = frame;
    second.fadeIn = 0;
    limitFades (first);
    limitFades (second);

    clips[(size_t) where->second] = std::move (first);
    clips.push_back (std::move (second));
    return true;
}

bool setClipTempo (SessionState& s, torq::uint32 clipId, double bpm)
{
    const auto where = s.findClip (clipId);
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! where.has_value() || ! c->takes.empty() || c->audio == nullptr || bpm < 0.0 || (bpm > 0.0 && (bpm < 20.0 || bpm > 400.0))
        || (bpm > 0.0 && c->tempoFollow.follows() && torq::exactlyEqual (bpm, c->tempoFollow.bpm)) || (bpm <= 0.0 && ! c->tempoFollow.follows()))
        return false;

    const auto span = TempoFollow::spanOf (s, *c);

    if (bpm <= 0.0)
    {
        // At its own speed again: its original, the same part of it, from where it starts.
        c->audio = c->tempoFollow.original;
        c->offset = torq::jmax ((torq::int64) 0, (torq::int64) std::llround (span.start));
        c->length = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (span.end) - c->offset);

        for (size_t i = 0; i < c->gainEnvelope.points.size() && i < span.gainFrames.size(); ++i)
            c->gainEnvelope.points[i].frame = (torq::int64) std::llround (span.gainFrames[i]);

        c->tempoFollow = {};
        limitFades (*c);
        return true;
    }

    if (! c->tempoFollow.follows())
        c->tempoFollow.original = c->audio;

    c->tempoFollow.bpm = bpm;
    c->tempoFollow.renderedFor = {};
    TempoFollow::place (s, *c, span, s.tempoMap().beatPosition (c->position));
    s.tracks[(size_t) where->first].musical = true;
    return true;
}

bool setWarpMarkers (SessionState& s, torq::uint32 clipId, std::vector<SessionClip::WarpMarker> warps)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! c->tempoFollow.follows() || warps == c->tempoFollow.warps)
        return false;

    std::sort (warps.begin(), warps.end(), [] (auto& a, auto& b) { return a.frame < b.frame; });
    const auto ordered = std::adjacent_find (warps.begin(), warps.end(), [] (auto& a, auto& b) { return b.frame <= a.frame || b.beat <= a.beat; }) == warps.end();

    if (! ordered || (! warps.empty() && (warps.front().frame <= 0 || warps.front().beat <= 0.0 || warps.back().frame >= c->tempoFollow.original->getNumFrames())))
        return false;

    // The original's first frame stays on its beat; the clip plays the same part of it.
    const auto span = TempoFollow::spanOf (s, *c);
    const auto anchor = TempoFollow::anchorBeat (s, *c);
    c->tempoFollow.warps = std::move (warps);
    c->tempoFollow.renderedFor = {};
    TempoFollow::place (s, *c, span, anchor + TempoFollow::beatOf (c->tempoFollow, span.start, s.sampleRate));
    return true;
}

int sliceClip (SessionState& s, torq::uint32 clipId, std::vector<torq::int64> frames)
{
    // From the last cut back, so the clip keeps its id and the part before each cut.
    std::sort (frames.begin(), frames.end(), std::greater<>());
    frames.erase (std::unique (frames.begin(), frames.end()), frames.end());
    auto made = 0;

    for (const auto f : frames)
        made += splitClip (s, clipId, f) ? 1 : 0;

    return made;
}

bool chooseTake (SessionState& s, torq::uint32 clipId, int index)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! torq::isPositiveAndBelow (index, (int) c->takes.size()) || index == c->activeTake)
        return false;

    const auto& from = c->takes[(size_t) c->activeTake];
    const auto& to = c->takes[(size_t) index];
    const auto offset = c->offset + to.shift - from.shift;
    const auto available = to.audio != nullptr ? to.audio->getNumFrames() : 0;

    // Keep the clip inside the take's audio.
    const auto start = c->position + torq::jmax ((torq::int64) 0, -offset);
    const auto end = torq::jmin (c->getEnd(), c->position - offset + available);

    if (end <= start)
        return false;

    c->source = to.source;
    c->audio = to.audio;
    c->offset = offset + (start - c->position);
    c->length = end - start;
    c->position = start;
    c->activeTake = index;

    // The same moment is to.shift - from.shift frames further into the new take's audio.
    for (auto& p : c->gainEnvelope.points)
        p.frame += to.shift - from.shift;

    limitFades (*c);
    return true;
}

bool compTake (SessionState& s, torq::uint32 clipId, int index, torq::int64 start, torq::int64 end)
{
    auto* c = findUnlocked (s, clipId);
    start = torq::jmax (start, c != nullptr ? c->position : 0);
    end = torq::jmin (end, c != nullptr ? c->getEnd() : 0);

    if (c == nullptr || ! torq::isPositiveAndBelow (index, (int) c->takes.size()) || end <= start)
        return false;

    const auto from = c->takeZeroFrame (start), to = c->takeZeroFrame (end);
    const auto clipStart = c->takeZeroFrame (c->position);
    auto old = c->comp.empty() ? std::vector<SessionClip::CompSegment> { { 0, c->activeTake } } : c->comp;
    old.front().from = std::numeric_limits<torq::int64>::min();   // the first plays from the start, whatever its from
    const auto after = c->takeAt (to);

    std::vector<SessionClip::CompSegment> comp;

    for (size_t i = 0; i < old.size(); ++i)
        if (i == 0 || old[i].from < from)
            comp.push_back (old[i]);

    comp.push_back ({ from, index });

    // A range reaching the clip's end plays on past it.
    if (end < c->getEnd())
    {
        comp.push_back ({ to, after });

        for (size_t i = 1; i < old.size(); ++i)
            if (old[i].from > to)
                comp.push_back (old[i]);
    }

    // Tidy: of segments starting together the last plays; a segment starting at or before the
    // clip's start makes those before it unheard; neighbours alike join.
    std::vector<SessionClip::CompSegment> tidy;

    for (auto& seg : comp)
    {
        while (! tidy.empty() && (seg.from <= tidy.back().from || seg.from <= clipStart))
            tidy.pop_back();

        if (tidy.empty() || tidy.back().take != seg.take)
            tidy.push_back (seg);
    }

    tidy.front().from = clipStart;

    if (tidy.size() == 1 && tidy.front().take == c->activeTake)
        tidy.clear();

    auto current = c->comp;

    if (! current.empty())
        current.front().from = clipStart;

    if (tidy == current)
        return false;

    c->comp = std::move (tidy);

    if (c->compFade < 0)
        c->compFade = (torq::int64) std::llround (s.sampleRate * 0.01);

    return true;
}

bool playTakeThroughout (SessionState& s, torq::uint32 clipId, int index)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! torq::isPositiveAndBelow (index, (int) c->takes.size()))
        return false;

    if (index == c->activeTake)
    {
        if (c->comp.empty())
            return false;

        c->comp.clear();
        return true;
    }

    const auto comp = std::move (c->comp);
    c->comp.clear();

    if (chooseTake (s, clipId, index))
        return true;

    c->comp = comp;
    return false;
}

bool setCompFade (SessionState& s, torq::uint32 clipId, torq::int64 frames)
{
    auto* c = findUnlocked (s, clipId);
    frames = torq::jlimit ((torq::int64) 0, (torq::int64) std::llround (s.sampleRate), frames);

    if (c == nullptr || c->compFade == frames)
        return false;

    c->compFade = frames;
    return true;
}

AudioDocument::Snapshot compAudio (const SessionClip& c)
{
    if (c.comp.empty() || c.takes.empty() || c.length <= 0 || c.length > std::numeric_limits<int>::max())
        return nullptr;

    auto channels = 0;

    for (auto& t : c.takes)
        if (t.audio != nullptr)
            channels = torq::jmax (channels, t.audio->getNumChannels());

    if (channels == 0)
        return nullptr;

    torq::AudioBuffer<float> out (channels, (int) c.length), other (channels, (int) c.length);
    Comp::read (c, c.takeZeroFrame (c.position), (int) c.length, out, other);
    return AudioEdits::fromBuffer (std::move (out));
}

bool flattenComp (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot audio)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || c->comp.empty() || c->takes.empty() || audio == nullptr || audio->getNumFrames() != c->length)
        return false;

    // The new take starts where the clip does: its frame 0 is take-0 frame takeZeroFrame (position).
    const auto shift = -c->takeZeroFrame (c->position);
    const auto oldShift = c->takes[(size_t) c->activeTake].shift;

    for (auto& p : c->gainEnvelope.points)
        p.frame += shift - oldShift;

    c->takes.push_back ({ file, audio, shift });
    c->activeTake = (int) c->takes.size() - 1;
    c->source = file;
    c->audio = std::move (audio);
    c->offset = 0;
    c->comp.clear();
    return true;
}

bool removeClip (SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value() || findUnlocked (s, clipId) == nullptr)
        return false;

    auto& clips = s.tracks[(size_t) where->first].clips;
    clips.erase (clips.begin() + where->second);
    return true;
}

bool setClipColour (SessionState& s, torq::uint32 clipId, int colour)
{
    auto* c = find (s, clipId);

    if (! torq::isPositiveAndBelow (colour, (int) TrackColours::palette.size()))
        colour = -1;

    if (c == nullptr || c->colour == colour)
        return false;

    c->colour = colour;
    return true;
}

bool setClipGainEnvelope (SessionState& s, torq::uint32 clipId, Envelope envelope)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr)
        return false;

    for (auto& p : envelope.points)
        p.value = torq::jlimit (SessionClip::minGainDb, SessionClip::maxGainDb, p.value);

    c->gainEnvelope = std::move (envelope);
    return true;
}

torq::uint32 groupClips (SessionState& s, const std::vector<torq::uint32>& clipIds)
{
    std::vector<SessionClip*> clips;

    for (auto id : clipIds)
        if (auto* c = find (s, id); c != nullptr && std::find (clips.begin(), clips.end(), c) == clips.end())
            clips.push_back (c);

    if (clips.size() < 2)
        return 0;

    const auto groupId = s.nextId++;

    for (auto* c : clips)
        c->groupId = groupId;

    return groupId;
}

bool ungroupClips (SessionState& s, const std::vector<torq::uint32>& clipIds)
{
    std::set<torq::uint32> groups;

    for (auto id : clipIds)
        if (const auto* c = find (s, id); c != nullptr && c->groupId != 0)
            groups.insert (c->groupId);

    for (auto& t : s.tracks)
        for (auto& c : t.clips)
            if (groups.count (c.groupId) > 0)
                c.groupId = 0;

    return ! groups.empty();
}

std::vector<torq::uint32> clipGroup (const SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value())
        return {};

    const auto groupId = s.tracks[(size_t) where->first].clips[(size_t) where->second].groupId;

    if (groupId == 0)
        return { clipId };

    std::vector<torq::uint32> ids;

    for (auto& t : s.tracks)
        for (auto& c : t.clips)
            if (c.groupId == groupId)
                ids.push_back (c.id);

    return ids;
}

bool setClipMuted (SessionState& s, torq::uint32 clipId, bool muted)
{
    auto* c = find (s, clipId);
    const auto where = s.findClip (clipId);

    // A frozen track plays its frozen audio, so muting its clips would change nothing heard.
    if (c == nullptr || c->muted == muted || s.tracks[(size_t) where->first].isFrozen())
        return false;

    c->muted = muted;
    return true;
}

torq::int64 zeroCrossingNear (const SessionClip& c, torq::int64 frame, torq::int64 within)
{
    if (c.audio == nullptr || within <= 0)
        return frame;

    // With a comp, the take it plays at that frame, as if it played it throughout.
    if (! c.comp.empty() && ! c.takes.empty())
    {
        const auto& take = c.takes[(size_t) c.takeAt (c.takeZeroFrame (frame))];
        auto as = c;
        as.comp.clear();
        as.takes.clear();
        as.audio = take.audio;
        as.offset = c.takeZeroFrame (c.position) + take.shift;
        return zeroCrossingNear (as, frame, within);
    }

    // Session frames [first, last] whose audio frame and the one before it exist.
    const auto audioStart = c.position - c.offset;
    const auto first = torq::jmax (frame - within, audioStart + 1);
    const auto last = torq::jmin (frame + within, audioStart + c.audio->getNumFrames() - 1);

    if (last < first)
        return frame;

    const auto count = (int) (last - first + 2);
    torq::AudioBuffer<float> b (c.audio->getNumChannels(), count);
    c.audio->read (b, 0, first - 1 - audioStart, count);
    std::vector<float> sum ((size_t) count, 0.0f);

    for (int ch = 0; ch < b.getNumChannels(); ++ch)
        for (int i = 0; i < count; ++i)
            sum[(size_t) i] += b.getSample (ch, i);

    std::optional<torq::int64> best;

    for (int i = 1; i < count; ++i)
    {
        const auto before = sum[(size_t) i - 1], at = sum[(size_t) i];

        if (torq::exactlyEqual (at, 0.0f) || (before < 0.0f) != (at < 0.0f))
        {
            const auto candidate = first + i - 1;

            if (! best.has_value() || std::abs (candidate - frame) < std::abs (*best - frame))
                best = candidate;
        }
    }

    return best.value_or (frame);
}

bool setClipLocked (SessionState& s, torq::uint32 clipId, bool locked)
{
    auto* c = find (s, clipId);

    if (c == nullptr || c->locked == locked)
        return false;

    c->locked = locked;
    return true;
}

bool crossfade (SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value() || findUnlocked (s, clipId) == nullptr)
        return false;

    auto& clips = s.tracks[(size_t) where->first].clips;
    auto& clip = clips[(size_t) where->second];
    auto changed = false;

    for (auto& other : clips)
    {
        if (other.id == clip.id || other.locked)
            continue;

        if (other.position < clip.position && other.getEnd() > clip.position && other.getEnd() < clip.getEnd())
        {
            clip.fadeIn = other.fadeOut = other.getEnd() - clip.position;
            limitFades (other);
            changed = true;
        }
        else if (other.position > clip.position && other.position < clip.getEnd() && other.getEnd() > clip.getEnd())
        {
            clip.fadeOut = other.fadeIn = clip.getEnd() - other.position;
            limitFades (other);
            changed = true;
        }
    }

    limitFades (clip);
    return changed;
}

bool setClipGain (SessionState& s, torq::uint32 clipId, float gainDb)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr)
        return false;

    c->gainDb = torq::jlimit (SessionClip::minGainDb, SessionClip::maxGainDb, gainDb);
    return true;
}

bool normalizeClip (SessionState& s, torq::uint32 clipId, float peakDb)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || c->audio == nullptr)
        return false;

    // What the clip plays: its comp, rendered, or its audio from its offset.
    const auto comp = compAudio (*c);
    const auto& audio = comp != nullptr ? *comp : *c->audio;
    const auto from = comp != nullptr ? 0 : c->offset;
    auto peak = 0.0f;

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        const auto range = audio.getPeak (ch, from, from + c->length);
        peak = torq::jmax (peak, std::abs (range.getStart()), std::abs (range.getEnd()));
    }

    if (peak <= 0.0f)
        return false;

    return setClipGain (s, clipId, peakDb - torq::Decibels::gainToDecibels (peak, -1000.0f));
}

bool setClipFades (SessionState& s, torq::uint32 clipId, torq::int64 fadeIn, torq::int64 fadeOut)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr)
        return false;

    c->fadeIn = fadeIn;
    c->fadeOut = fadeOut;
    limitFades (*c);
    return true;
}

torq::uint32 placeClip (SessionState& s, int track, const SessionClip& clip, torq::int64 position)
{
    if (track < 0 || track >= (int) s.tracks.size() || ! s.tracks[(size_t) track].takesAudioClips())
    {
        s.addTrack();
        track = (int) s.tracks.size() - 1;
    }

    auto copy = clip;
    copy.id = s.nextId++;
    copy.locked = false;
    copy.groupId = 0;
    copy.position = torq::jmax ((torq::int64) 0, position);
    clearRange (s, track, copy.position, copy.getEnd());
    s.tracks[(size_t) track].clips.push_back (std::move (copy));
    return s.tracks[(size_t) track].clips.back().id;
}

int repeatClip (SessionState& s, torq::uint32 clipId, torq::int64 until)
{
    const auto where = s.findClip (clipId);

    if (! where.has_value())
        return 0;

    const auto clip = s.tracks[(size_t) where->first].clips[(size_t) where->second];
    auto copies = 0;

    for (auto at = clip.getEnd(); at < until && clip.length > 0; at += clip.length)
    {
        const auto id = placeClip (s, where->first, clip, at);

        if (at + clip.length > until)
            trimClip (s, id, at, until);

        ++copies;
    }

    return copies;
}

AudioDocument::Snapshot reversedAudio (const SessionClip& c)
{
    if (c.audio == nullptr || c.length <= 0)
        return nullptr;

    const AudioSnapshot part (c.audio->getNumChannels(), c.audio->slice (c.offset, c.offset + c.length));
    return AudioEdits::reverse (part, 0, part.getNumFrames());
}

}

namespace
{
    /** An envelope's line across [start, end), from 0: its value at start, its points inside,
        and its value at the last frame. Empty for an empty envelope. */
    Envelope lineAcross (const Envelope& e, torq::int64 start, torq::int64 end)
    {
        if (e.isEmpty())
            return {};

        Envelope out;
        out.points.push_back ({ 0, e.valueAt (start) });

        for (auto& p : e.points)
            if (p.frame > start && p.frame < end - 1)
                out.points.push_back ({ p.frame - start, p.value });

        if (end - 1 > start)
            out.points.push_back ({ end - 1 - start, e.valueAt (end - 1) });

        return out;
    }
}

namespace SessionEdits
{
namespace
{
    /** Whether processed takes fit a clip: none (its takes go), or one for each, every other
        take as long as the processed audio. */
    bool takesMatch (const SessionClip& c, const std::vector<SessionClip::Take>& takes, torq::int64 frames)
    {
        if (takes.empty())
            return true;

        if (takes.size() != c.takes.size())
            return false;

        for (size_t i = 0; i < takes.size(); ++i)
            if ((int) i != c.activeTake && (takes[i].audio == nullptr || takes[i].audio->getNumFrames() != frames))
                return false;

        return true;
    }

    /** After the clip's audio is replaced by processed audio (saved as file): its takes, each
        processed alike from the part the clip played so all start at 0; or none. */
    void keepTakes (SessionClip& c, const torq::File& file, std::vector<SessionClip::Take> takes)
    {
        if (takes.empty())
        {
            c.takes.clear();
            c.activeTake = 0;
            c.comp.clear();
            return;
        }

        takes[(size_t) c.activeTake] = { file, c.audio, 0 };

        for (auto& t : takes)
            t.shift = 0;

        c.takes = std::move (takes);
    }

    /** After the part a clip played (from take-0 frame base, length frames) is replaced by
        processed takes that start at 0 and are scale times as long (back to front when
        reversed): its comp, moved to match. */
    void remapComp (SessionClip& c, torq::int64 base, torq::int64 length, double scale, bool reversed)
    {
        if (c.comp.size() < 2)
        {
            if (! c.comp.empty())
                c.comp.front().from = 0;

            return;
        }

        const auto newLength = (torq::int64) std::llround ((double) length * scale);
        auto moved = [&] (torq::int64 from) { return (torq::int64) std::llround ((double) (from - base) * scale); };
        std::vector<SessionClip::CompSegment> comp;

        if (! reversed)
        {
            for (auto& seg : c.comp)
                comp.push_back ({ moved (seg.from), seg.take });

            comp.front().from = 0;
        }
        else
        {
            comp.push_back ({ 0, c.comp.back().take });

            for (auto i = c.comp.size() - 1; i >= 1; --i)
                comp.push_back ({ newLength - moved (c.comp[i].from), c.comp[i - 1].take });
        }

        c.comp = std::move (comp);
    }
}

bool reverseClip (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot reversed,
                  std::vector<SessionClip::Take> takes)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || reversed == nullptr || ! takesMatch (*c, takes, reversed->getNumFrames()))
        return false;

    c->tempoFollow = {};   // the new audio is what was heard, and plays at its own speed from now on

    if (! takes.empty())
        remapComp (*c, c->takeZeroFrame (c->position), c->length, 1.0, true);

    // The line across the part heard, back to front, as the new audio is.
    auto line = lineAcross (c->gainEnvelope, c->offset, c->offset + c->length);
    std::reverse (line.points.begin(), line.points.end());

    for (auto& p : line.points)
        p.frame = c->length - 1 - p.frame;

    c->gainEnvelope = std::move (line);
    c->source = file;
    c->length = reversed->getNumFrames();
    c->audio = std::move (reversed);
    c->offset = 0;
    std::swap (c->fadeIn, c->fadeOut);
    keepTakes (*c, file, std::move (takes));
    limitFades (*c);
    return true;
}

AudioDocument::Snapshot stretchedAudio (const SessionClip& c, double ratio, double sampleRate, const std::function<bool (float)>& progress)
{
    if (c.audio == nullptr || c.length <= 0)
        return nullptr;

    torq::AudioBuffer<float> part (c.audio->getNumChannels(), (int) c.length);
    c.audio->read (part, 0, c.offset, (int) c.length);
    auto stretched = TimeStretch::stretch (part, ratio, sampleRate, progress);
    return stretched.getNumSamples() > 0 ? AudioEdits::fromBuffer (std::move (stretched)) : nullptr;
}

AudioDocument::Snapshot pitchedAudio (const SessionClip& c, double semitones, double sampleRate, const std::function<bool (float)>& progress)
{
    if (c.audio == nullptr || c.length <= 0)
        return nullptr;

    torq::AudioBuffer<float> part (c.audio->getNumChannels(), (int) c.length);
    c.audio->read (part, 0, c.offset, (int) c.length);
    auto shifted = TimeStretch::shiftPitch (part, semitones, sampleRate, progress);
    return shifted.getNumSamples() > 0 ? AudioEdits::fromBuffer (std::move (shifted)) : nullptr;
}

torq::Range<torq::int64> pitchRange (const SessionClip& c, torq::Range<torq::int64> timeSelection)
{
    const torq::Range<torq::int64> played (c.position, c.getEnd());
    const auto under = played.getIntersectionWith (timeSelection);
    const auto in = under.isEmpty() ? played : under;
    return in - c.position + c.offset;
}

AudioDocument::Snapshot playedPart (const SessionClip& c, const AudioDocument::Snapshot& audio)
{
    if (audio == nullptr || c.length <= 0 || c.offset + c.length > audio->getNumFrames())
        return nullptr;

    torq::AudioBuffer<float> part (audio->getNumChannels(), (int) c.length);
    audio->read (part, 0, c.offset, (int) c.length);
    return AudioEdits::fromBuffer (std::move (part));
}

SessionClip takeAsPlayed (const SessionClip& c, int take)
{
    auto copy = c;
    copy.takes.clear();
    copy.activeTake = 0;

    if (! torq::isPositiveAndBelow (take, (int) c.takes.size()) || take == c.activeTake || c.takes[(size_t) take].audio == nullptr || c.length <= 0)
        return copy;

    const auto& from = c.takes[(size_t) c.activeTake];
    const auto& to = c.takes[(size_t) take];
    torq::AudioBuffer<float> part (to.audio->getNumChannels(), (int) c.length);
    to.audio->read (part, 0, c.offset + to.shift - from.shift, (int) c.length);
    copy.source = to.source;
    copy.audio = AudioEdits::fromBuffer (std::move (part));
    copy.offset = 0;
    return copy;
}

bool replaceActiveTake (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot audio)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || audio == nullptr || c->length <= 0 || audio->getNumFrames() != c->length)
        return false;

    if (c->takes.empty())
        return stretchClip (s, clipId, file, std::move (audio));

    // Each take read from where it was against the clip, now that the active one starts at 0.
    const auto activeShift = c->takes[(size_t) c->activeTake].shift;

    for (auto& seg : c->comp)
        seg.from -= c->offset - activeShift;

    for (auto& t : c->takes)
        t.shift = t.shift - activeShift + c->offset;

    auto& active = c->takes[(size_t) c->activeTake];
    active.source = file;
    active.audio = audio;
    active.shift = 0;

    for (auto& p : c->gainEnvelope.points)
        p.frame -= c->offset;

    c->source = file;
    c->audio = std::move (audio);
    c->offset = 0;
    return true;
}

bool addEditedTake (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot audio)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || c->tempoFollow.follows() || audio == nullptr || audio->getNumFrames() <= 0)
        return false;

    // What it played stays one take away: a clip without takes gets its audio as its first.
    if (c->takes.empty())
        c->takes.push_back ({ c->source, c->audio, 0 });

    // The new take starts where the clip does, as Flatten Comp's does.
    const auto shift = -c->takeZeroFrame (c->position);
    const auto oldShift = c->takes[(size_t) c->activeTake].shift;

    for (auto& p : c->gainEnvelope.points)
        p.frame += shift - oldShift;

    c->takes.push_back ({ file, audio, shift });
    c->activeTake = (int) c->takes.size() - 1;
    c->source = file;
    c->length = audio->getNumFrames();
    c->audio = std::move (audio);
    c->offset = 0;
    c->comp.clear();
    limitFades (*c);
    return true;
}

bool replaceOriginal (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot original)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! c->tempoFollow.follows() || original == nullptr
        || original->getNumFrames() != c->tempoFollow.original->getNumFrames())
        return false;

    c->source = file;
    c->tempoFollow.original = std::move (original);
    c->tempoFollow.renderedFor = {};
    return true;
}

bool setClipEffects (SessionState& s, torq::uint32 clipId, double semitones, const torq::String& chain)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || ! std::isfinite (semitones) || std::abs (semitones) > SessionClip::Effects::maxSemitones)
        return false;

    // The chain kept as one line of its XML, so the same chain is always the same text.
    torq::String tidy;

    if (chain.isNotEmpty())
    {
        const auto xml = torq::parseXML (chain);

        if (xml == nullptr || ! xml->hasTagName ("TORQWAVE_RACK"))
            return false;

        if (xml->getNumChildElements() > 0)
            tidy = xml->toString (torq::XmlElement::TextFormat().singleLine().withoutHeader());
    }

    if (torq::exactlyEqual (semitones, c->effects.semitones) && tidy == c->effects.chain)
        return false;

    c->effects.semitones = semitones;
    c->effects.chain = tidy;
    c->effects.rendered = nullptr;
    c->effects.renderedFor = {};
    return true;
}

bool stretchClip (SessionState& s, torq::uint32 clipId, const torq::File& file, AudioDocument::Snapshot stretched, bool keepEnd,
                  std::vector<SessionClip::Take> takes)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || stretched == nullptr || c->length <= 0 || (keepEnd && stretched->getNumFrames() > c->getEnd()))
        return false;

    if (! takesMatch (*c, takes, stretched->getNumFrames()))
        return false;

    c->tempoFollow = {};   // the new audio is what was heard, and plays at its own speed from now on

    if (! takes.empty())
        remapComp (*c, c->takeZeroFrame (c->position), c->length, (double) stretched->getNumFrames() / (double) c->length, false);

    if (keepEnd)
        c->position = c->getEnd() - stretched->getNumFrames();

    const auto scale = (double) stretched->getNumFrames() / (double) c->length;
    auto line = lineAcross (c->gainEnvelope, c->offset, c->offset + c->length);

    for (auto& p : line.points)
        p.frame = (torq::int64) std::llround ((double) p.frame * scale);

    c->gainEnvelope = std::move (line);
    c->source = file;
    c->length = stretched->getNumFrames();
    c->audio = std::move (stretched);
    c->offset = 0;
    c->fadeIn = (torq::int64) std::llround ((double) c->fadeIn * scale);
    c->fadeOut = (torq::int64) std::llround ((double) c->fadeOut * scale);

    keepTakes (*c, file, std::move (takes));
    limitFades (*c);
    return true;
}

int fitRegionsToClips (SessionState& s)
{
    auto changed = 0;

    for (auto& m : s.markers)
    {
        if (! m.isRegion())
            continue;

        const torq::Range<torq::int64> region (m.start, m.getEnd());
        torq::Range<torq::int64> span;
        auto any = false;

        for (auto& t : s.tracks)
            for (auto& c : t.clips)
                if (const auto overlap = region.getIntersectionWith ({ c.position, c.getEnd() }); ! overlap.isEmpty())
                {
                    span = any ? span.getUnionWith (overlap) : overlap;
                    any = true;
                }

        if (any && span != region)
        {
            m.start = span.getStart();
            m.length = span.getLength();
            ++changed;
        }
    }

    MarkerEdits::sort (s.markers);
    return changed;
}

int regionsOverClips (SessionState& s)
{
    std::vector<torq::Range<torq::int64>> spans;

    for (auto& t : s.tracks)
        for (auto& c : t.clips)
            if (c.length > 0)
                spans.emplace_back (c.position, c.getEnd());

    std::sort (spans.begin(), spans.end(), [] (auto a, auto b) { return a.getStart() < b.getStart(); });
    std::vector<torq::Range<torq::int64>> groups;

    for (auto span : spans)
    {
        if (! groups.empty() && span.getStart() <= groups.back().getEnd())
            groups.back() = groups.back().getUnionWith (span);
        else
            groups.push_back (span);
    }

    auto added = 0;

    for (auto group : groups)
    {
        if (std::any_of (s.markers.begin(), s.markers.end(), [group] (const Marker& m)
                         { return m.isRegion() && m.start == group.getStart() && m.getEnd() == group.getEnd(); }))
            continue;

        s.markers.push_back ({ group.getStart(), group.getLength(), MarkerEdits::nextName (s.markers, true) });
        ++added;
    }

    MarkerEdits::sort (s.markers);
    return added;
}

bool setClipFadeShape (SessionState& s, torq::uint32 clipId, bool fadeOut, FadeShape shape)
{
    auto* c = findUnlocked (s, clipId);

    if (c == nullptr || (fadeOut ? c->fadeOutShape : c->fadeInShape) == shape)
        return false;

    (fadeOut ? c->fadeOutShape : c->fadeInShape) = shape;
    return true;
}

namespace
{
    // The session frames a clip's audio reaches, from where its first frame plays (not before 0).
    std::pair<torq::int64, torq::int64> audioReach (const SessionClip& c)
    {
        const auto first = c.position - c.offset;
        return { torq::jmax ((torq::int64) 0, first), first + c.audio->getNumFrames() };
    }

    bool makesCrossfade (const SessionClip& out, const SessionClip& in)
    {
        const auto overlap = out.getEnd() - in.position;
        return out.audio != nullptr && in.audio != nullptr && out.position < in.position && overlap > 0 && out.getEnd() < in.getEnd()
               && out.fadeOut == overlap && in.fadeIn == overlap;
    }

    // How far a crossfade between these clips may reach: from the in clip's first audio, after the
    // out clip's fade in and first frame, to the out clip's last audio, before the in clip's fade
    // out and last frame.
    std::pair<torq::int64, torq::int64> crossfadeLimits (const SessionClip& out, const SessionClip& in)
    {
        return { torq::jmax (audioReach (in).first, out.position + torq::jmax ((torq::int64) 1, out.fadeIn)),
                 torq::jmin (audioReach (out).second, in.getEnd() - torq::jmax ((torq::int64) 1, in.fadeOut)) };
    }

    // The out clip ends at `end` and the in clip starts at `start`, its audio staying where it is in
    // time, and both fade over [start, end).
    void overlapAt (SessionClip& out, SessionClip& in, torq::int64 start, torq::int64 end)
    {
        out.length = end - out.position;
        in.offset += start - in.position;
        in.length -= start - in.position;
        in.position = start;
        out.fadeOut = in.fadeIn = end - start;
        limitFades (out);
        limitFades (in);
    }

    // Both clips of a crossfade, when neither is locked or on a frozen track.
    std::pair<SessionClip*, SessionClip*> unlockedPair (SessionState& s, torq::uint32 outId, torq::uint32 inId)
    {
        auto* out = findUnlocked (s, outId);
        auto* in = findUnlocked (s, inId);
        return out != nullptr && in != nullptr ? std::pair (out, in) : std::pair<SessionClip*, SessionClip*> (nullptr, nullptr);
    }
}

std::vector<Crossfade> crossfadesOn (const SessionState& s, int track)
{
    std::vector<Crossfade> found;

    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()))
        return found;

    const auto& clips = s.tracks[(size_t) track].clips;

    for (const auto& out : clips)
        for (const auto& in : clips)
            if (makesCrossfade (out, in))
                found.push_back ({ out.id, in.id, track, in.position, out.getEnd() });

    std::sort (found.begin(), found.end(), [] (const Crossfade& a, const Crossfade& b) { return a.start < b.start; });
    return found;
}

std::optional<Crossfade> crossfadeAt (const SessionState& s, int track, torq::int64 frame)
{
    for (const auto& x : crossfadesOn (s, track))
        if (frame >= x.start && frame < x.end)
            return x;

    return std::nullopt;
}

std::vector<Crossfade> crossfadesIn (const SessionState& s, torq::int64 start, torq::int64 end)
{
    std::vector<Crossfade> found;

    for (int t = 0; t < (int) s.tracks.size(); ++t)
        for (const auto& x : crossfadesOn (s, t))
            if (x.start < end && x.end > start)
                found.push_back (x);

    return found;
}

std::optional<Crossfade> crossfadeBetween (const SessionState& s, torq::uint32 outId, torq::uint32 inId)
{
    const auto o = s.findClip (outId), i = s.findClip (inId);

    if (! o.has_value() || ! i.has_value() || o->first != i->first)
        return std::nullopt;

    const auto& clips = s.tracks[(size_t) o->first].clips;
    const auto& out = clips[(size_t) o->second];
    const auto& in = clips[(size_t) i->second];

    if (! makesCrossfade (out, in))
        return std::nullopt;

    return Crossfade { outId, inId, o->first, in.position, out.getEnd() };
}

bool setCrossfadeLength (SessionState& s, torq::uint32 outId, torq::uint32 inId, torq::int64 length)
{
    const auto x = crossfadeBetween (s, outId, inId);
    const auto [out, in] = unlockedPair (s, outId, inId);

    if (! x.has_value() || out == nullptr || length < 2)
        return false;

    // Half before the join and half after it, both shortened alike to what the shorter side allows.
    const auto join = x->join();
    const auto [from, to] = crossfadeLimits (*out, *in);
    const auto room = torq::jmin (join - from, to - join);
    const auto before = torq::jmin (length / 2, room), after = torq::jmin (length - length / 2, room);

    if (before < 1 || after < 1 || (join - before == x->start && join + after == x->end))
        return false;

    overlapAt (*out, *in, join - before, join + after);
    return true;
}

bool moveCrossfade (SessionState& s, torq::uint32 outId, torq::uint32 inId, torq::int64 join)
{
    const auto x = crossfadeBetween (s, outId, inId);
    const auto [out, in] = unlockedPair (s, outId, inId);

    if (! x.has_value() || out == nullptr)
        return false;

    const auto [from, to] = crossfadeLimits (*out, *in);
    const auto length = x->length();

    if (to - length < from)
        return false;

    const auto start = torq::jlimit (from, to - length, join - length / 2);

    if (start == x->start)
        return false;

    overlapAt (*out, *in, start, start + length);
    return true;
}

bool setCrossfadeShapes (SessionState& s, torq::uint32 outId, torq::uint32 inId, FadeShape outShape, FadeShape inShape)
{
    const auto [out, in] = unlockedPair (s, outId, inId);

    if (! crossfadeBetween (s, outId, inId).has_value() || out == nullptr || (out->fadeOutShape == outShape && in->fadeInShape == inShape))
        return false;

    out->fadeOutShape = outShape;
    in->fadeInShape = inShape;
    return true;
}

bool removeCrossfade (SessionState& s, torq::uint32 outId, torq::uint32 inId)
{
    const auto x = crossfadeBetween (s, outId, inId);
    const auto [out, in] = unlockedPair (s, outId, inId);

    if (! x.has_value() || out == nullptr)
        return false;

    overlapAt (*out, *in, x->join(), x->join());
    return true;
}

torq::String crossfadeClips (SessionState& s, torq::uint32 a, torq::uint32 b, torq::int64 length, FadeShape outShape, FadeShape inShape)
{
    const auto wa = s.findClip (a), wb = s.findClip (b);

    if (a == b || ! wa.has_value() || ! wb.has_value())
        return "Choose two audio clips.";

    if (wa->first != wb->first)
        return "The two clips must be on one track.";

    auto* first = findUnlocked (s, a);
    auto* second = findUnlocked (s, b);

    if (first == nullptr || second == nullptr)
        return "A locked clip, or one on a frozen track, can't be crossfaded.";

    if (first->audio == nullptr || second->audio == nullptr)
        return "Only audio clips crossfade.";

    if (second->position < first->position)
        std::swap (first, second);

    auto& out = *first;
    auto& in = *second;

    if (out.position == in.position || in.getEnd() <= out.getEnd())
        return "One clip lies over the whole of the other.";

    if (out.getEnd() < in.position)
        return "The clips must touch or overlap to be crossfaded.";

    if (length < 2)
        return "The crossfade must be at least 2 samples long.";

    // Where they meet: where they touch, or the middle of their overlap.
    const auto join = in.position + (out.getEnd() - in.position) / 2;
    const auto [from, to] = crossfadeLimits (out, in);
    const auto room = torq::jmin (join - from, to - join);

    if (room < 1)
        return "There is no audio beyond where the clips meet to crossfade with. Trim them shorter to make some.";

    const auto before = torq::jmin (length / 2, room), after = torq::jmin (length - length / 2, room);
    overlapAt (out, in, join - before, join + after);
    out.fadeOutShape = outShape;
    in.fadeInShape = inShape;
    return {};
}

bool clearRange (SessionState& s, int track, torq::int64 start, torq::int64 end)
{
    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()) || end <= start || s.tracks[(size_t) track].isFrozen())
        return false;

    auto& clips = s.tracks[(size_t) track].clips;
    std::vector<SessionClip> kept;
    auto changed = false;

    for (auto& c : clips)
    {
        if (end <= c.position || start >= c.getEnd() || c.locked)
        {
            kept.push_back (c);
            continue;
        }

        changed = true;

        if (start > c.position)
        {
            auto left = c;
            left.length = start - c.position;
            left.fadeOut = 0;
            limitFades (left);
            kept.push_back (std::move (left));
        }

        if (end < c.getEnd())
        {
            auto right = c;
            right.id = start > c.position ? s.nextId++ : c.id;
            right.offset += end - c.position;
            right.length = c.getEnd() - end;
            right.position = end;
            right.fadeIn = 0;
            limitFades (right);
            kept.push_back (std::move (right));
        }
    }

    clips = std::move (kept);
    return changed;
}

torq::uint32 recordClip (SessionState& s, int track, const torq::File& source, AudioDocument::Snapshot audio, torq::int64 position)
{
    if (audio != nullptr && torq::isPositiveAndBelow (track, (int) s.tracks.size()) && s.tracks[(size_t) track].takesAudioClips())
        clearRange (s, track, position, position + audio->getNumFrames());

    return addClip (s, track, source, std::move (audio), position);
}

torq::uint32 recordTakes (SessionState& s, int track, const torq::File& source, AudioDocument::Snapshot audio,
                          torq::int64 position, torq::int64 length, const std::vector<torq::int64>& offsets)
{
    if (audio == nullptr || offsets.empty() || length <= 0)
        return 0;

    if (torq::isPositiveAndBelow (track, (int) s.tracks.size()) && s.tracks[(size_t) track].takesAudioClips())
        clearRange (s, track, position, position + length);

    const auto id = addClip (s, track, source, audio, position);
    auto* c = find (s, id);

    for (auto o : offsets)
        c->takes.push_back ({ source, audio, o - offsets.front() });

    c->activeTake = (int) offsets.size() - 1;
    c->offset = offsets.back();
    c->length = torq::jlimit ((torq::int64) 0, audio->getNumFrames() - c->offset, length);
    return id;
}

void followGroup (SessionState& s, const SessionTrack& before)
{
    const auto* changed = s.findTrack (before.id);

    if (changed == nullptr || changed->group == 0)
        return;

    const auto delta = changed->gainDb - before.gainDb;
    const auto mute = changed->mute, solo = changed->solo;
    const auto group = changed->group;
    const auto muteChanged = mute != before.mute, soloChanged = solo != before.solo;

    for (auto& t : s.tracks)
    {
        if (t.id == before.id || t.group != group)
            continue;

        if (! torq::exactlyEqual (delta, 0.0f) && t.volumeEnvelope.isEmpty())
            t.gainDb = torq::jlimit (-60.0f, 12.0f, t.gainDb + delta);

        if (muteChanged)
            t.mute = mute;

        if (soloChanged)
            t.solo = solo;
    }
}

bool setTrackMute (SessionState& s, torq::uint32 trackId, bool mute)
{
    SessionTrack* target = nullptr;
    for (auto& t : s.tracks)
        if (t.id == trackId)
        {
            target = &t;
            break;
        }

    if (target == nullptr)
        return false;

    std::vector<std::pair<bool, bool>> before;
    before.reserve (s.tracks.size());
    for (const auto& t : s.tracks)
        before.emplace_back (t.mute, t.solo);

    const auto group = target->group;

    if (mute)
    {
        // Legacy sessions may have had folder/VCA solo set without child solo flags. Materialize
        // sibling solos first so muting one member inside a soloed folder keeps siblings playing.
        for (size_t ci = 0; ci < s.tracks.size(); ++ci)
        {
            const auto& c = s.tracks[ci];
            if (! before[ci].second || (! c.isFolder && ! c.isVca))
                continue;

            bool anyChildSoloed = false;
            for (size_t mi = 0; mi < s.tracks.size(); ++mi)
                if ((c.isFolder && s.tracks[mi].folderId == c.id) || (c.isVca && s.tracks[mi].vcaId == c.id))
                    if (before[mi].second)
                        anyChildSoloed = true;

            if (! anyChildSoloed)
                for (auto& m : s.tracks)
                    if (((c.isFolder && m.folderId == c.id) || (c.isVca && m.vcaId == c.id)) && ! m.isMaster)
                        m.solo = true;
        }

        auto muteOne = [&] (SessionTrack& t)
        {
            t.mute = true;
            t.solo = false;

            if (t.isFolder)
                for (auto& m : s.tracks)
                    if (m.folderId == t.id)
                        m.solo = false;

            if (t.isVca)
                for (auto& m : s.tracks)
                    if (m.vcaId == t.id)
                        m.solo = false;
        };

        muteOne (*target);

        if (group != 0)
            for (auto& t : s.tracks)
                if (t.group == group && t.id != trackId)
                    muteOne (t);

        // If any member of a soloed folder/VCA was muted (and thus unsoloed), clear the container's
        // full-solo flag so the muted track never inherits solo.
        for (auto& c : s.tracks)
        {
            if (! c.solo)
                continue;

            if (c.isFolder)
            {
                for (const auto& m : s.tracks)
                    if (m.folderId == c.id && ! m.isMaster && ! m.solo)
                    {
                        c.solo = false;
                        break;
                    }
            }
            else if (c.isVca)
            {
                for (const auto& m : s.tracks)
                    if (m.vcaId == c.id && ! m.isMaster && ! m.solo)
                    {
                        c.solo = false;
                        break;
                    }
            }
        }
    }
    else
    {
        target->mute = false;

        if (group != 0)
            for (auto& t : s.tracks)
                if (t.group == group && t.id != trackId)
                    t.mute = false;
    }

    for (size_t i = 0; i < s.tracks.size(); ++i)
        if (s.tracks[i].mute != before[i].first || s.tracks[i].solo != before[i].second)
            return true;

    return false;
}

bool setTrackSolo (SessionState& s, torq::uint32 trackId, bool solo, bool exclusive)
{
    SessionTrack* target = nullptr;
    for (auto& t : s.tracks)
        if (t.id == trackId)
        {
            target = &t;
            break;
        }

    if (target == nullptr || target->isMaster)
        return false;

    std::vector<std::pair<bool, bool>> before;
    before.reserve (s.tracks.size());
    for (const auto& t : s.tracks)
        before.emplace_back (t.mute, t.solo);

    auto clearParentMute = [&] (const SessionTrack& t)
    {
        if (t.folderId != 0)
            for (auto& f : s.tracks)
                if (f.id == t.folderId && f.isFolder)
                    f.mute = false;

        if (t.vcaId != 0)
            for (auto& v : s.tracks)
                if (v.id == t.vcaId && v.isVca)
                    v.mute = false;
    };

    auto applyToContainer = [&] (torq::uint32 containerId, bool isFolder, bool isVca, bool value)
    {
        if (isFolder)
            for (auto& m : s.tracks)
                if (m.folderId == containerId && ! m.isMaster)
                {
                    m.solo = value;
                    if (value)
                        m.mute = false;
                }

        if (isVca)
            for (auto& m : s.tracks)
                if (m.vcaId == containerId && ! m.isMaster)
                {
                    m.solo = value;
                    if (value)
                        m.mute = false;
                }
    };

    const auto group = target->group;
    const auto isFolder = target->isFolder;
    const auto isVca = target->isVca;

    if (solo)
    {
        if (exclusive)
            for (auto& t : s.tracks)
                t.solo = false;

        target->solo = true;
        target->mute = false;
        clearParentMute (*target);
        applyToContainer (trackId, isFolder, isVca, true);

        if (group != 0)
            for (auto& t : s.tracks)
                if (t.group == group && ! t.isMaster)
                {
                    t.solo = true;
                    t.mute = false;
                    clearParentMute (t);
                    applyToContainer (t.id, t.isFolder, t.isVca, true);
                }

        // If every member of a folder or VCA is now soloed, reflect full solo on the container too.
        for (auto& c : s.tracks)
        {
            if (c.isFolder)
            {
                bool hasMember = false, allSoloed = true;
                for (const auto& m : s.tracks)
                    if (m.folderId == c.id && ! m.isMaster)
                    {
                        hasMember = true;
                        if (! m.solo)
                            allSoloed = false;
                    }
                if (hasMember && allSoloed)
                {
                    c.solo = true;
                    c.mute = false;
                }
            }
            else if (c.isVca)
            {
                bool hasMember = false, allSoloed = true;
                for (const auto& m : s.tracks)
                    if (m.vcaId == c.id && ! m.isMaster)
                    {
                        hasMember = true;
                        if (! m.solo)
                            allSoloed = false;
                    }
                if (hasMember && allSoloed)
                {
                    c.solo = true;
                    c.mute = false;
                }
            }
        }
    }
    else
    {
        // Legacy sessions may have had folder/VCA solo set without child solo flags. Materialize
        // sibling solos first so explicitly unsoloing one member keeps its siblings playing.
        for (size_t ci = 0; ci < s.tracks.size(); ++ci)
        {
            const auto& c = s.tracks[ci];
            if (! before[ci].second || (! c.isFolder && ! c.isVca))
                continue;

            bool anyChildSoloed = false;
            for (size_t mi = 0; mi < s.tracks.size(); ++mi)
                if ((c.isFolder && s.tracks[mi].folderId == c.id) || (c.isVca && s.tracks[mi].vcaId == c.id))
                    if (before[mi].second)
                        anyChildSoloed = true;

            if (! anyChildSoloed)
                applyToContainer (c.id, c.isFolder, c.isVca, true);
        }

        target->solo = false;
        applyToContainer (trackId, isFolder, isVca, false);

        if (group != 0)
            for (auto& t : s.tracks)
                if (t.group == group && ! t.isMaster)
                {
                    t.solo = false;
                    applyToContainer (t.id, t.isFolder, t.isVca, false);
                }

        // Clear a folder/VCA's full-solo flag whenever any of its members is unsoloed, so that
        // explicitly unsoloing a child immediately silences it instead of inheriting container solo.
        for (auto& c : s.tracks)
        {
            if (! c.solo)
                continue;

            if (c.isFolder)
            {
                for (const auto& m : s.tracks)
                    if (m.folderId == c.id && ! m.isMaster && ! m.solo)
                    {
                        c.solo = false;
                        break;
                    }
            }
            else if (c.isVca)
            {
                for (const auto& m : s.tracks)
                    if (m.vcaId == c.id && ! m.isMaster && ! m.solo)
                    {
                        c.solo = false;
                        break;
                    }
            }
        }
    }

    for (size_t i = 0; i < s.tracks.size(); ++i)
        if (s.tracks[i].mute != before[i].first || s.tracks[i].solo != before[i].second)
            return true;

    return false;
}

bool moveTrack (SessionState& s, int from, int to)
{
    const auto count = (int) s.tracks.size();

    if (! torq::isPositiveAndBelow (from, count) || ! torq::isPositiveAndBelow (to, count) || from == to
        || s.tracks[(size_t) from].isMaster)
        return false;

    const auto first = s.tracks.begin();

    if (from < to)
        std::rotate (first + from, first + from + 1, first + to + 1);
    else
        std::rotate (first + to, first + from, first + from + 1);

    return true;
}

int closeGaps (SessionState& s, int track)
{
    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()) || s.tracks[(size_t) track].isFrozen())
        return 0;

    auto& clips = s.tracks[(size_t) track].clips;
    std::vector<size_t> order (clips.size());
    std::iota (order.begin(), order.end(), (size_t) 0);
    std::stable_sort (order.begin(), order.end(), [&clips] (auto a, auto b) { return clips[a].position < clips[b].position; });

    // A clip that overlapped the ones before it moves with them, by the same amount, keeping the
    // overlap; one after a gap starts where they now end.
    auto moved = 0;
    torq::int64 shift = 0;
    std::optional<torq::int64> oldEnd, newEnd;

    for (auto i : order)
    {
        auto& c = clips[i];
        const auto from = c.position;

        if (c.locked)
            shift = 0;
        else if (oldEnd.has_value() && from < *oldEnd)
            c.position = torq::jmax ((torq::int64) 0, from + shift);
        else if (newEnd.has_value() && from > *newEnd)
            c.position = *newEnd;

        if (! c.locked && ! (oldEnd.has_value() && from < *oldEnd))
            shift = c.position - from;

        moved += c.position != from ? 1 : 0;
        oldEnd = torq::jmax (oldEnd.value_or (0), from + c.length);
        newEnd = torq::jmax (newEnd.value_or (0), c.getEnd());
    }

    return moved;
}

int quantizeClips (SessionState& s, const std::vector<torq::uint32>& clipIds, const std::function<torq::int64 (torq::int64)>& nearestLine)
{
    auto moved = 0;

    for (auto id : clipIds)
    {
        const auto where = s.findClip (id);

        if (! where.has_value())
            continue;

        const auto from = s.tracks[(size_t) where->first].clips[(size_t) where->second].position;
        const auto to = torq::jmax ((torq::int64) 0, nearestLine (from));

        if (to != from && moveClip (s, id, where->first, to))
            ++moved;
    }

    return moved;
}

int quantizeNoteClips (SessionState& s, const std::vector<torq::uint32>& clipIds, const std::function<torq::int64 (torq::int64)>& nearestLine)
{
    auto moved = 0;

    for (auto id : clipIds)
    {
        const auto where = s.findNoteClip (id);

        if (! where.has_value())
            continue;

        const auto from = s.tracks[(size_t) where->first].noteClips[(size_t) where->second].position;
        const auto to = torq::jmax ((torq::int64) 0, nearestLine (from));

        if (to != from && moveNoteClip (s, id, where->first, to))
            ++moved;
    }

    return moved;
}

bool clearTime (SessionState& s, torq::int64 start, torq::int64 end)
{
    auto changed = false;

    for (int t = 0; t < (int) s.tracks.size(); ++t)
    {
        changed = clearRange (s, t, start, end) || changed;
        changed = clearNoteRange (s, t, start, end) || changed;
    }

    return changed;
}

namespace
{
    /** The envelope with [start, end) taken out: the line up to start and the line from end on
        are kept as they were, end now falling at start. */
    Envelope withoutTime (const Envelope& e, torq::int64 start, torq::int64 end)
    {
        if (e.points.empty() || e.points.back().frame < start)
            return e;

        Envelope out;

        for (auto& p : e.points)
            if (p.frame < start)
                out.points.push_back (p);

        if (! out.points.empty() && out.points.back().frame < start - 1)
            out.points.push_back ({ start - 1, e.valueAt (start - 1) });

        out.points.push_back ({ start, e.valueAt (end) });

        for (auto& p : e.points)
            if (p.frame > end)
                out.points.push_back ({ p.frame - (end - start), p.value });

        return out;
    }

    /** The envelope with `length` frames put in at `at`, holding its value there across them. */
    Envelope withTime (const Envelope& e, torq::int64 at, torq::int64 length)
    {
        if (e.points.empty() || e.points.back().frame < at)
            return e;

        Envelope out;
        const auto value = e.valueAt (at);
        const auto pointAt = std::any_of (e.points.begin(), e.points.end(), [at] (auto& p) { return p.frame == at; });

        for (auto& p : e.points)
            if (p.frame < at)
                out.points.push_back (p);

        if (! out.points.empty())
        {
            out.points.push_back ({ at, value });

            if (! pointAt)
                out.points.push_back ({ at + length, value });
        }

        for (auto& p : e.points)
            if (p.frame >= at)
                out.points.push_back ({ p.frame + length, p.value });

        return out;
    }

    /** Applies an envelope change to every envelope on every track; true when one changed. */
    bool changeEnvelopes (SessionState& s, const std::function<Envelope (const Envelope&)>& change)
    {
        auto changed = false;

        const auto update = [&] (Envelope& e)
        {
            auto next = change (e);
            changed = changed || next != e;
            e = std::move (next);
        };

        for (auto& track : s.tracks)
        {
            update (track.volumeEnvelope);
            update (track.panEnvelope);

            for (auto& e : track.surroundEnvelopes)
                update (e);

            for (auto& effect : track.effectEnvelopes)
                update (effect.envelope);
        }

        return changed;
    }

    /** Applies a marker change; true when the markers changed. */
    bool changeMarkers (SessionState& s, Markers next)
    {
        const auto changed = next != s.markers;
        s.markers = std::move (next);
        return changed;
    }

    /** The sections once [start, end) is replaced by `length` frames: those after it move, those
        across it are cut or stretched, those inside a removed span go. */
    bool changeSections (SessionState& s, torq::int64 start, torq::int64 end, torq::int64 length)
    {
        const auto removed = end - start;
        auto changed = false;
        std::vector<ArrangerSection> kept;

        for (auto sec : s.sections)
        {
            const auto a = sec.start < start ? sec.start : sec.start < end ? start : sec.start - removed + length;
            const auto b = sec.getEnd() <= start ? sec.getEnd() : sec.getEnd() <= end ? start : sec.getEnd() - removed + length;
            changed = changed || a != sec.start || b != sec.getEnd();

            if (b > a)
            {
                sec.start = a;
                sec.length = b - a;
                kept.push_back (std::move (sec));
            }
            else
            {
                // Its time is gone, so it leaves the arrangement chain too.
                s.arrangement.erase (std::remove (s.arrangement.begin(), s.arrangement.end(), sec.id), s.arrangement.end());
                s.playArrangement = s.playArrangement && ! s.arrangement.empty();
            }
        }

        s.sections = std::move (kept);
        return changed;
    }

    /** The bar starting at frame, if one does. */
    std::optional<torq::int64> barStarting (const SessionState& s, torq::int64 frame)
    {
        const auto map = s.tempoMap();
        const auto bar = map.barAt (frame);
        return map.barFrame (bar) == frame ? std::optional<torq::int64> (bar) : std::nullopt;
    }

    /** The tempo and time signature a bar plays at, as a change at that bar. */
    Metronome::TempoChange tempoInEffect (const SessionState& s, torq::int64 bar)
    {
        Metronome::TempoChange now { bar, s.tempo, s.beatsPerBar };

        for (auto& c : s.tempoChanges)
            if (c.bar <= bar)
                now = { bar, c.tempo, c.beatsPerBar };

        return now;
    }

    /** The tempo changes sorted, one a bar (the last given for it), one at bar 0 or before made
        the session's own, and none that changes nothing. */
    void tidyTempo (SessionState& s)
    {
        auto& changes = s.tempoChanges;
        std::stable_sort (changes.begin(), changes.end(), [] (auto& a, auto& b) { return a.bar < b.bar; });
        std::vector<Metronome::TempoChange> tidy;

        for (auto& c : changes)
        {
            if (c.bar <= 0)
            {
                s.tempo = c.tempo;
                s.beatsPerBar = c.beatsPerBar;
                continue;
            }

            if (! tidy.empty() && tidy.back().bar == c.bar)
                tidy.back() = c;
            else
                tidy.push_back (c);
        }

        changes.clear();
        auto tempo = s.tempo;
        auto beats = s.beatsPerBar;

        for (auto& c : tidy)
        {
            if (torq::exactlyEqual (c.tempo, tempo) && c.beatsPerBar == beats)
                continue;

            changes.push_back (c);
            tempo = c.tempo;
            beats = c.beatsPerBar;
        }
    }

    /** Time put in at a bar's start, whole bars at the tempo there: the tempo changes from that
        bar on move later by as many bars, the new bars playing at that tempo. */
    bool tempoAfterInsert (SessionState& s, torq::int64 at, torq::int64 length)
    {
        const auto bar = barStarting (s, at);

        if (! bar.has_value())
            return false;

        const auto now = tempoInEffect (s, *bar);
        const auto barLength = (double) now.beatsPerBar * 60.0 / now.tempo * s.sampleRate;
        const auto bars = (torq::int64) std::llround ((double) length / barLength);

        if (bars < 1 || std::abs ((double) bars * barLength - (double) length) > (double) (bars * now.beatsPerBar))
            return false;

        const auto before = s.tempoChanges;

        for (auto& c : s.tempoChanges)
            if (c.bar >= *bar)
                c.bar += bars;

        s.tempoChanges.push_back (now);
        tidyTempo (s);
        return s.tempoChanges != before;
    }

    /** Time from a bar's start to a later bar's start taken out: the changes in it go, those
        after it move back by as many bars, and the bar at its start plays as the one at its end did. */
    bool tempoAfterDelete (SessionState& s, torq::int64 start, torq::int64 end)
    {
        const auto first = barStarting (s, start), last = barStarting (s, end);

        if (! first.has_value() || ! last.has_value() || *last <= *first)
            return false;

        const auto after = tempoInEffect (s, *last);
        const auto before = s.tempoChanges;
        const auto tempo = s.tempo;
        const auto beats = s.beatsPerBar;
        std::vector<Metronome::TempoChange> kept;

        for (auto c : s.tempoChanges)
        {
            if (c.bar >= *first && c.bar < *last)
                continue;

            if (c.bar >= *last)
                c.bar -= *last - *first;

            kept.push_back (c);
        }

        s.tempoChanges = std::move (kept);
        s.tempoChanges.push_back ({ *first, after.tempo, after.beatsPerBar });

        // Kept in order, so a change moved onto that bar (from the deleted span's end) wins.
        std::stable_sort (s.tempoChanges.begin(), s.tempoChanges.end(), [] (auto& a, auto& b) { return a.bar < b.bar; });
        tidyTempo (s);
        return s.tempoChanges != before || ! torq::exactlyEqual (s.tempo, tempo) || s.beatsPerBar != beats;
    }
}

bool deleteTime (SessionState& s, torq::int64 start, torq::int64 end)
{
    if (start < 0 || end <= start)
        return false;

    auto changed = clearTime (s, start, end);

    for (auto& track : s.tracks)
        for (auto& c : track.clips)
            if (! c.locked && ! track.isFrozen() && c.position >= end)
            {
                c.position -= end - start;
                changed = true;
            }

    // Note clips: cleared by clearTime; the ones after the time move back.
    for (auto& track : s.tracks)
        for (auto& c : track.noteClips)
            if (! track.isFrozen() && c.position >= end)
            {
                c.position -= end - start;
                changed = true;
            }

    changed = changeEnvelopes (s, [=] (const Envelope& e) { return withoutTime (e, start, end); }) || changed;
    changed = changeSections (s, start, end, 0) || changed;
    changed = tempoAfterDelete (s, start, end) || changed;
    return changeMarkers (s, MarkerEdits::afterReplace (s.markers, start, end, 0)) || changed;
}

namespace
{
    /** The spans merged, less every part a clip or note clip on one of the tracks plays over. */
    std::vector<torq::Range<torq::int64>> emptyParts (std::vector<torq::Range<torq::int64>> spans, const SessionState& s, const std::vector<int>& tracks)
    {
        std::sort (spans.begin(), spans.end(), [] (auto a, auto b) { return a.getStart() < b.getStart(); });
        std::vector<torq::Range<torq::int64>> merged;

        for (auto r : spans)
        {
            if (r.isEmpty())
                continue;

            if (! merged.empty() && r.getStart() <= merged.back().getEnd())
                merged.back() = merged.back().getUnionWith (r);
            else
                merged.push_back (r);
        }

        const auto subtract = [&merged] (torq::Range<torq::int64> taken)
        {
            std::vector<torq::Range<torq::int64>> out;

            for (auto r : merged)
            {
                if (! r.intersects (taken))
                {
                    out.push_back (r);
                    continue;
                }

                if (r.getStart() < taken.getStart())
                    out.push_back ({ r.getStart(), taken.getStart() });

                if (taken.getEnd() < r.getEnd())
                    out.push_back ({ taken.getEnd(), r.getEnd() });
            }

            merged = std::move (out);
        };

        for (const auto t : tracks)
        {
            for (const auto& c : s.tracks[(size_t) t].clips)
                subtract ({ c.position, c.getEnd() });

            for (const auto& c : s.tracks[(size_t) t].noteClips)
                subtract ({ c.position, c.getEnd() });
        }

        return merged;
    }
}

bool rippleRemoved (SessionState& s, const std::vector<RemovedSpan>& removed, Ripple mode)
{
    if (mode == Ripple::off || removed.empty())
        return false;

    auto changed = false;

    if (mode == Ripple::allTracks)
    {
        std::vector<torq::Range<torq::int64>> spans;
        std::vector<int> every;

        for (const auto& r : removed)
            spans.push_back ({ r.start, r.end });

        for (int t = 0; t < (int) s.tracks.size(); ++t)
            every.push_back (t);

        // Latest first, so each gap's times are still where they were.
        auto gaps = emptyParts (std::move (spans), s, every);

        for (auto g = gaps.rbegin(); g != gaps.rend(); ++g)
            changed = deleteTime (s, g->getStart(), g->getEnd()) || changed;

        return changed;
    }

    std::map<int, std::vector<torq::Range<torq::int64>>> byTrack;

    for (const auto& r : removed)
        if (r.track >= 0 && r.track < (int) s.tracks.size())
            byTrack[r.track].push_back ({ r.start, r.end });

    for (auto& [t, spans] : byTrack)
    {
        auto& track = s.tracks[(size_t) t];

        if (track.isFrozen())
            continue;

        auto gaps = emptyParts (std::move (spans), s, { t });

        for (auto g = gaps.rbegin(); g != gaps.rend(); ++g)
        {
            const auto start = g->getStart(), end = g->getEnd();

            for (auto& c : track.clips)
                if (! c.locked && c.position >= end)
                {
                    c.position -= end - start;
                    changed = true;
                }

            for (auto& c : track.noteClips)
                if (c.position >= end)
                {
                    c.position -= end - start;
                    changed = true;
                }

            const auto close = [&] (Envelope& e)
            {
                auto next = withoutTime (e, start, end);
                changed = changed || next != e;
                e = std::move (next);
            };

            close (track.volumeEnvelope);
            close (track.panEnvelope);

            for (auto& e : track.surroundEnvelopes)
                close (e);

            for (auto& effect : track.effectEnvelopes)
                close (effect.envelope);
        }
    }

    return changed;
}

namespace
{
    bool restack (SessionState& s, const std::vector<torq::uint32>& ids, bool toFront)
    {
        const std::set<torq::uint32> wanted (ids.begin(), ids.end());
        auto changed = false;

        for (auto& track : s.tracks)
        {
            std::vector<torq::uint32> before;

            for (const auto& c : track.clips)
                before.push_back (c.id);

            std::stable_partition (track.clips.begin(), track.clips.end(), [&wanted, toFront] (const SessionClip& c)
            {
                return (wanted.count (c.id) > 0) != toFront;   // to the front: the others first
            });

            for (size_t i = 0; i < before.size(); ++i)
                changed = changed || before[i] != track.clips[i].id;
        }

        return changed;
    }
}

bool bringClipsToFront (SessionState& s, const std::vector<torq::uint32>& ids)   { return restack (s, ids, true); }
bool sendClipsToBack (SessionState& s, const std::vector<torq::uint32>& ids)     { return restack (s, ids, false); }

namespace
{
    bool insertTimeKeepingTempo (SessionState& s, torq::int64 at, torq::int64 length);
}

bool insertTime (SessionState& s, torq::int64 at, torq::int64 length)
{
    if (at < 0 || length <= 0)
        return false;

    // The tempo first: whether the time is whole bars depends on the tempo at `at` as it was.
    const auto tempo = tempoAfterInsert (s, at, length);
    return insertTimeKeepingTempo (s, at, length) || tempo;
}

namespace
{
bool insertTimeKeepingTempo (SessionState& s, torq::int64 at, torq::int64 length)
{
    if (at < 0 || length <= 0)
        return false;

    auto changed = false;
    std::vector<torq::uint32> across;

    for (auto& track : s.tracks)
        for (auto& c : track.clips)
            if (! c.locked && ! track.isFrozen() && c.position < at && at < c.getEnd())
                across.push_back (c.id);

    for (auto id : across)
        changed = splitClip (s, id, at) || changed;

    for (auto& track : s.tracks)
        for (auto& c : track.clips)
            if (! c.locked && ! track.isFrozen() && c.position >= at)
            {
                c.position += length;
                changed = true;
            }

    // Note clips across `at` are split there; from `at` on they move later.
    std::vector<torq::uint32> notesAcross;

    for (auto& track : s.tracks)
        for (auto& c : track.noteClips)
            if (! track.isFrozen() && c.position < at && at < c.getEnd())
                notesAcross.push_back (c.id);

    for (auto id : notesAcross)
        changed = splitNoteClip (s, id, at) || changed;

    for (auto& track : s.tracks)
        for (auto& c : track.noteClips)
            if (! track.isFrozen() && c.position >= at)
            {
                c.position += length;
                changed = true;
            }

    changed = changeEnvelopes (s, [=] (const Envelope& e) { return withTime (e, at, length); }) || changed;
    changed = changeSections (s, at, at, length) || changed;
    return changeMarkers (s, MarkerEdits::afterReplace (s.markers, at, at, length)) || changed;
}
}

namespace
{
    /** `before` (an envelope as it was, or with no points, the constant `setting`) with `length`
        frames put in at `at` holding `line` (from lineAcross). The line before `at` and after
        the new time keep their shape. */
    Envelope withLine (const Envelope& before, const Envelope& line, torq::int64 at, torq::int64 length, float setting)
    {
        const auto base = before.isEmpty() ? Envelope { { { 0, setting } } } : before;
        Envelope out;

        for (auto& p : base.points)
            if (p.frame < at)
                out.points.push_back (p);

        if (at > 0 && (out.points.empty() || out.points.back().frame < at - 1))
            out.points.push_back ({ at - 1, base.valueAt (at - 1) });

        for (auto& p : line.points)
            out.points.push_back ({ p.frame + at, p.value });

        out.points.push_back ({ at + length, base.valueAt (at) });

        for (auto& p : base.points)
            if (p.frame > at)
                out.points.push_back ({ p.frame + length, p.value });

        return out;
    }
}

SessionTime copyTime (const SessionState& s, torq::int64 start, torq::int64 end)
{
    SessionTime t;

    if (start < 0 || end <= start)
        return t;

    t.length = end - start;
    t.sampleRate = s.sampleRate;
    t.markers = MarkerEdits::afterCrop (s.markers, start, end);

    for (auto sec : s.sections)
    {
        const auto from = torq::jmax (sec.start, start), to = torq::jmin (sec.getEnd(), end);

        if (from < to)
        {
            sec.start = from - start;
            sec.length = to - from;
            t.sections.push_back (std::move (sec));
        }
    }

    // Whole bars: their tempo and time signature.
    const auto first = barStarting (s, start), last = barStarting (s, end);

    if (first.has_value() && last.has_value() && *last > *first)
    {
        t.bars = *last - *first;
        t.tempo.push_back (tempoInEffect (s, *first));
        t.tempo.back().bar = 0;

        for (auto c : s.tempoChanges)
            if (c.bar > *first && c.bar < *last)
                t.tempo.push_back ({ c.bar - *first, c.tempo, c.beatsPerBar });
    }

    for (auto& track : s.tracks)
    {
        auto& copy = t.tracks.emplace_back();

        for (auto& c : track.clips)
        {
            if (c.getEnd() <= start || c.position >= end)
                continue;

            auto cut = c;
            const auto from = torq::jmax (c.position, start), to = torq::jmin (c.getEnd(), end);
            cut.offset += from - c.position;
            cut.position = from - start;
            cut.length = to - from;
            cut.fadeIn = from > c.position ? 0 : cut.fadeIn;
            cut.fadeOut = to < c.getEnd() ? 0 : cut.fadeOut;
            cut.locked = false;
            limitFades (cut);
            copy.clips.push_back (std::move (cut));
        }

        for (auto& c : track.noteClips)
        {
            if (c.getEnd() <= start || c.position >= end)
                continue;

            auto cut = c;
            const auto from = torq::jmax (c.position, start), to = torq::jmin (c.getEnd(), end);
            cut.offset += from - c.position;
            cut.position = from - start;
            cut.length = to - from;
            copy.noteClips.push_back (std::move (cut));
        }

        copy.volume = lineAcross (track.volumeEnvelope, start, end);
        copy.pan = lineAcross (track.panEnvelope, start, end);

        for (size_t e = 0; e < copy.surround.size(); ++e)
            copy.surround[e] = lineAcross (track.surroundEnvelopes[e], start, end);

        for (auto& e : track.effectEnvelopes)
            copy.effects.push_back ({ e.slotId, e.parameterId, lineAcross (e.envelope, start, end) });
    }

    return t;
}

bool pasteTime (SessionState& s, const SessionTime& t, torq::int64 at)
{
    if (t.length <= 0 || at < 0 || ! torq::exactlyEqual (t.sampleRate, s.sampleRate))
        return false;

    const auto before = s.tracks;
    const auto bar = barStarting (s, at);
    const auto withTempo = t.bars > 0 && ! t.tempo.empty() && bar.has_value();
    const auto after = withTempo ? tempoInEffect (s, *bar) : Metronome::TempoChange();

    if (withTempo)
        insertTimeKeepingTempo (s, at, t.length);
    else
        insertTime (s, at, t.length);

    // The copy's bars bring their tempo; after them the session plays on as it did at `at`.
    if (withTempo)
    {
        for (auto& c : s.tempoChanges)
            if (c.bar >= *bar)
                c.bar += t.bars;

        for (auto& c : t.tempo)
            s.tempoChanges.push_back ({ *bar + c.bar, c.tempo, c.beatsPerBar });

        s.tempoChanges.push_back ({ *bar + t.bars, after.tempo, after.beatsPerBar });
        tidyTempo (s);
    }

    // The copy's sections, cutting any section the new time went into.
    if (! t.sections.empty())
    {
        std::vector<ArrangerSection> sections;

        for (auto& sec : s.sections)
        {
            if (sec.start < at && sec.getEnd() > at + t.length)
            {
                auto later = sec;
                later.id = s.nextId++;
                later.start = at + t.length;
                later.length = sec.getEnd() - later.start;
                sections.push_back ({ sec.id, sec.name, sec.start, at - sec.start, sec.colour });
                sections.push_back (later);
            }
            else
            {
                sections.push_back (sec);
            }
        }

        for (auto sec : t.sections)
        {
            sec.id = s.nextId++;
            sec.start += at;
            sections.push_back (sec);
        }

        std::stable_sort (sections.begin(), sections.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        s.sections = std::move (sections);
    }

    for (size_t i = 0; i < torq::jmin (s.tracks.size(), t.tracks.size()); ++i)
    {
        auto& track = s.tracks[i];
        const auto& copied = t.tracks[i];

        for (auto c : ! track.takesAudioClips() ? std::vector<SessionClip>() : copied.clips)
        {
            c.id = s.nextId++;
            c.groupId = 0;
            c.position += at;
            track.clips.push_back (std::move (c));
        }

        for (auto c : copied.noteClips)
        {
            if (! (c.isPattern() ? track.takesPatternClips() : track.takesNoteClips()))
                continue;

            c.id = s.nextId++;
            c.position += at;
            track.noteClips.push_back (std::move (c));
        }

        if (! copied.volume.isEmpty())
            track.volumeEnvelope = withLine (before[i].volumeEnvelope, copied.volume, at, t.length, before[i].gainDb);

        if (! copied.pan.isEmpty())
            track.panEnvelope = withLine (before[i].panEnvelope, copied.pan, at, t.length, before[i].pan);

        for (size_t e = 0; e < copied.surround.size(); ++e)
            if (! copied.surround[e].isEmpty())
                track.surroundEnvelopes[e] = withLine (before[i].surroundEnvelopes[e], copied.surround[e], at, t.length,
                                                       before[i].valueAt (surroundParameters[e], 0));

        for (size_t e = 0; e < track.effectEnvelopes.size(); ++e)
        {
            auto& effect = track.effectEnvelopes[e];
            const auto line = std::find_if (copied.effects.begin(), copied.effects.end(), [&effect] (auto& c)
                                            { return c.slotId == effect.slotId && c.parameterId == effect.parameterId; });

            if (line != copied.effects.end())
                effect.envelope = withLine (before[i].effectEnvelopes[e].envelope, line->envelope, at, t.length, 0.0f);
        }
    }

    for (auto m : t.markers)
    {
        m.start += at;
        s.markers.push_back (std::move (m));
    }

    MarkerEdits::sort (s.markers);
    return true;
}

namespace
{
    ArrangerSection* findSection (SessionState& s, torq::uint32 id)
    {
        const auto found = std::find_if (s.sections.begin(), s.sections.end(), [id] (auto& sec) { return sec.id == id; });
        return found != s.sections.end() ? &*found : nullptr;
    }

    bool overlapsOther (const SessionState& s, torq::uint32 id, torq::int64 start, torq::int64 end)
    {
        return std::any_of (s.sections.begin(), s.sections.end(), [=] (auto& sec) { return sec.id != id && sec.start < end && start < sec.getEnd(); });
    }

    void sortSections (SessionState& s)
    {
        std::stable_sort (s.sections.begin(), s.sections.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    }
}

torq::uint32 addSection (SessionState& s, torq::int64 start, torq::int64 end, const torq::String& name)
{
    if (start < 0 || end <= start || overlapsOther (s, 0, start, end))
        return 0;

    ArrangerSection sec;
    sec.id = s.nextId++;
    sec.name = name.trim().isNotEmpty() ? name.trim() : "Section " + torq::String ((int) s.sections.size() + 1);
    sec.start = start;
    sec.length = end - start;
    s.sections.push_back (sec);
    sortSections (s);
    return sec.id;
}

bool renameSection (SessionState& s, torq::uint32 id, const torq::String& name)
{
    auto* sec = findSection (s, id);

    if (sec == nullptr || name.trim().isEmpty() || sec->name == name.trim())
        return false;

    sec->name = name.trim();
    return true;
}

bool setSectionColour (SessionState& s, torq::uint32 id, int colour)
{
    auto* sec = findSection (s, id);
    colour = torq::isPositiveAndBelow (colour, (int) TrackColours::palette.size()) ? colour : -1;

    if (sec == nullptr || sec->colour == colour)
        return false;

    sec->colour = colour;
    return true;
}

bool resizeSection (SessionState& s, torq::uint32 id, torq::int64 start, torq::int64 end)
{
    auto* sec = findSection (s, id);

    if (sec == nullptr || start < 0 || end <= start || overlapsOther (s, id, start, end) || (sec->start == start && sec->getEnd() == end))
        return false;

    sec->start = start;
    sec->length = end - start;
    sortSections (s);
    return true;
}

bool removeSection (SessionState& s, torq::uint32 id)
{
    if (findSection (s, id) == nullptr)
        return false;

    s.sections.erase (std::remove_if (s.sections.begin(), s.sections.end(), [id] (auto& sec) { return sec.id == id; }), s.sections.end());
    s.arrangement.erase (std::remove (s.arrangement.begin(), s.arrangement.end(), id), s.arrangement.end());
    return true;
}

bool moveSection (SessionState& s, torq::uint32 id, torq::int64 to, bool copy)
{
    const auto* found = findSection (s, id);

    if (found == nullptr || to < 0 || (to > found->start && to < found->getEnd()) || (! copy && (to == found->start || to == found->getEnd())))
        return false;

    const auto sec = *found;
    auto time = copyTime (s, sec.start, sec.getEnd());
    const auto chain = s.arrangement;
    const auto playing = s.playArrangement;

    if (! copy)
    {
        // Locked clips stay where they are, so they aren't carried.
        for (auto& track : time.tracks)
            track.clips.erase (std::remove_if (track.clips.begin(), track.clips.end(), [&s] (auto& c)
            {
                const auto where = s.findClip (c.id);
                return where.has_value() && s.tracks[(size_t) where->first].clips[(size_t) where->second].locked;
            }), track.clips.end());

        deleteTime (s, sec.start, sec.getEnd());

        if (to >= sec.getEnd())
            to -= sec.length;
    }

    const auto firstNew = s.nextId;

    if (! pasteTime (s, time, to))
        return false;

    if (copy)
        return true;

    // Moved clips keep their ids where they moved whole (the part of a clip across the
    // section's edge is a new clip): each pasted clip is found by its place.
    for (size_t i = 0; i < torq::jmin (s.tracks.size(), time.tracks.size()); ++i)
    {
        auto& track = s.tracks[i];

        for (auto& moved : time.tracks[i].clips)
            if (! s.findClip (moved.id).has_value())
                for (auto& c : track.clips)
                    if (c.id >= firstNew && c.position == moved.position + to && c.length == moved.length && c.offset == moved.offset)
                    {
                        c.id = moved.id;
                        break;
                    }

        for (auto& moved : time.tracks[i].noteClips)
            if (! s.findNoteClip (moved.id).has_value())
                for (auto& c : track.noteClips)
                    if (c.id >= firstNew && c.position == moved.position + to && c.length == moved.length)
                    {
                        c.id = moved.id;
                        break;
                    }
    }

    // A moved section keeps its id, so the chain (which deleting its time dropped it from) still names it.
    s.arrangement = chain;
    s.playArrangement = playing;

    if (! copy)
        for (auto& placed : s.sections)
            if (placed.start == to && placed.length == sec.length && placed.name == sec.name && placed.id > sec.id)
            {
                placed.id = sec.id;
                break;
            }

    return true;
}

bool deleteSection (SessionState& s, torq::uint32 id)
{
    const auto* sec = findSection (s, id);
    return sec != nullptr && deleteTime (s, sec->start, sec->getEnd());
}

torq::int64 insertBars (SessionState& s, torq::int64 at, int bars)
{
    if (at < 0 || bars < 1)
        return 0;

    const auto now = tempoInEffect (s, s.tempoMap().barAt (at));
    const auto length = (torq::int64) std::llround ((double) bars * (double) now.beatsPerBar * 60.0 / now.tempo * s.sampleRate);
    return insertTime (s, at, length) ? length : 0;
}

bool insertBarsBefore (SessionState& s, torq::uint32 id, int bars)
{
    const auto* sec = findSection (s, id);
    return sec != nullptr && insertBars (s, sec->start, bars) > 0;
}

bool setArrangement (SessionState& s, std::vector<torq::uint32> chain)
{
    chain.erase (std::remove_if (chain.begin(), chain.end(), [&s] (auto id) { return s.findSection (id) == nullptr; }), chain.end());

    if (chain == s.arrangement)
        return false;

    s.arrangement = std::move (chain);
    return true;
}

bool setPlayArrangement (SessionState& s, bool on)
{
    if (s.playArrangement == on)
        return false;

    s.playArrangement = on;
    return true;
}

bool flattenArrangement (SessionState& s)
{
    std::vector<SessionTime> parts;

    for (auto id : s.arrangement)
        if (const auto* sec = s.findSection (id))
            parts.push_back (copyTime (s, sec->start, sec->getEnd()));

    if (parts.empty() || s.sections.empty())
        return false;

    const auto from = s.sections.front().start, to = s.sections.back().getEnd();
    deleteTime (s, from, to);
    std::vector<torq::uint32> chain;
    auto at = from;

    for (auto& part : parts)
    {
        const auto before = s.nextId;
        pasteTime (s, part, at);

        for (auto& sec : s.sections)
            if (sec.id >= before && sec.start == at)
                chain.push_back (sec.id);

        at += part.length;
    }

    s.arrangement = std::move (chain);
    s.playArrangement = false;
    return true;
}

namespace
{
    /** Where a musical track's clip is in beats, to put it back there once the tempo has changed. */
    struct MusicalPlace
    {
        torq::uint32 id = 0;
        bool notes = false;
        double start = 0.0, end = 0.0;     // beats
        std::optional<TempoFollow::Span> span;   // an audio clip following the tempo: the part of its original it plays
    };

    std::vector<MusicalPlace> musicalPlaces (const SessionState& s)
    {
        std::vector<MusicalPlace> places;
        const auto map = s.tempoMap();

        for (auto& t : s.tracks)
        {
            // A clip following the tempo keeps its beats on any track.
            for (auto& c : t.clips)
                if (c.tempoFollow.follows())
                    places.push_back ({ c.id, false, map.beatPosition (c.position), 0.0, TempoFollow::spanOf (s, c) });

            if (! t.musical)
                continue;

            for (auto& c : t.clips)
                if (! c.tempoFollow.follows())
                    places.push_back ({ c.id, false, map.beatPosition (c.position), 0.0, std::nullopt });

            for (auto& c : t.noteClips)
                places.push_back ({ c.id, true, map.beatPosition (c.position), map.beatPosition (c.getEnd()), std::nullopt });
        }

        return places;
    }

    /** Each clip back on its beat under the tempo as it is now: an audio clip moved (a locked one
        left), a note clip scaled to its bars' new length and moved. */
    void keepMusicalPlaces (SessionState& s, const std::vector<MusicalPlace>& places)
    {
        const auto map = s.tempoMap();

        for (auto& p : places)
        {
            const auto start = map.frameAtBeatPosition (p.start);

            if (! p.notes)
            {
                if (const auto where = s.findClip (p.id))
                    if (moveClip (s, p.id, where->first, start) && p.span.has_value())
                        if (auto* c = findUnlocked (s, p.id))
                            TempoFollow::place (s, *c, *p.span, p.start);

                continue;
            }

            const auto where = s.findNoteClip (p.id);

            if (! where.has_value())
                continue;

            const auto length = torq::jmax ((torq::int64) 1, map.frameAtBeatPosition (p.end) - start);
            const auto was = s.tracks[(size_t) where->first].noteClips[(size_t) where->second].length;

            if (length != was)
                stretchNoteClip (s, p.id, (double) length / (double) was, false);

            moveNoteClip (s, p.id, where->first, start);
        }
    }
}

bool setKey (SessionState& s, const torq::String& key)
{
    torq::String name;

    if (key.trim().isNotEmpty())
    {
        const auto scale = NoteTools::parseKey (key);

        if (! scale.has_value())
            return false;

        name = scale->name();
    }

    if (name == s.musicalKey)
        return false;

    s.musicalKey = name;
    return true;
}

bool setTempo (SessionState& s, double tempo, int beatsPerBar)
{
    if (tempo < 20.0 || tempo > 400.0 || beatsPerBar < 1 || beatsPerBar > 16 || (torq::exactlyEqual (tempo, s.tempo) && beatsPerBar == s.beatsPerBar))
        return false;

    const auto places = musicalPlaces (s);
    s.tempo = tempo;
    s.beatsPerBar = beatsPerBar;
    keepMusicalPlaces (s, places);
    return true;
}

bool setTempoMap (SessionState& s, double tempo, int beatsPerBar, std::vector<Metronome::TempoChange> changes)
{
    const auto inRange = [] (double bpm, int beats) { return bpm >= 20.0 && bpm <= 400.0 && beats >= 1 && beats <= 16; };

    if (! inRange (tempo, beatsPerBar))
        return false;

    for (size_t i = 0; i < changes.size(); ++i)
        if (! inRange (changes[i].tempo, changes[i].beatsPerBar) || changes[i].bar < 1 || (i > 0 && changes[i].bar <= changes[i - 1].bar))
            return false;

    if (torq::exactlyEqual (tempo, s.tempo) && beatsPerBar == s.beatsPerBar && changes == s.tempoChanges)
        return false;

    const auto places = musicalPlaces (s);
    s.tempo = tempo;
    s.beatsPerBar = beatsPerBar;
    s.tempoChanges = std::move (changes);
    keepMusicalPlaces (s, places);
    return true;
}

bool setTempoChange (SessionState& s, Metronome::TempoChange change)
{
    if (change.bar < 1 || change.tempo < 20.0 || change.tempo > 400.0 || change.beatsPerBar < 1 || change.beatsPerBar > 16)
        return false;

    auto& changes = s.tempoChanges;
    const auto at = std::lower_bound (changes.begin(), changes.end(), change.bar, [] (auto& c, torq::int64 bar) { return c.bar < bar; });
    const auto replacing = at != changes.end() && at->bar == change.bar;

    if (replacing && *at == change)
        return false;

    const auto places = musicalPlaces (s);

    if (replacing)
        *at = change;
    else
        changes.insert (at, change);

    keepMusicalPlaces (s, places);
    return true;
}

bool removeTempoChange (SessionState& s, torq::int64 bar)
{
    auto& changes = s.tempoChanges;
    const auto before = changes.size();
    const auto places = musicalPlaces (s);
    changes.erase (std::remove_if (changes.begin(), changes.end(), [bar] (auto& c) { return c.bar == bar; }), changes.end());

    if (changes.size() == before)
        return false;

    keepMusicalPlaces (s, places);
    return true;
}

bool freezeTrack (SessionState& s, torq::uint32 trackId, const torq::File& file, AudioDocument::Snapshot audio)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isBus || track->isControl() || track->isPattern || audio == nullptr)
        return false;

    track->frozenAudio = std::move (audio);
    track->frozenFile = file;
    return true;
}

bool unfreezeTrack (SessionState& s, torq::uint32 trackId)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || ! track->isFrozen())
        return false;

    track->frozenAudio = nullptr;
    track->frozenFile = torq::File();
    return true;
}

void addKeys (const SessionState& from, SessionState& alone)
{
    for (size_t i = 0; i < alone.tracks.size(); ++i)   // grows as keys come in, whose keys come in too
    {
        std::vector<torq::uint32> keys;

        if (alone.tracks[i].ducking.isOn())
            keys.push_back (alone.tracks[i].ducking.keyTrackId);

        for (auto& chain : alone.tracks[i].sidechains)
            keys.push_back (chain.keyTrackId);

        for (const auto k : keys)
        {
            const auto* key = from.findTrack (k);

            if (key == nullptr || key->isBus || key->isControl() || key->isPattern || alone.findTrack (k) != nullptr)
                continue;

            auto copy = *key;
            copy.sends.clear();
            copy.outputBusId = 0;
            copy.deviceOutput = 0;
            copy.solo = false;

            if (const auto* folder = key->folderId != 0 ? from.findTrack (key->folderId) : nullptr)
            {
                copy.mute = copy.mute || folder->mute;
                copy.gainDb += folder->gainDb;
            }

            if (const auto* vca = from.vcaOf (*key))
            {
                copy.mute = copy.mute || vca->mute;
                copy.gainDb += vca->gainDb;
            }

            copy.folderId = 0;
            copy.vcaId = 0;
            copy.midiFromTrackId = 0;
            alone.tracks.push_back (std::move (copy));
        }
    }
}

SessionState frozenSource (const SessionState& s, torq::uint32 trackId)
{
    auto alone = s;
    alone.tracks.clear();
    // The track's own sound: stereo, which its surround pan places afterwards, or a 5.1 or 7.1
    // track's six or eight channels.
    const auto* found = s.findTrack (trackId);
    alone.surround = found != nullptr && found->isWide();
    alone.sevenOne = found != nullptr && found->sevenOne;

    if (const auto* track = s.findTrack (trackId))
    {
        auto t = *track;
        t.sends.clear();
        t.outputBusId = 0;   // applied after the frozen audio, as its volume is
        t.deviceOutput = -1;
        t.ducking = {};
        t.mute = t.solo = false;
        t.invertPolarity = false;   // applied after the frozen audio, as after live effects
        t.gainDb = 0.0f;
        t.volumeEnvelope = {};
        t.frozenAudio = nullptr;
        t.frozenFile = torq::File();
        alone.tracks.push_back (std::move (t));
    }

    addKeys (s, alone);   // what its effects' sidechains listen to
    return alone;
}

torq::uint32 duplicateTrack (SessionState& s, int track)
{
    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()))
        return 0;

    auto copy = s.tracks[(size_t) track];
    copy.id = s.nextId++;
    copy.name = copy.name + " Copy";

    for (auto& c : copy.clips)
    {
        c.id = s.nextId++;
        c.locked = false;
        c.groupId = 0;
    }

    for (auto& c : copy.noteClips)
        c.id = s.nextId++;

    s.tracks.insert (s.tracks.begin() + track + 1, std::move (copy));
    return s.tracks[(size_t) track + 1].id;
}

bool removeTrack (SessionState& s, int track)
{
    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()) || s.tracks[(size_t) track].isMaster)
        return false;

    const auto removed = s.tracks[(size_t) track].id;
    s.tracks.erase (s.tracks.begin() + track);
    s.midiBindings.erase (std::remove_if (s.midiBindings.begin(), s.midiBindings.end(), [removed] (auto& b) { return b.target.trackId == removed; }),
                          s.midiBindings.end());

    for (auto& pat : s.patterns)
        pat.channels.erase (std::remove_if (pat.channels.begin(), pat.channels.end(), [removed] (auto& ch) { return ch.trackId == removed; }),
                            pat.channels.end());

    for (auto& t : s.tracks)
    {
        t.sends.erase (std::remove_if (t.sends.begin(), t.sends.end(), [removed] (auto& send) { return send.busId == removed; }),
                       t.sends.end());

        if (t.folderId == removed)
            t.folderId = 0;

        if (t.vcaId == removed)
            t.vcaId = 0;

        if (t.midiFromTrackId == removed)
            t.midiFromTrackId = 0;

        if (t.outputBusId == removed)
            t.outputBusId = 0;

        if (t.patternBusId == removed)
            t.patternBusId = 0;

        if (t.ducking.keyTrackId == removed)
            t.ducking.keyTrackId = 0;

        t.sidechains.erase (std::remove_if (t.sidechains.begin(), t.sidechains.end(), [removed] (auto& c) { return c.keyTrackId == removed; }),
                            t.sidechains.end());
    }

    return true;
}

bool setTrackFolder (SessionState& s, torq::uint32 trackId, torq::uint32 folderId)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });
    const auto* folder = folderId != 0 ? s.findTrack (folderId) : nullptr;

    if (track == s.tracks.end() || track->isFolder || track->isMaster || track->folderId == folderId || (folderId != 0 && (folder == nullptr || ! folder->isFolder)))
        return false;

    track->folderId = folderId;
    if (folder != nullptr && folder->solo)
    {
        track->solo = true;
        track->mute = false;
    }
    else if (folder != nullptr && folder->mute)
    {
        track->solo = false;
    }
    return true;
}

bool bindMidi (SessionState& s, const MidiBinding& binding)
{
    if (binding.target.isTrack() && s.findTrack (binding.target.trackId) == nullptr)
        return false;

    const auto before = s.midiBindings;
    auto& b = s.midiBindings;
    b.erase (std::remove_if (b.begin(), b.end(), [&] (auto& o)
    {
        return (o.channel == binding.channel && o.controller == binding.controller) || o.target == binding.target;
    }), b.end());
    b.push_back (binding);
    return b != before;
}

int unbindMidi (SessionState& s, torq::uint32 trackId)
{
    const auto before = s.midiBindings.size();
    s.midiBindings.erase (std::remove_if (s.midiBindings.begin(), s.midiBindings.end(), [trackId] (auto& b)
    {
        return trackId == 0 || b.target.trackId == trackId;
    }), s.midiBindings.end());
    return (int) (before - s.midiBindings.size());
}

bool setMidiFrom (SessionState& s, torq::uint32 trackId, torq::uint32 fromId)
{
    const auto found = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });
    auto* track = found != s.tracks.end() ? &*found : nullptr;
    const auto* from = fromId != 0 ? s.findTrack (fromId) : nullptr;

    if (track == nullptr || track->isBus || track->isControl() || track->isPattern || track->midiFromTrackId == fromId
        || (fromId != 0 && (from == nullptr || from == track || from->isBus || from->isControl() || from->isPattern)))
        return false;

    track->midiFromTrackId = fromId;
    return true;
}

bool setMidiOut (SessionState& s, torq::uint32 trackId, const torq::String& port, const torq::String& name, int channel, double offsetMs)
{
    const auto found = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });
    auto* track = found != s.tracks.end() ? &*found : nullptr;

    if (track == nullptr || track->isBus || track->isControl() || track->isPattern)
        return false;

    const auto before = std::make_tuple (track->midiOutPort, track->midiOutName, track->midiOutChannel, track->midiOutOffsetMs);
    track->midiOutPort = port;
    track->midiOutName = port.isEmpty() ? torq::String() : name;
    track->midiOutChannel = torq::jlimit (0, 16, channel);
    track->midiOutOffsetMs = torq::jlimit (-SessionTrack::maxMidiOutOffsetMs, SessionTrack::maxMidiOutOffsetMs, offsetMs);

    if (port.isNotEmpty())
        track->isInstrument = true;

    return before != std::make_tuple (track->midiOutPort, track->midiOutName, track->midiOutChannel, track->midiOutOffsetMs);
}

bool setTrackVca (SessionState& s, torq::uint32 trackId, torq::uint32 vcaId)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });
    const auto* vca = vcaId != 0 ? s.findTrack (vcaId) : nullptr;

    if (track == s.tracks.end() || track->isControl() || track->isMaster || track->isPattern || track->vcaId == vcaId || (vcaId != 0 && (vca == nullptr || ! vca->isVca)))
        return false;

    track->vcaId = vcaId;
    return true;
}

bool setAutomationMode (SessionState& s, torq::uint32 trackId, AutomationMode mode)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isFolder || track->automationMode == mode)
        return false;

    track->automationMode = mode;
    return true;
}

bool setTrackOutput (SessionState& s, torq::uint32 trackId, torq::uint32 busId)
{
    const auto* bus = busId != 0 ? s.findTrack (busId) : nullptr;
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isControl() || track->isPattern || (track->outputBusId == busId && track->deviceOutput < 0)
        || (busId != 0 && (bus == nullptr || ! bus->takesBusInput() || track->isMaster)))
        return false;

    // A bus may not play into itself, nor into a bus that already feeds it (through outputs or sends).
    if (busId != 0 && track->isBus && (busId == trackId || s.feeds (*bus, trackId)))
        return false;

    track->outputBusId = busId;
    track->deviceOutput = -1;
    return true;
}

bool setTrackDeviceOutput (SessionState& s, torq::uint32 trackId, int firstChannel)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isControl() || track->isPattern || firstChannel < -1 || firstChannel >= SessionTrack::maxDeviceOutputs - 1
        || (track->deviceOutput == firstChannel && track->outputBusId == 0))
        return false;

    track->outputBusId = 0;
    track->deviceOutput = firstChannel;
    return true;
}

bool setTrackFiveOne (SessionState& s, torq::uint32 trackId, bool fiveOne)
{
    return setTrackChannels (s, trackId, fiveOne ? 6 : 2);
}

bool setTrackChannels (SessionState& s, torq::uint32 trackId, int channels)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if ((channels != 2 && channels != 6 && channels != 8) || track == s.tracks.end() || track->isBus || track->isControl() || track->isPattern
        || track->isFrozen() || torq::jmax (2, track->wideChannels()) == channels)
        return false;

    track->fiveOne = channels == 6;
    track->sevenOne = channels == 8;
    return true;
}

bool setSurround (SessionState& s, bool fiveOne)
{
    return setMasterChannels (s, fiveOne ? 6 : 2);
}

bool setMasterChannels (SessionState& s, int channels)
{
    if ((channels != 2 && channels != 6 && channels != 8) || (! s.spatial && s.masterChannels() == channels))
        return false;

    s.spatial = false;
    s.surround = channels > 2;
    s.sevenOne = channels == 8;
    return true;
}

bool setSpatial (SessionState& s, bool enabled)
{
    if (s.spatial == enabled)
        return false;

    s.spatial = enabled;
    if (enabled)
    {
        s.surround = false;
        s.sevenOne = false;
    }
    return true;
}

bool setSpatialMonitor (SessionState& s, SpatialMonitorMode mode)
{
    if (s.spatialMonitor == mode)
        return false;

    s.spatialMonitor = mode;
    return true;
}

bool setTrackSpatialRole (SessionState& s, torq::uint32 trackId, SpatialRole role)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isMaster || track->isControl() || track->isPattern
        || (track->isBus && role == SpatialRole::object) || track->spatialRole == role)
        return false;

    track->spatialRole = role;
    return true;
}

bool setTrackBinauralMode (SessionState& s, torq::uint32 trackId, BinauralMode mode)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isMaster || track->isControl() || track->isPattern || track->binauralMode == mode)
        return false;

    track->binauralMode = mode;
    return true;
}

bool setTrackSpatialObjectStereo (SessionState& s, torq::uint32 trackId, bool stereo)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isMaster || track->isControl() || track->isPattern || track->spatialObjectStereo == stereo)
        return false;

    track->spatialObjectStereo = stereo;
    return true;
}

bool setSurroundPan (SessionState& s, torq::uint32 trackId, SurroundPan pan)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isControl() || track->isPattern)
        return false;

    pan.x = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.x) ? pan.x : 0.0f);
    pan.y = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.y) ? pan.y : 1.0f);
    pan.width = torq::jlimit (0.0f, 1.0f, std::isfinite (pan.width) ? pan.width : 1.0f);
    pan.lfeDb = ! std::isfinite (pan.lfeDb) || pan.lfeDb < -60.0f ? SurroundPan::lfeOff : torq::jmin (pan.lfeDb, SurroundPan::maxLfeDb);
    pan.z = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.z) ? pan.z : 0.0f);
    pan.size = torq::jlimit (0.0f, 1.0f, std::isfinite (pan.size) ? pan.size : 0.0f);

    if (track->surroundPan == pan)
        return false;

    track->surroundPan = pan;
    return true;
}

bool setDucking (SessionState& s, torq::uint32 trackId, const Ducking& ducking)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isBus || track->isControl() || track->isPattern || ! ducking.isValid())
        return false;

    if (ducking.isOn())
    {
        const auto* key = s.findTrack (ducking.keyTrackId);

        if (key == nullptr || key->isBus || key->isControl() || key->isPattern || key->id == trackId)
            return false;

        // No loops: the key may not listen to this track, through ducking or sidechains.
        if (s.listensTo (*key, trackId))
            return false;
    }

    const auto& d = track->ducking;

    if (d.keyTrackId == ducking.keyTrackId && torq::exactlyEqual (d.amountDb, ducking.amountDb) && torq::exactlyEqual (d.thresholdDb, ducking.thresholdDb)
        && torq::exactlyEqual (d.attackMs, ducking.attackMs) && torq::exactlyEqual (d.releaseMs, ducking.releaseMs))
        return false;

    track->ducking = ducking;
    return true;
}

bool setSidechain (SessionState& s, torq::uint32 trackId, torq::uint32 slotId, torq::uint32 keyTrackId)
{
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || track->isControl() || track->isPattern || slotId == 0 || track->sidechainKey (slotId) == keyTrackId)
        return false;

    if (keyTrackId != 0)
    {
        const auto* key = s.findTrack (keyTrackId);

        if (key == nullptr || key->isBus || key->isControl() || key->isPattern || key->id == trackId || s.listensTo (*key, trackId))
            return false;
    }

    auto& list = track->sidechains;
    list.erase (std::remove_if (list.begin(), list.end(), [slotId] (auto& c) { return c.slotId == slotId; }), list.end());

    if (keyTrackId != 0)
        list.push_back ({ slotId, keyTrackId });

    return true;
}

bool setSend (SessionState& s, torq::uint32 trackId, const SessionSend& send)
{
    const auto* bus = s.findTrack (send.busId);
    auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (bus == nullptr || ! bus->takesBusInput() || track == s.tracks.end()
        || track->isMaster || track->isControl() || track->isPattern)
        return false;

    // A bus may not send to itself, nor to any bus that already feeds it (through outputs or sends).
    if (track->isBus && (send.busId == trackId || s.feeds (*bus, trackId)))
        return false;

    for (auto& existing : track->sends)
    {
        if (existing.busId == send.busId)
        {
            existing = send;
            return true;
        }
    }

    track->sends.push_back (send);
    return true;
}

bool removeSend (SessionState& s, torq::uint32 trackId, torq::uint32 busId)
{
    for (auto& t : s.tracks)
    {
        if (t.id != trackId)
            continue;

        const auto before = t.sends.size();
        t.sends.erase (std::remove_if (t.sends.begin(), t.sends.end(), [busId] (auto& send) { return send.busId == busId; }),
                       t.sends.end());
        return t.sends.size() != before;
    }

    return false;
}

bool setEnvelope (SessionState& s, torq::uint32 trackId, const AutomationTarget& target, Envelope e)
{
    const auto range = automationRange (target.parameter);

    for (auto& point : e.points)
    {
        point.frame = torq::jmax ((torq::int64) 0, point.frame);
        point.value = range.clipValue (point.value);
    }

    std::stable_sort (e.points.begin(), e.points.end(), [] (auto& a, auto& b) { return a.frame < b.frame; });

    for (auto& t : s.tracks)
    {
        if (t.id == trackId)
        {
            // A VCA fader has only a volume.
            if (t.isVca && target.parameter != AutomationParameter::volume)
                return false;

            if (target.parameter == AutomationParameter::volume)
            {
                t.volumeEnvelope = std::move (e);
            }
            else if (target.parameter == AutomationParameter::pan)
            {
                t.panEnvelope = std::move (e);
            }
            else if (target.parameter != AutomationParameter::effect)
            {
                if (t.isFolder)
                    return false;

                t.surroundEnvelopes[(size_t) ((int) target.parameter - (int) AutomationParameter::surroundX)] = std::move (e);
            }
            else
            {
                auto& all = t.effectEnvelopes;
                const auto same = [&target] (const EffectEnvelope& x) { return x.slotId == target.slotId && x.parameterId == target.parameterId; };
                all.erase (std::remove_if (all.begin(), all.end(), same), all.end());

                if (! e.isEmpty())
                    all.push_back ({ target.slotId, target.parameterId, std::move (e) });
            }

            return true;
        }
    }

    return false;
}

bool writeAutomation (SessionState& s, torq::uint32 trackId, const AutomationTarget& p,
                      const std::vector<AutomationPoint>& pass, torq::int64 returnFrames)
{
    const auto* found = s.findTrack (trackId);

    if (found == nullptr || pass.empty())
        return false;

    const auto old = *found;
    const auto start = pass.front().frame, back = pass.back().frame + torq::jmax ((torq::int64) 0, returnFrames);

    // An effect parameter with no envelope holds the value the pass started from.
    const auto oldValue = [&] (torq::int64 frame)
    {
        return p.parameter == AutomationParameter::effect && old.envelope (p).isEmpty() ? pass.front().value : old.valueAt (p, frame);
    };

    Envelope e;

    for (auto& point : old.envelope (p).points)
        if (point.frame < start)
            e.points.push_back (point);

    e.points.push_back ({ start, oldValue (start) });
    e.points.insert (e.points.end(), pass.begin(), pass.end());
    e.points.push_back ({ back, oldValue (back) });

    for (auto& point : old.envelope (p).points)
        if (point.frame > back)
            e.points.push_back (point);

    return setEnvelope (s, trackId, p, std::move (e));
}

NoteClip tidiedNoteClip (NoteClip c)
{
    c.name = c.name.trim().isEmpty() ? torq::String ("Notes") : c.name.trim();
    c.position = torq::jmax ((torq::int64) 0, c.position);
    c.offset = torq::jmax ((torq::int64) 0, c.offset);
    c.length = torq::jmax ((torq::int64) 1, c.length);
    c.loopLength = torq::jlimit ((torq::int64) 0, c.offset + c.length, c.loopLength);
    c.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, c.colour);

    for (auto& n : c.notes)
    {
        n.pitch = torq::jlimit (0, 127, n.pitch);
        n.start = torq::jmax ((torq::int64) 0, n.start);
        n.length = torq::jmax ((torq::int64) 1, n.length);
        n.velocity = n.velocity > 0.0f ? torq::jmin (1.0f, n.velocity) : 1.0f / 127.0f;
    }

    std::vector<ControllerLane> lanes;

    for (auto lane : c.lanes)
    {
        lane.controller = torq::jlimit (0, ControllerLane::pitchBend, lane.controller);

        if (lane.envelope.isEmpty() || std::any_of (lanes.begin(), lanes.end(), [&lane] (auto& l) { return l.controller == lane.controller; }))
            continue;

        for (auto& p : lane.envelope.points)
        {
            p.frame = torq::jmax ((torq::int64) 0, p.frame);
            p.value = torq::jlimit (0.0f, 1.0f, p.value);
        }

        std::stable_sort (lane.envelope.points.begin(), lane.envelope.points.end(), [] (auto& a, auto& b) { return a.frame < b.frame; });
        lanes.push_back (std::move (lane));
    }

    c.lanes = std::move (lanes);
    return c;
}

torq::uint32 addNoteClip (SessionState& s, torq::uint32 trackId, NoteClip clip)
{
    const auto track = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (track == s.tracks.end() || ! (clip.isPattern() ? track->takesPatternClips() : track->takesNoteClips()))
        return 0;

    clip = tidiedNoteClip (std::move (clip));
    clip.id = s.nextId++;
    track->noteClips.push_back (clip);
    return clip.id;
}

bool replaceNoteClip (SessionState& s, torq::uint32 clipId, const NoteClip& values)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    auto tidy = values;
    tidy.offset = c.offset;
    tidy = tidiedNoteClip (std::move (tidy));
    c.name = tidy.name;
    c.length = tidy.length;
    c.loopLength = tidy.loopLength;
    c.notes = std::move (tidy.notes);
    c.lanes = std::move (tidy.lanes);
    c.colour = tidy.colour;
    return true;
}

namespace
{
    /** e with [at, at + length) holding `line` (from lineAcross, frames from 0) and the rest as it was. */
    Envelope withLineOver (const Envelope& e, const Envelope& line, torq::int64 at, torq::int64 length)
    {
        Envelope out;

        for (auto& p : e.points)
            if (p.frame < at)
                out.points.push_back (p);

        if (at > 0 && ! out.points.empty() && out.points.back().frame < at - 1)
            out.points.push_back ({ at - 1, e.valueAt (at - 1) });

        for (auto& p : line.points)
            out.points.push_back ({ p.frame + at, p.value });

        const auto end = at + length;

        if (std::none_of (e.points.begin(), e.points.end(), [end] (auto& p) { return p.frame == end; })
            && e.points.back().frame > end - 1)
            out.points.push_back ({ end, e.valueAt (end) });

        for (auto& p : e.points)
            if (p.frame >= end)
                out.points.push_back (p);

        return out;
    }

    /** e without its points in [start, end): a straight line joins the two sides there, each side
        kept as it was (held by a point at start - 1 and one at end). */
    Envelope withoutPoints (const Envelope& e, torq::int64 start, torq::int64 end)
    {
        Envelope out;

        for (auto& p : e.points)
            if (p.frame < start - 1)
                out.points.push_back (p);

        if (start > 0)
            out.points.push_back ({ start - 1, e.valueAt (start - 1) });

        if (std::none_of (e.points.begin(), e.points.end(), [end] (auto& p) { return p.frame == end; }))
            out.points.push_back ({ end, e.valueAt (end) });

        for (auto& p : e.points)
            if (p.frame >= end)
                out.points.push_back (p);

        return out;
    }

    bool hasPointIn (const Envelope& e, torq::int64 start, torq::int64 end)
    {
        return std::any_of (e.points.begin(), e.points.end(), [=] (auto& p) { return p.frame >= start && p.frame < end; });
    }
}

bool carryAutomation (SessionState& s, const SessionState& before, const std::vector<torq::uint32>& clipIds)
{
    struct Move { torq::int64 from, to, length; };
    std::map<torq::uint32, std::vector<Move>> moves;   // by track id

    const auto spanOf = [] (const SessionState& state, torq::uint32 id) -> std::optional<std::pair<torq::uint32, torq::Range<torq::int64>>>
    {
        if (const auto w = state.findClip (id))
        {
            auto& t = state.tracks[(size_t) w->first];
            auto& c = t.clips[(size_t) w->second];
            return std::make_pair (t.id, torq::Range<torq::int64> (c.position, c.getEnd()));
        }

        if (const auto w = state.findNoteClip (id))
        {
            auto& t = state.tracks[(size_t) w->first];
            auto& c = t.noteClips[(size_t) w->second];
            return std::make_pair (t.id, torq::Range<torq::int64> (c.position, c.getEnd()));
        }

        return std::nullopt;
    };

    for (auto id : clipIds)
    {
        const auto was = spanOf (before, id), now = spanOf (s, id);

        if (was.has_value() && now.has_value() && was->first == now->first && was->second.getStart() != now->second.getStart()
            && ! was->second.isEmpty())
            moves[was->first].push_back ({ was->second.getStart(), now->second.getStart(), was->second.getLength() });
    }

    auto changed = false;

    for (auto& [trackId, list] : moves)
    {
        const auto* old = before.findTrack (trackId);
        const auto at = std::find_if (s.tracks.begin(), s.tracks.end(), [id = trackId] (auto& t) { return t.id == id; });
        auto* track = at != s.tracks.end() ? &*at : nullptr;

        if (old == nullptr || track == nullptr)
            continue;

        const auto carry = [&] (const Envelope& was, Envelope& e)
        {
            std::vector<std::pair<const Move*, Envelope>> lines;

            for (auto& m : list)
                if (hasPointIn (was, m.from, m.from + m.length))
                    lines.emplace_back (&m, lineAcross (was, m.from, m.from + m.length));

            if (lines.empty())
                return;

            auto next = e;

            for (auto& [m, line] : lines)
                next = withoutPoints (next, m->from, m->from + m->length);

            for (auto& [m, line] : lines)
            {
                next = withLineOver (next, line, m->to, m->length);
            }

            changed = changed || next != e;
            e = std::move (next);
        };

        carry (old->volumeEnvelope, track->volumeEnvelope);
        carry (old->panEnvelope, track->panEnvelope);

        for (size_t i = 0; i < track->surroundEnvelopes.size(); ++i)
            carry (old->surroundEnvelopes[i], track->surroundEnvelopes[i]);

        for (auto& effect : track->effectEnvelopes)
            for (auto& was : old->effectEnvelopes)
                if (was.slotId == effect.slotId && was.parameterId == effect.parameterId)
                    carry (was.envelope, effect.envelope);
    }

    return changed;
}

bool moveNoteClip (SessionState& s, torq::uint32 clipId, int toTrack, torq::int64 position)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value() || toTrack < 0)
        return false;

    auto& from = s.tracks[(size_t) where->first].noteClips;
    auto clip = from[(size_t) where->second];
    clip.position = torq::jmax ((torq::int64) 0, position);

    if (toTrack < (int) s.tracks.size() && ! (clip.isPattern() ? s.tracks[(size_t) toTrack].takesPatternClips() : s.tracks[(size_t) toTrack].takesNoteClips()))
        toTrack = where->first;

    if (toTrack == where->first)
    {
        from[(size_t) where->second] = std::move (clip);
        return true;
    }

    from.erase (from.begin() + where->second);

    if (toTrack >= (int) s.tracks.size())
    {
        if (clip.isPattern())
            s.addPatternTrack();
        else
            s.addInstrumentTrack();
        toTrack = (int) s.tracks.size() - 1;
    }

    s.tracks[(size_t) toTrack].noteClips.push_back (std::move (clip));
    return true;
}

bool trimNoteClip (SessionState& s, torq::uint32 clipId, torq::int64 start, torq::int64 end)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    start = torq::jmax (c.getOrigin(), torq::jmax ((torq::int64) 0, start));
    end = torq::jmax (start + 1, end);
    c.offset += start - c.position;
    c.position = start;
    c.length = end - start;
    c.loopLength = torq::jlimit ((torq::int64) 0, c.offset + c.length, c.loopLength);
    return true;
}

bool splitNoteClip (SessionState& s, torq::uint32 clipId, torq::int64 frame)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    auto& clips = s.tracks[(size_t) where->first].noteClips;
    auto& c = clips[(size_t) where->second];

    if (frame <= c.position || frame >= c.getEnd())
        return false;

    auto right = c;
    right.id = s.nextId++;
    right.offset += frame - c.position;
    right.position = frame;
    right.length = c.getEnd() - frame;
    c.length = frame - c.position;
    clips.push_back (std::move (right));
    return true;
}

torq::uint32 placeNoteClip (SessionState& s, int track, const NoteClip& clip, torq::int64 position)
{
    const bool accepts = track >= 0 && track < (int) s.tracks.size()
                      && (clip.isPattern() ? s.tracks[(size_t) track].takesPatternClips()
                                           : s.tracks[(size_t) track].takesNoteClips());
    if (! accepts)
    {
        if (clip.isPattern())
            s.addPatternTrack();
        else
            s.addInstrumentTrack();
        track = (int) s.tracks.size() - 1;
    }

    auto copy = tidiedNoteClip (clip);
    copy.id = s.nextId++;
    copy.position = torq::jmax ((torq::int64) 0, position);
    s.tracks[(size_t) track].noteClips.push_back (copy);
    return copy.id;
}

bool stretchNoteClip (SessionState& s, torq::uint32 clipId, double ratio, bool keepEnd)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value() || ! std::isfinite (ratio) || ! (ratio > 0.0))
        return false;

    ratio = torq::jlimit (1.0 / 16.0, 16.0, ratio);
    const auto scale = [ratio] (torq::int64 frames) { return (torq::int64) std::llround ((double) frames * ratio); };
    auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    const auto end = c.getEnd();
    c.offset = scale (c.offset);
    c.length = torq::jmax ((torq::int64) 1, scale (c.length));
    c.loopLength = scale (c.loopLength);

    for (auto& n : c.notes)
    {
        n.start = scale (n.start);
        n.length = torq::jmax ((torq::int64) 1, scale (n.length));
    }

    for (auto& lane : c.lanes)
        for (auto& p : lane.envelope.points)
            p.frame = scale (p.frame);

    if (keepEnd)
        c.position = torq::jmax ((torq::int64) 0, end - c.length);

    c = tidiedNoteClip (std::move (c));
    return true;
}

int transposeNotes (SessionState& s, const std::vector<torq::uint32>& clipIds, int semitones)
{
    auto changed = 0;

    for (auto id : clipIds)
    {
        const auto where = s.findNoteClip (id);

        if (! where.has_value() || semitones == 0)
            continue;

        auto moved = false;

        for (auto& n : s.tracks[(size_t) where->first].noteClips[(size_t) where->second].notes)
        {
            const auto pitch = torq::jlimit (0, 127, n.pitch + semitones);
            moved = moved || pitch != n.pitch;
            n.pitch = pitch;
        }

        changed += moved ? 1 : 0;
    }

    return changed;
}

int setNotesVelocity (SessionState& s, const std::vector<torq::uint32>& clipIds, int to, double scale)
{
    auto changed = 0;
    const auto velocityOf = [to, scale] (float v)
    {
        const auto steps = to > 0 ? (double) to : std::round ((double) v * 127.0 * scale);
        return (float) (torq::jlimit (1.0, 127.0, steps) / 127.0);
    };

    for (auto id : clipIds)
    {
        const auto where = s.findNoteClip (id);

        if (! where.has_value())
            continue;

        auto moved = false;

        for (auto& n : s.tracks[(size_t) where->first].noteClips[(size_t) where->second].notes)
        {
            const auto velocity = velocityOf (n.velocity);
            moved = moved || ! torq::exactlyEqual (velocity, n.velocity);
            n.velocity = velocity;
        }

        changed += moved ? 1 : 0;
    }

    return changed;
}

int quantizeNotes (SessionState& s, const std::vector<torq::uint32>& clipIds, const std::function<torq::int64 (torq::int64)>& nearestLine)
{
    auto changed = 0;

    for (auto id : clipIds)
    {
        const auto where = s.findNoteClip (id);

        if (! where.has_value())
            continue;

        auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
        const auto origin = c.getOrigin();
        auto moved = false;

        for (auto& n : c.notes)
        {
            const auto start = torq::jmax ((torq::int64) 0, nearestLine (origin + n.start) - origin);
            moved = moved || start != n.start;
            n.start = start;
        }

        changed += moved ? 1 : 0;
    }

    return changed;
}

int quantizeNotes (SessionState& s, const std::vector<torq::uint32>& clipIds, const NoteQuantize& q)
{
    const auto map = s.tempoMap();
    const auto strength = torq::jlimit (0.0, 1.0, q.strength);
    const auto toward = [strength] (torq::int64 from, torq::int64 to) { return from + (torq::int64) std::llround (strength * (double) (to - from)); };
    const auto lineFrame = [&] (torq::int64 frame) { return map.frameAtBeatPosition (q.nearestLine (map.beatPosition (frame))); };
    auto changed = 0;

    for (auto id : clipIds)
    {
        const auto where = s.findNoteClip (id);

        if (! where.has_value())
            continue;

        auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
        const auto origin = c.getOrigin();
        const auto before = c.notes;

        for (auto& n : c.notes)
        {
            const auto onFrame = origin + n.start, offFrame = onFrame + n.length;
            const auto start = torq::jmax (origin, toward (onFrame, lineFrame (onFrame)));

            if (q.lengths)
            {
                // At least one step: the line after the start's.
                const auto beat = map.beatPosition (start);
                const auto step = map.frameAtBeatPosition (beat + 1.0 / (double) torq::jmax (1, q.division)) - start;
                n.length = torq::jmax (torq::jmax ((torq::int64) 1, step), toward (offFrame, lineFrame (offFrame)) - start);
            }

            n.start = start - origin;
        }

        changed += c.notes != before ? 1 : 0;
    }

    return changed;
}

NoteClip flattenedNoteClip (const NoteClip& c)
{
    auto flat = c;
    flat.notes.clear();
    flat.lanes.clear();
    flat.offset = 0;
    flat.loopLength = 0;

    const auto laneFor = [&flat] (int controller) -> ControllerLane&
    {
        for (auto& lane : flat.lanes)
            if (lane.controller == controller)
                return lane;

        flat.lanes.push_back ({ controller, {} });
        return flat.lanes.back();
    };

    const auto end = c.getEnd();
    const auto period = torq::jmax ((torq::int64) 1, c.getPeriod());

    for (auto pass = c.getOrigin(); pass < end; pass += period)
    {
        for (auto n : c.notes)
        {
            const auto at = pass + n.start;

            if (at < c.position || at >= end)
                continue;

            n.start = at - c.position;
            n.length = torq::jmin (n.length, end - at);
            flat.notes.push_back (n);
        }

        for (auto& lane : c.lanes)
            for (auto& p : lane.envelope.points)
                if (const auto at = pass + p.frame; at >= c.position && at < end)
                    laneFor (lane.controller).envelope.add (at - c.position, p.value);

        if (c.loopLength <= 0)
            break;
    }

    // Each lane starts with its value at the clip's start, as the clip did.
    for (auto& lane : c.lanes)
        if (const auto value = c.laneValueAt (lane, c.position))
        {
            auto& target = laneFor (lane.controller);

            if (target.envelope.points.empty() || target.envelope.points.front().frame != 0)
                target.envelope.add (0, *value);
        }

    std::stable_sort (flat.notes.begin(), flat.notes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    return flat;
}

bool mergeNoteClips (SessionState& s, torq::uint32 clipId, torq::uint32 otherId)
{
    const auto a = s.findNoteClip (clipId), b = s.findNoteClip (otherId);

    if (! a.has_value() || ! b.has_value() || a->first != b->first || clipId == otherId)
        return false;

    auto& clips = s.tracks[(size_t) a->first].noteClips;
    const auto first = flattenedNoteClip (clips[(size_t) a->second]), second = flattenedNoteClip (clips[(size_t) b->second]);
    const auto& earlier = first.position <= second.position ? first : second;
    auto merged = earlier;
    merged.id = clipId;
    merged.muted = clips[(size_t) a->second].muted;
    merged.position = torq::jmin (first.position, second.position);
    merged.length = torq::jmax (first.getEnd(), second.getEnd()) - merged.position;
    merged.notes.clear();
    merged.lanes.clear();

    const auto laneFor = [&merged] (int controller) -> ControllerLane&
    {
        for (auto& lane : merged.lanes)
            if (lane.controller == controller)
                return lane;

        merged.lanes.push_back ({ controller, {} });
        return merged.lanes.back();
    };

    for (const auto* part : { &first, &second })
    {
        for (auto n : part->notes)
        {
            n.start += part->position - merged.position;
            merged.notes.push_back (n);
        }

        for (auto& lane : part->lanes)
            for (auto& p : lane.envelope.points)
                laneFor (lane.controller).envelope.add (p.frame + part->position - merged.position, p.value);
    }

    std::stable_sort (merged.notes.begin(), merged.notes.end(), [] (auto& x, auto& y) { return x.start < y.start; });
    clips[(size_t) a->second] = tidiedNoteClip (std::move (merged));
    clips.erase (clips.begin() + b->second);
    return true;
}

bool clearNoteRange (SessionState& s, int track, torq::int64 start, torq::int64 end)
{
    if (! torq::isPositiveAndBelow (track, (int) s.tracks.size()) || end <= start || s.tracks[(size_t) track].isFrozen())
        return false;

    auto& clips = s.tracks[(size_t) track].noteClips;
    std::vector<NoteClip> kept;
    auto changed = false;

    for (auto& c : clips)
    {
        if (end <= c.position || start >= c.getEnd())
        {
            kept.push_back (c);
            continue;
        }

        changed = true;

        if (start > c.position)
        {
            auto left = c;
            left.length = start - c.position;
            kept.push_back (std::move (left));
        }

        if (end < c.getEnd())
        {
            auto right = c;
            right.id = start > c.position ? s.nextId++ : c.id;
            right.offset += end - c.position;
            right.length = c.getEnd() - end;
            right.position = end;
            kept.push_back (std::move (right));
        }
    }

    clips = std::move (kept);
    return changed;
}

bool removeNoteClip (SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    auto& clips = s.tracks[(size_t) where->first].noteClips;
    clips.erase (clips.begin() + where->second);
    return true;
}

bool setNoteClipMuted (SessionState& s, torq::uint32 clipId, bool muted)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];

    if (c.muted == muted)
        return false;

    c.muted = muted;
    return true;
}

//==============================================================================
namespace
{
    void syncPlacedPatternClips (SessionState& s, const SessionPattern& pat, torq::int64 oldLength = 0)
    {
        const auto newLen = pat.lengthFrames (s.tempoMap());

        for (auto& t : s.tracks)
            for (auto& c : t.noteClips)
                if (c.patternId == pat.id)
                {
                    c.name = pat.name;
                    c.colour = pat.colour;

                    if (oldLength > 0 && newLen != oldLength)
                    {
                        if (c.length == oldLength)
                            c.length = newLen;

                        if (c.loopLength == oldLength)
                            c.loopLength = newLen;
                    }
                }
    }

    int clampStepsPerBar (int spb) noexcept
    {
        for (int allowed : { 8, 12, 16, 24, 32 })
            if (spb == allowed)
                return allowed;

        return 16;
    }

    void sortNotes (std::vector<ClipNote>& notes)
    {
        std::sort (notes.begin(), notes.end(), [] (const ClipNote& a, const ClipNote& b)
        {
            return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
        });
    }
}

torq::uint32 addPattern (SessionState& s, const torq::String& name, int bars, int stepsPerBar)
{
    auto& p = s.addPattern (name);
    p.bars = torq::jlimit (1, SessionPattern::maxBars, bars);
    p.stepsPerBar = clampStepsPerBar (stepsPerBar);
    return p.id;
}

bool renamePattern (SessionState& s, torq::uint32 patternId, const torq::String& name)
{
    auto* p = s.findPattern (patternId);
    const auto trimmed = name.trim();

    if (p == nullptr || trimmed.isEmpty() || p->name == trimmed)
        return false;

    p->name = trimmed;
    syncPlacedPatternClips (s, *p);
    return true;
}

bool setPatternColour (SessionState& s, torq::uint32 patternId, int colour)
{
    auto* p = s.findPattern (patternId);
    colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, colour);

    if (p == nullptr || p->colour == colour)
        return false;

    p->colour = colour;
    syncPlacedPatternClips (s, *p);
    return true;
}

bool setPatternGrid (SessionState& s, torq::uint32 patternId, int bars, int stepsPerBar, double swing)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr)
        return false;

    bars = torq::jlimit (1, SessionPattern::maxBars, bars);
    stepsPerBar = clampStepsPerBar (stepsPerBar);
    swing = torq::jlimit (0.5, NoteQuantize::maxSwing, swing);

    if (p->bars == bars && p->stepsPerBar == stepsPerBar && torq::exactlyEqual (p->swing, swing))
        return false;

    const auto oldLen = p->lengthFrames (s.tempoMap());
    p->bars = bars;
    p->stepsPerBar = stepsPerBar;
    p->swing = swing;
    syncPlacedPatternClips (s, *p, oldLen);
    return true;
}

bool setPatternChannelMute (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, bool muted)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || s.findTrack (trackId) == nullptr)
        return false;

    auto& ch = p->getOrAddChannel (trackId);

    if (ch.muted == muted)
        return false;

    ch.muted = muted;
    return true;
}

bool setPatternStep (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int step, bool active, int pitch, float velocity)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || s.findTrack (trackId) == nullptr)
        return false;

    const auto total = p->totalSteps();

    if (step < 0 || step >= total)
        return false;

    const auto map = s.tempoMap();
    const auto frame = p->stepFrame (step, map);
    const auto dur = p->stepDuration (map);
    const auto tol = torq::jmax ((torq::int64) 1, dur / 3);
    auto& ch = p->getOrAddChannel (trackId);

    auto matchesStep = [&] (const ClipNote& n)
    {
        return std::abs (n.start - frame) <= tol;
    };

    const auto hadAny = std::any_of (ch.notes.begin(), ch.notes.end(), matchesStep);

    if (! active)
    {
        if (! hadAny)
            return false;

        ch.notes.erase (std::remove_if (ch.notes.begin(), ch.notes.end(), matchesStep), ch.notes.end());
        return true;
    }

    if (hadAny)
    {
        // Update existing note on that step if pitch/velocity changed.
        auto changed = false;

        for (auto& n : ch.notes)
            if (matchesStep (n))
            {
                const auto v = torq::jlimit (0.05f, 1.0f, velocity);
                const auto pi = torq::jlimit (0, 127, pitch);

                if (n.pitch != pi || ! torq::exactlyEqual (n.velocity, v))
                {
                    n.pitch = pi;
                    n.velocity = v;
                    changed = true;
                }
            }

        return changed;
    }

    ClipNote note;
    note.pitch = torq::jlimit (0, 127, pitch);
    note.start = frame;
    note.length = dur;
    note.velocity = torq::jlimit (0.05f, 1.0f, velocity);
    ch.notes.push_back (note);
    sortNotes (ch.notes);
    return true;
}

bool togglePatternStep (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int step, int pitch, float velocity)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || s.findTrack (trackId) == nullptr || step < 0 || step >= p->totalSteps())
        return false;

    const auto map = s.tempoMap();
    const auto frame = p->stepFrame (step, map);
    const auto tol = torq::jmax ((torq::int64) 1, p->stepDuration (map) / 3);
    const auto* ch = p->findChannel (trackId);
    const auto isOn = ch != nullptr && std::any_of (ch->notes.begin(), ch->notes.end(), [&] (const ClipNote& n)
    {
        return std::abs (n.start - frame) <= tol;
    });

    return setPatternStep (s, patternId, trackId, step, ! isOn, pitch, velocity);
}

bool setPatternStepVelocity (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int step, float velocity)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || step < 0 || step >= p->totalSteps())
        return false;

    auto* ch = p->findChannel (trackId);

    if (ch == nullptr)
        return false;

    const auto map = s.tempoMap();
    const auto frame = p->stepFrame (step, map);
    const auto tol = torq::jmax ((torq::int64) 1, p->stepDuration (map) / 3);
    const auto v = torq::jlimit (0.05f, 1.0f, velocity);
    auto changed = false;

    for (auto& n : ch->notes)
        if (std::abs (n.start - frame) <= tol && ! torq::exactlyEqual (n.velocity, v))
        {
            n.velocity = v;
            changed = true;
        }

    return changed;
}

bool setPatternStepPitch (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int step, int pitch)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || step < 0 || step >= p->totalSteps())
        return false;

    auto* ch = p->findChannel (trackId);

    if (ch == nullptr)
        return false;

    const auto map = s.tempoMap();
    const auto frame = p->stepFrame (step, map);
    const auto tol = torq::jmax ((torq::int64) 1, p->stepDuration (map) / 3);
    const auto clamped = torq::jlimit (0, 127, pitch);
    auto changed = false;

    for (auto& n : ch->notes)
        if (std::abs (n.start - frame) <= tol && n.pitch != clamped)
        {
            n.pitch = clamped;
            changed = true;
        }

    if (changed)
        sortNotes (ch->notes);

    return changed;
}

bool setPatternStepPan (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int step, float panNorm)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || s.findTrack (trackId) == nullptr || step < 0 || step >= p->totalSteps())
        return false;

    const auto map = s.tempoMap();
    const auto frame = p->stepFrame (step, map);
    const auto tol = torq::jmax ((torq::int64) 1, p->stepDuration (map) / 3);
    const auto v = torq::jlimit (0.0f, 1.0f, panNorm);
    auto& ch = p->getOrAddChannel (trackId);

    auto it = std::find_if (ch.lanes.begin(), ch.lanes.end(), [] (const ControllerLane& lane) { return lane.controller == 10; });

    if (it == ch.lanes.end())
    {
        ControllerLane panLane;
        panLane.controller = 10;
        panLane.envelope.add (frame, v);
        ch.lanes.push_back (std::move (panLane));
        return true;
    }

    auto& pts = it->envelope.points;
    for (auto& pt : pts)
    {
        if (std::abs (pt.frame - frame) <= tol)
        {
            if (torq::exactlyEqual (pt.value, v) && pt.frame == frame)
                return false;
            pt.frame = frame;
            pt.value = v;
            return true;
        }
    }

    it->envelope.add (frame, v);
    return true;
}

bool setPatternChannelNotes (SessionState& s, torq::uint32 patternId, torq::uint32 trackId,
                             std::vector<ClipNote> notes, std::vector<ControllerLane> lanes)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr || s.findTrack (trackId) == nullptr)
        return false;

    sortNotes (notes);
    auto& ch = p->getOrAddChannel (trackId);

    if (ch.notes == notes && ch.lanes == lanes)
        return false;

    ch.notes = std::move (notes);
    ch.lanes = std::move (lanes);
    return true;
}

bool transposePatternChannel (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int semitones)
{
    if (semitones == 0)
        return false;

    auto* p = s.findPattern (patternId);
    auto* ch = p != nullptr ? p->findChannel (trackId) : nullptr;

    if (ch == nullptr || ch->notes.empty())
        return false;

    bool changed = false;
    for (auto& n : ch->notes)
    {
        const int nextPitch = torq::jlimit (0, 127, n.pitch + semitones);
        if (nextPitch != n.pitch)
        {
            n.pitch = nextPitch;
            changed = true;
        }
    }

    if (changed)
        sortNotes (ch->notes);

    return changed;
}

bool transposePattern (SessionState& s, torq::uint32 patternId, int semitones)
{
    if (semitones == 0)
        return false;

    auto* p = s.findPattern (patternId);
    if (p == nullptr)
        return false;

    bool changed = false;
    for (auto& ch : p->channels)
    {
        const auto* tr = s.findTrack (ch.trackId);
        if (tr != nullptr && tr->drumGrid)
            continue;
        changed = transposePatternChannel (s, patternId, ch.trackId, semitones) || changed;
    }

    return changed;
}

bool clearPatternChannel (SessionState& s, torq::uint32 patternId, torq::uint32 trackId)
{
    auto* p = s.findPattern (patternId);

    if (p == nullptr)
        return false;

    auto* ch = p->findChannel (trackId);

    if (ch == nullptr || (ch->notes.empty() && ch->lanes.empty()))
        return false;

    ch->notes.clear();
    ch->lanes.clear();
    return true;
}

torq::uint32 clonePattern (SessionState& s, torq::uint32 patternId, const torq::String& newName)
{
    const auto* src = s.findPattern (patternId);

    if (src == nullptr)
        return 0;

    auto copy = *src;
    copy.id = s.nextId++;

    if (newName.trim().isNotEmpty())
    {
        copy.name = newName.trim();
    }
    else
    {
        for (int suffix = 2; suffix < 999; ++suffix)
        {
            const auto candidate = src->name + " #" + torq::String (suffix);
            const auto used = std::any_of (s.patterns.begin(), s.patterns.end(), [&] (auto& p) { return p.name == candidate; });

            if (! used)
            {
                copy.name = candidate;
                break;
            }
        }
    }

    copy.colour = (copy.colour + 1) % (int) TrackColours::palette.size();
    const auto id = copy.id;
    s.patterns.push_back (std::move (copy));
    return id;
}

bool removePattern (SessionState& s, torq::uint32 patternId)
{
    const auto it = std::find_if (s.patterns.begin(), s.patterns.end(), [patternId] (auto& p) { return p.id == patternId; });

    if (it == s.patterns.end())
        return false;

    s.patterns.erase (it);

    for (auto& t : s.tracks)
        t.noteClips.erase (std::remove_if (t.noteClips.begin(), t.noteClips.end(), [patternId] (auto& c) { return c.patternId == patternId; }),
                           t.noteClips.end());

    return true;
}

torq::uint32 placePattern (SessionState& s, torq::uint32 patternId, int trackIndex, torq::int64 position, int repeats)
{
    const auto* pat = s.findPattern (patternId);

    if (pat == nullptr)
        return 0;

    // Pattern clips live exclusively on dedicated Pattern Tracks so they stay cleanly separated
    // from Instrument tracks' standalone Piano Roll MIDI clips.
    if (torq::isPositiveAndBelow (trackIndex, (int) s.tracks.size()) && s.tracks[(size_t) trackIndex].takesPatternClips())
    {
        // Use the requested Pattern Track directly.
    }
    else if (trackIndex >= (int) s.tracks.size())
    {
        // Dropped below the last track: add a new Pattern Track lane.
        s.addPatternTrack();
        trackIndex = (int) s.tracks.size() - 1;
    }
    else
    {
        // Dropped on a non-pattern track or called with trackIndex < 0: route to the first
        // existing Pattern Track, or auto-create "Pattern Track 1" if none exists yet.
        trackIndex = -1;
        for (size_t i = 0; i < s.tracks.size(); ++i)
            if (s.tracks[i].takesPatternClips())
            {
                trackIndex = (int) i;
                break;
            }

        if (trackIndex < 0)
        {
            s.addPatternTrack();
            trackIndex = (int) s.tracks.size() - 1;
            if (trackIndex > 0)
            {
                SessionEdits::moveTrack (s, trackIndex, 0);
                trackIndex = 0;
            }
        }
    }

    const auto patLen = pat->lengthFrames (s.tempoMap());
    NoteClip clip;
    clip.id = s.nextId++;
    clip.name = pat->name;
    clip.colour = pat->colour;
    clip.patternId = patternId;
    clip.position = torq::jmax ((torq::int64) 0, position);
    clip.offset = 0;
    clip.loopLength = patLen;
    clip.length = patLen * (torq::int64) torq::jmax (1, repeats);
    s.tracks[(size_t) trackIndex].noteClips.push_back (std::move (clip));
    const auto placedId = s.tracks[(size_t) trackIndex].noteClips.back().id;

    // If this Pattern Track already has a linked Pattern FX Bus, route any unrouted channels of
    // this pattern into that bus automatically so new patterns inherit the Pattern Track's FX.
    if (const auto busId = s.tracks[(size_t) trackIndex].patternBusId; busId != 0)
    {
        if (const auto* patAfter = s.findPattern (patternId))
            for (const auto& ch : patAfter->channels)
                if (auto* instTrack = s.findTrack (ch.trackId); instTrack != nullptr && instTrack->outputBusId == 0)
                    setTrackOutput (s, ch.trackId, busId);
    }

    return placedId;
}

torq::uint32 ensurePatternTrackBus (SessionState& s, torq::uint32 patternTrackId)
{
    const auto* patTrack = s.findTrack (patternTrackId);
    if (patTrack == nullptr || ! patTrack->isPattern)
        return 0;

    torq::uint32 busId = patTrack->patternBusId;
    if (busId == 0 || s.findTrack (busId) == nullptr || ! s.findTrack (busId)->takesBusInput())
    {
        const auto patName = patTrack->name;
        const auto patCol = patTrack->colour;
        auto& bus = s.addBus();
        bus.name = patName + " FX";
        bus.colour = patCol;
        bus.hidden = true;   // stays clean in timeline lanes; visible in Mixer & Pattern Track FX
        busId = bus.id;
        for (auto& tr : s.tracks)
            if (tr.id == patternTrackId)
                tr.patternBusId = busId;
    }

    if (const auto* ptNow = s.findTrack (patternTrackId))
    {
        for (const auto chId : s.patternTrackChannels (*ptNow))
            if (const auto* tr = s.findTrack (chId); tr != nullptr && tr->outputBusId == 0)
                setTrackOutput (s, chId, busId);
    }

    return busId;
}

torq::uint32 makePatternClipUnique (SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return 0;

    const auto origPatternId = s.tracks[(size_t) where->first].noteClips[(size_t) where->second].patternId;

    if (origPatternId == 0)
        return 0;

    const auto newPatId = clonePattern (s, origPatternId);

    if (newPatId == 0)
        return 0;

    const auto* newPat = s.findPattern (newPatId);
    auto& clip = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    clip.patternId = newPatId;
    clip.name = newPat->name;
    clip.colour = newPat->colour;
    return newPatId;
}

bool unlinkPatternClip (SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findNoteClip (clipId);

    if (! where.has_value())
        return false;

    const auto clip = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];

    if (clip.patternId == 0)
        return false;

    const auto* pat = s.findPattern (clip.patternId);

    if (pat == nullptr)
        return false;

    const auto patCopy = *pat;
    s.tracks[(size_t) where->first].noteClips.erase (s.tracks[(size_t) where->first].noteClips.begin() + where->second);

    for (auto& ch : patCopy.channels)
    {
        if (ch.muted || (ch.notes.empty() && ch.lanes.empty()))
            continue;

        for (auto& t : s.tracks)
            if (t.id == ch.trackId && t.takesNoteClips())
            {
                NoteClip independent;
                independent.id = s.nextId++;
                independent.name = patCopy.name + " (" + t.name + ")";
                independent.position = clip.position;
                independent.offset = clip.offset;
                independent.length = clip.length;
                independent.loopLength = clip.loopLength;
                independent.notes = ch.notes;
                independent.lanes = ch.lanes;
                independent.channel = ch.channel;
                independent.colour = clip.colour;
                independent.muted = clip.muted;
                t.noteClips.push_back (std::move (independent));
                break;
            }
    }

    return true;
}

std::vector<torq::uint32> splitPatternByChannel (SessionState& s, torq::uint32 patternId, bool replacePlacedClips)
{
    std::vector<torq::uint32> created;
    const auto* src = s.findPattern (patternId);

    if (src == nullptr)
        return created;

    const auto srcCopy = *src;
    std::vector<std::pair<torq::uint32, torq::uint32>> channelToNewPattern;   // (trackId, newPatternId)

    for (auto& ch : srcCopy.channels)
    {
        if (ch.notes.empty() && ch.lanes.empty())
            continue;

        const auto* track = s.findTrack (ch.trackId);

        if (track == nullptr)
            continue;

        SessionPattern split;
        split.id = s.nextId++;
        split.name = srcCopy.name + " - " + track->name;
        split.colour = track->colour >= 0 ? track->colour : srcCopy.colour;
        split.bars = srcCopy.bars;
        split.stepsPerBar = srcCopy.stepsPerBar;
        split.swing = srcCopy.swing;
        split.channels.push_back (ch);
        created.push_back (split.id);
        channelToNewPattern.push_back ({ ch.trackId, split.id });
        s.patterns.push_back (std::move (split));
    }

    if (replacePlacedClips && ! channelToNewPattern.empty())
    {
        struct Placed { torq::int64 pos, offset, length, loop; bool muted; };
        std::vector<Placed> placements;

        for (auto& t : s.tracks)
        {
            for (auto& c : t.noteClips)
                if (c.patternId == patternId)
                    placements.push_back ({ c.position, c.offset, c.length, c.loopLength, c.muted });

            t.noteClips.erase (std::remove_if (t.noteClips.begin(), t.noteClips.end(), [patternId] (auto& c) { return c.patternId == patternId; }),
                               t.noteClips.end());
        }

        // Place each split single-channel pattern onto its own dedicated Pattern Track lane.
        std::vector<size_t> patternLaneIndices;
        for (size_t ti = 0; ti < s.tracks.size(); ++ti)
            if (s.tracks[ti].takesPatternClips())
                patternLaneIndices.push_back (ti);

        while (patternLaneIndices.size() < channelToNewPattern.size())
        {
            s.addPatternTrack();
            patternLaneIndices.push_back (s.tracks.size() - 1);
        }

        for (const auto& pl : placements)
            for (size_t ci = 0; ci < channelToNewPattern.size(); ++ci)
            {
                const auto newPatId = channelToNewPattern[ci].second;
                const auto* np = s.findPattern (newPatId);
                NoteClip nc;
                nc.id = s.nextId++;
                nc.name = np->name;
                nc.colour = np->colour;
                nc.patternId = newPatId;
                nc.position = pl.pos;
                nc.offset = pl.offset;
                nc.length = pl.length;
                nc.loopLength = pl.loop;
                nc.muted = pl.muted;
                s.tracks[patternLaneIndices[ci]].noteClips.push_back (std::move (nc));
            }
    }

    return created;
}

bool soloPatternChannel (SessionState& s, torq::uint32 patternId, torq::uint32 trackId)
{
    auto* p = s.findPattern (patternId);
    if (p == nullptr || s.findTrack (trackId) == nullptr)
        return false;

    p->getOrAddChannel (trackId);

    bool alreadySoloed = true;
    int otherCount = 0;
    for (auto& ch : p->channels)
    {
        if (ch.trackId == trackId)
        {
            if (ch.muted)
                alreadySoloed = false;
        }
        else if (! ch.notes.empty() || ! ch.lanes.empty())
        {
            ++otherCount;
            if (! ch.muted)
                alreadySoloed = false;
        }
    }

    if (alreadySoloed && otherCount > 0)
    {
        for (auto& ch : p->channels)
            ch.muted = false;
        return true;
    }

    bool changed = false;
    for (auto& ch : p->channels)
    {
        const bool nextMuted = (ch.trackId != trackId);
        if (ch.muted != nextMuted)
        {
            ch.muted = nextMuted;
            changed = true;
        }
    }
    return changed;
}

bool mergePatternChannelNotes (SessionState& s, torq::uint32 patternId, torq::uint32 trackId,
                               const std::vector<ClipNote>& addedNotes, const std::vector<ControllerLane>& addedLanes)
{
    auto* p = s.findPattern (patternId);
    if (p == nullptr || s.findTrack (trackId) == nullptr)
        return false;

    if (addedNotes.empty() && addedLanes.empty())
        return false;

    const auto patLen = torq::jmax ((torq::int64) 1, p->lengthFrames (s.tempoMap()));
    auto& ch = p->getOrAddChannel (trackId);

    for (auto n : addedNotes)
    {
        auto wrapped = n.start % patLen;
        if (wrapped < 0)
            wrapped += patLen;
        n.start = wrapped;
        n.length = torq::jlimit ((torq::int64) 1, torq::jmax ((torq::int64) 1, patLen - n.start), n.length);
        ch.notes.push_back (n);
    }

    std::stable_sort (ch.notes.begin(), ch.notes.end(), [] (const ClipNote& a, const ClipNote& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });

    for (const auto& lane : addedLanes)
    {
        auto it = std::find_if (ch.lanes.begin(), ch.lanes.end(), [&] (const ControllerLane& existing)
        {
            return existing.controller == lane.controller;
        });

        if (it == ch.lanes.end())
        {
            ControllerLane copy;
            copy.controller = lane.controller;
            for (const auto& pt : lane.envelope.points)
            {
                auto f = pt.frame % patLen;
                if (f < 0)
                    f += patLen;
                copy.envelope.add (f, pt.value);
            }
            if (! copy.envelope.points.empty())
                ch.lanes.push_back (std::move (copy));
        }
        else
        {
            for (const auto& pt : lane.envelope.points)
            {
                auto f = pt.frame % patLen;
                if (f < 0)
                    f += patLen;
                it->envelope.add (f, pt.value);
            }
        }
    }

    return true;
}

bool shiftPatternChannelSteps (SessionState& s, torq::uint32 patternId, torq::uint32 trackId, int stepDelta)
{
    if (stepDelta == 0)
        return false;

    auto* p = s.findPattern (patternId);
    if (p == nullptr)
        return false;

    auto* ch = p->findChannel (trackId);
    if (ch == nullptr || (ch->notes.empty() && ch->lanes.empty()))
        return false;

    const auto map = s.tempoMap();
    const auto patLen = torq::jmax ((torq::int64) 1, p->lengthFrames (map));
    const auto deltaFrames = (torq::int64) stepDelta * p->stepDuration (map);

    for (auto& n : ch->notes)
    {
        auto shifted = (n.start + deltaFrames) % patLen;
        if (shifted < 0)
            shifted += patLen;
        n.start = shifted;
    }

    std::stable_sort (ch->notes.begin(), ch->notes.end(), [] (const ClipNote& a, const ClipNote& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });

    for (auto& lane : ch->lanes)
    {
        Envelope shiftedEnv;
        for (const auto& pt : lane.envelope.points)
        {
            auto f = (pt.frame + deltaFrames) % patLen;
            if (f < 0)
                f += patLen;
            shiftedEnv.add (f, pt.value);
        }
        lane.envelope = std::move (shiftedEnv);
    }

    return true;
}

std::pair<torq::uint32, torq::uint32> convertNoteClipsToPattern (SessionState& s, const std::vector<torq::uint32>& clipIds, const torq::String& name)
{
    struct SourceClip
    {
        torq::uint32 trackId = 0;
        NoteClip clip;
    };

    std::vector<SourceClip> sources;
    std::set<torq::uint32> seen;

    for (auto cid : clipIds)
    {
        if (cid == 0 || ! seen.insert (cid).second)
            continue;

        if (const auto where = s.findNoteClip (cid); where.has_value())
        {
            const auto& tr = s.tracks[(size_t) where->first];
            const auto& nc = tr.noteClips[(size_t) where->second];
            if (! nc.isPattern() && tr.takesNoteClips())
                sources.push_back ({ tr.id, nc });
        }
    }

    if (sources.empty())
        return { 0u, 0u };

    torq::int64 earliest = sources.front().clip.position;
    torq::int64 latest = sources.front().clip.getEnd();

    for (const auto& src : sources)
    {
        earliest = torq::jmin (earliest, src.clip.position);
        latest = torq::jmax (latest, src.clip.getEnd());
    }

    const auto map = s.tempoMap();
    const double barFrames = (double) torq::jmax ((torq::int64) 1, map.frameAtBeatPosition ((double) torq::jmax (1, s.beatsPerBar)));
    const auto span = torq::jmax ((torq::int64) 1, latest - earliest);
    const int bars = torq::jlimit (1, SessionPattern::maxBars, (int) std::ceil ((double) span / barFrames));
    const torq::String patName = name.isNotEmpty() ? name
                                                   : (sources.front().clip.name.isNotEmpty() ? sources.front().clip.name : torq::String());

    const auto patId = addPattern (s, patName, bars, 16);
    if (patId == 0)
        return { 0u, 0u };

    const auto patLen = torq::jmax ((torq::int64) 1, s.findPattern (patId)->lengthFrames (map));

    for (const auto& src : sources)
    {
        const auto relShift = src.clip.position - earliest;
        const auto period = src.clip.loopLength > 0 ? src.clip.loopLength : torq::jmax ((torq::int64) 1, src.clip.offset + src.clip.length);
        const auto clipVisibleEnd = src.clip.offset + src.clip.length;
        std::vector<ClipNote> shiftedNotes;

        for (torq::int64 passStart = (src.clip.offset / period) * period; passStart < clipVisibleEnd; passStart += period)
        {
            for (auto n : src.clip.notes)
            {
                const auto absStart = passStart + n.start;
                if (absStart < src.clip.offset || absStart >= clipVisibleEnd)
                    continue;
                const auto clippedEnd = torq::jmin (absStart + n.length, clipVisibleEnd);
                n.start = (absStart - src.clip.offset) + relShift;
                n.length = torq::jmax ((torq::int64) 1, clippedEnd - absStart);
                if (n.start >= 0 && n.start < patLen)
                    shiftedNotes.push_back (n);
            }
            if (src.clip.loopLength <= 0)
                break;
        }

        std::vector<ControllerLane> shiftedLanes;
        for (const auto& lane : src.clip.lanes)
        {
            ControllerLane copy;
            copy.controller = lane.controller;
            for (const auto& pt : lane.envelope.points)
            {
                const auto f = (pt.frame - src.clip.offset) + relShift;
                if (f >= 0 && f <= patLen)
                    copy.envelope.add (f, pt.value);
            }
            if (! copy.envelope.points.empty())
                shiftedLanes.push_back (std::move (copy));
        }

        mergePatternChannelNotes (s, patId, src.trackId, shiftedNotes, shiftedLanes);
        if (auto* pat = s.findPattern (patId))
            if (auto* ch = pat->findChannel (src.trackId))
                ch->channel = src.clip.channel;

        removeNoteClip (s, src.clip.id);
    }

    // Place on the first existing Pattern Track (or create one automatically).
    int patTrackIdx = -1;
    for (size_t i = 0; i < s.tracks.size(); ++i)
        if (s.tracks[i].takesPatternClips())
        {
            patTrackIdx = (int) i;
            break;
        }

    const auto placedClipId = placePattern (s, patId, patTrackIdx, earliest, 1);
    return { patId, placedClipId };
}

std::pair<torq::uint32, torq::uint32> mergePatternClips (SessionState& s, const std::vector<torq::uint32>& clipIds, const torq::String& name)
{
    struct SourcePatClip
    {
        int trackIndex = -1;
        NoteClip clip;
        SessionPattern pattern;
    };

    std::vector<SourcePatClip> sources;
    std::set<torq::uint32> seen;

    for (auto cid : clipIds)
    {
        if (cid == 0 || ! seen.insert (cid).second)
            continue;

        if (const auto where = s.findNoteClip (cid); where.has_value())
        {
            const auto& nc = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
            if (nc.isPattern())
                if (const auto* pat = s.findPattern (nc.patternId))
                    sources.push_back ({ where->first, nc, *pat });
        }
    }

    if (sources.size() < 2)
        return { 0u, 0u };

    std::stable_sort (sources.begin(), sources.end(), [] (const SourcePatClip& a, const SourcePatClip& b)
    {
        return a.clip.position != b.clip.position ? a.clip.position < b.clip.position : a.trackIndex < b.trackIndex;
    });

    torq::int64 earliest = sources.front().clip.position;
    torq::int64 latest = sources.front().clip.getEnd();
    int maxStepsPerBar = 16;

    for (const auto& src : sources)
    {
        earliest = torq::jmin (earliest, src.clip.position);
        latest = torq::jmax (latest, src.clip.getEnd());
        maxStepsPerBar = torq::jmax (maxStepsPerBar, src.pattern.stepsPerBar);
    }

    const auto map = s.tempoMap();
    const double barFrames = (double) torq::jmax ((torq::int64) 1, map.frameAtBeatPosition ((double) torq::jmax (1, s.beatsPerBar)));
    const auto span = torq::jmax ((torq::int64) 1, latest - earliest);
    const int bars = torq::jmax (1, (int) std::ceil ((double) span / barFrames));
    const torq::String patName = name.isNotEmpty() ? name : (sources.front().pattern.name + " Merged");
    const int targetTrackIndex = sources.front().trackIndex;

    const auto newPatId = addPattern (s, patName, bars, maxStepsPerBar);
    if (newPatId == 0)
        return { 0u, 0u };

    if (auto* created = s.findPattern (newPatId))
        created->colour = sources.front().pattern.colour;

    const auto newPatLen = torq::jmax ((torq::int64) 1, s.findPattern (newPatId)->lengthFrames (map));

    for (const auto& src : sources)
    {
        if (src.clip.muted)
        {
            removeNoteClip (s, src.clip.id);
            continue;
        }

        const auto relShift = src.clip.position - earliest;
        const auto patLen = torq::jmax ((torq::int64) 1, src.pattern.lengthFrames (map));
        const auto period = src.clip.loopLength > 0 ? src.clip.loopLength : patLen;
        const auto clipVisibleEnd = src.clip.offset + src.clip.length;

        for (const auto& ch : src.pattern.channels)
        {
            if (ch.muted || (ch.notes.empty() && ch.lanes.empty()))
                continue;

            std::vector<ClipNote> shiftedNotes;
            for (torq::int64 passStart = (src.clip.offset / period) * period; passStart < clipVisibleEnd; passStart += period)
            {
                for (auto n : ch.notes)
                {
                    const auto absStart = passStart + n.start;
                    if (absStart < src.clip.offset || absStart >= clipVisibleEnd)
                        continue;
                    const auto clippedEnd = torq::jmin (absStart + n.length, clipVisibleEnd);
                    n.start = (absStart - src.clip.offset) + relShift;
                    n.length = torq::jmax ((torq::int64) 1, clippedEnd - absStart);
                    if (n.start >= 0 && n.start < newPatLen)
                        shiftedNotes.push_back (n);
                }
                if (src.clip.loopLength <= 0)
                    break;
            }

            std::vector<ControllerLane> shiftedLanes;
            for (const auto& lane : ch.lanes)
            {
                ControllerLane copy;
                copy.controller = lane.controller;
                for (torq::int64 passStart = (src.clip.offset / period) * period; passStart < clipVisibleEnd; passStart += period)
                {
                    for (const auto& pt : lane.envelope.points)
                    {
                        const auto absFrame = passStart + pt.frame;
                        if (absFrame < src.clip.offset || absFrame > clipVisibleEnd)
                            continue;
                        const auto f = (absFrame - src.clip.offset) + relShift;
                        if (f >= 0 && f <= newPatLen)
                            copy.envelope.add (f, pt.value);
                    }
                    if (src.clip.loopLength <= 0)
                        break;
                }
                if (! copy.envelope.points.empty())
                    shiftedLanes.push_back (std::move (copy));
            }

            mergePatternChannelNotes (s, newPatId, ch.trackId, shiftedNotes, shiftedLanes);
            if (auto* pat = s.findPattern (newPatId))
                if (auto* dstCh = pat->findChannel (ch.trackId))
                    dstCh->channel = ch.channel;
        }

        removeNoteClip (s, src.clip.id);
    }

    const auto placedClipId = placePattern (s, newPatId, targetTrackIndex, earliest, 1);
    if (const auto where = s.findNoteClip (placedClipId); where.has_value())
    {
        auto& placed = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
        placed.length = torq::jmin (span, newPatLen);
    }

    return { newPatId, placedClipId };
}
}

//==============================================================================
namespace SessionSnap
{
namespace
{
    std::optional<torq::int64> nearest (const SessionState& s, torq::int64 frame, torq::int64 tolerance, const Targets& targets)
    {
        std::optional<torq::int64> best;
        auto bestDistance = tolerance;

        const auto consider = [&] (torq::int64 target)
        {
            const auto distance = std::abs (target - frame);

            if (distance <= bestDistance && (! best.has_value() || distance < std::abs (*best - frame)))
            {
                best = target;
                bestDistance = distance;
            }
        };

        consider (0);

        for (auto f : targets.extra)
            consider (f);

        for (auto& t : s.tracks)
        {
            for (auto& c : t.clips)
            {
                if (c.id != targets.ignoreClip
                    && std::find (targets.ignoreClips.begin(), targets.ignoreClips.end(), c.id) == targets.ignoreClips.end())
                {
                    consider (c.position);
                    consider (c.getEnd());
                }
            }
        }

        for (size_t i = 0; i < s.markers.size(); ++i)
        {
            if ((int) i != targets.ignoreMarker)
            {
                consider (s.markers[i].start);
                consider (s.markers[i].getEnd());
            }
        }

        std::optional<torq::int64> gridLine;

        if (targets.beatGrid.has_value())
        {
            // The grid lines either side of the frame.
            const auto [below, above] = s.tempoMap().linesAround (frame, *targets.beatGrid);

            for (auto line : { below, above })
                if (line >= 0)
                {
                    consider (line);

                    if (! gridLine.has_value() || std::abs (line - frame) < std::abs (*gridLine - frame))
                        gridLine = line;
                }
        }
        else if (targets.gridStep > 0)
        {
            gridLine = torq::jmax ((torq::int64) 0, (torq::int64) std::llround ((double) frame / (double) targets.gridStep) * targets.gridStep);
            consider (*gridLine);
        }

        if (! best.has_value() && targets.toGrid)
            return gridLine;

        return best;
    }
}

torq::int64 snap (const SessionState& s, torq::int64 frame, torq::int64 tolerance, const Targets& targets)
{
    return nearest (s, frame, tolerance, targets).value_or (frame);
}

torq::int64 snapSpan (const SessionState& s, torq::Range<torq::int64> span, torq::int64 tolerance, const Targets& targets)
{
    const auto start = nearest (s, span.getStart(), tolerance, targets);
    const auto end = nearest (s, span.getEnd(), tolerance, targets);

    if (start.has_value() && (! end.has_value() || std::abs (*start - span.getStart()) <= std::abs (*end - span.getEnd())))
        return *start - span.getStart();

    return end.has_value() ? *end - span.getEnd() : 0;
}
}

//==============================================================================
Session::Session()
{
    reset (SessionState::newEmpty (48000.0), {});
}

Session::State Session::getState() const
{
    const torq::SpinLock::ScopedLockType sl (lock);
    return current;
}

void Session::setCurrent (const State& state)
{
    // The rate is set before the state, so a reader that sees the new state sees its rate too.
    sampleRate = state->sampleRate;
    State previous;

    {
        const torq::SpinLock::ScopedLockType sl (lock);
        previous = std::exchange (current, state);
    }

    ++version;

    // Never let the last reference to a state (and its clips' audio) drop while the audio
    // thread may hold it.
    if (previous != nullptr && std::find (pendingRelease.begin(), pendingRelease.end(), previous) == pendingRelease.end())
        pendingRelease.push_back (std::move (previous));

    sendChangeMessage();
}

void Session::reset (SessionState initial, const torq::File& f)
{
    for (auto& e : history)
        if (std::find (pendingRelease.begin(), pendingRelease.end(), e.state) == pendingRelease.end())
            pendingRelease.push_back (e.state);

    history.clear();
    initial.tidyMaster();
    ClipEffects::dropStale (initial);
    history.push_back ({ std::make_shared<const SessionState> (std::move (initial)), {} });
    position = savedPosition = 0;
    effectsChanged = viewChanged = false;
    trackEffectsEdits.clear();
    ++globalEffectsEdits;
    file = f;
    setCurrent (history.back().state);
}

void Session::apply (SessionState next, const torq::String& description, bool merge)
{
    // Automation modes are set apart from the steps (setAutomationMode): each track keeps its own.
    if (const auto now = getState())
        for (auto& t : next.tracks)
            if (const auto* there = now->findTrack (t.id))
                t.automationMode = there->automationMode;

    next.tidyMaster();

    // A clip whose audio or effects changed lets go of its old render (ClipEffects::Renderer makes another).
    ClipEffects::dropStale (next);
    auto state = std::make_shared<const SessionState> (std::move (next));
    history.erase (history.begin() + position + 1, history.end());

    if (savedPosition > position)
        savedPosition = -1;   // the saved state was undone and is now gone

    if (merge && position > 0 && history.back().description == description && savedPosition != position)
    {
        history.back().state = state;
    }
    else
    {
        history.push_back ({ state, description });
        ++position;
    }

    setCurrent (state);
}

torq::String Session::getUndoDescription() const
{
    return canUndo() ? history[(size_t) position].description : torq::String();
}

torq::String Session::getRedoDescription() const
{
    return canRedo() ? history[(size_t) position + 1].description : torq::String();
}

Session::State Session::withViewOf (State s, const SessionState& now) const
{
    const auto modeOf = [&now] (const SessionTrack& t)
    {
        const auto* there = now.findTrack (t.id);
        return there != nullptr ? there->automationMode : t.automationMode;
    };
    const auto sameModes = std::all_of (s->tracks.begin(), s->tracks.end(), [&] (auto& t) { return modeOf (t) == t.automationMode; });

    if (s->loop == now.loop && s->barsAndBeats == now.barsAndBeats && sameModes)
        return s;

    auto copy = *s;
    copy.loop = now.loop;
    copy.barsAndBeats = now.barsAndBeats;

    for (auto& t : copy.tracks)
        t.automationMode = modeOf (t);

    return std::make_shared<const SessionState> (std::move (copy));
}

void Session::setAutomationMode (torq::uint32 trackId, AutomationMode mode)
{
    auto next = *getState();
    auto changed = false;

    for (auto& t : next.tracks)
        if (trackId == 0 || t.id == trackId)
            changed = SessionEdits::setAutomationMode (next, t.id, mode) || changed;

    if (changed)
        replaceCurrent (std::move (next));
}

void Session::refresh (SessionState next)
{
    ClipEffects::dropStale (next);
    auto state = std::make_shared<const SessionState> (std::move (next));
    history[(size_t) position].state = state;
    setCurrent (state);
}

torq::uint32 Session::ensureMaster()
{
    if (const auto* master = getState()->findMaster())
        return master->id;

    // The same master in every step, so undo and redo keep it: an id no step has used.
    torq::uint32 id = 0;

    for (auto& e : history)
        id = torq::jmax (id, e.state->nextId);

    for (auto& e : history)
    {
        auto withMaster = *e.state;
        withMaster.nextId = id;
        withMaster.addMaster();
        withMaster.nextId = id + 1;

        if (std::find (pendingRelease.begin(), pendingRelease.end(), e.state) == pendingRelease.end())
            pendingRelease.push_back (e.state);

        e.state = std::make_shared<const SessionState> (std::move (withMaster));
    }

    setCurrent (history[(size_t) position].state);
    return id;
}

void Session::replaceCurrent (SessionState next)
{
    // In place of the step's state, not as a step of its own.
    auto state = std::make_shared<const SessionState> (std::move (next));
    history[(size_t) position].state = state;
    viewChanged = true;
    setCurrent (state);
}

void Session::setLoop (torq::Range<torq::int64> loop)
{
    const auto now = getState();
    loop = loop.getStart() < 0 || loop.isEmpty() ? torq::Range<torq::int64>() : loop;

    if (now->loop != loop)
    {
        auto next = *now;
        next.loop = loop;
        replaceCurrent (std::move (next));
    }
}

void Session::setBarsAndBeats (bool on)
{
    const auto now = getState();

    if (now->barsAndBeats != on)
    {
        auto next = *now;
        next.barsAndBeats = on;
        replaceCurrent (std::move (next));
    }
}

void Session::undo()
{
    if (canUndo())
    {
        const auto now = getState();
        auto& step = history[(size_t) --position].state;
        step = withViewOf (step, *now);
        setCurrent (step);
    }
}

void Session::redo()
{
    if (canRedo())
    {
        const auto now = getState();
        auto& step = history[(size_t) ++position].state;
        step = withViewOf (step, *now);
        setCurrent (step);
    }
}

torq::StringArray Session::getHistory() const
{
    torq::StringArray steps;

    for (auto& entry : history)
        steps.add (entry.description);

    return steps;
}

void Session::goTo (int step)
{
    if (torq::isPositiveAndBelow (step, (int) history.size()) && step != position)
    {
        const auto now = getState();
        position = step;
        auto& target = history[(size_t) position].state;
        target = withViewOf (target, *now);
        setCurrent (target);
    }
}

void Session::markEffectsChanged (torq::uint32 trackId)
{
    ++effectsEdits;
    if (trackId != 0)
        ++trackEffectsEdits[trackId];
    else
        ++globalEffectsEdits;
    effectsChanged = true;
    sendChangeMessage();
}

void Session::markEffectsEdited (torq::uint32 trackId)
{
    ++effectsEdits;
    if (trackId != 0)
        ++trackEffectsEdits[trackId];
    else
        ++globalEffectsEdits;

    if (! std::exchange (effectsChanged, true))
        sendChangeMessage();
}

torq::uint32 Session::getTrackEffectsEdits (torq::uint32 trackId) const noexcept
{
    if (trackId == 0)
        return effectsEdits;

    const auto it = trackEffectsEdits.find (trackId);
    return globalEffectsEdits + (it != trackEffectsEdits.end() ? it->second : 0u);
}

void Session::markSaved (const torq::File& savedAs)
{
    savedPosition = position;
    effectsChanged = viewChanged = false;
    file = savedAs;
    sendChangeMessage();
}

void Session::markUnsaved()
{
    savedPosition = -1;
    sendChangeMessage();
}

void Session::releaseUnusedStates()
{
    pendingRelease.erase (std::remove_if (pendingRelease.begin(), pendingRelease.end(),
                                          [] (const State& s) { return s == nullptr || s.use_count() == 1; }),
                          pendingRelease.end());
}

//==============================================================================
namespace SessionFile
{
void writeEnvelopes (const SessionTrack& t, torq::XmlElement& into)
{
    const auto writeEnvelope = [&into] (const Envelope& envelope) -> torq::XmlElement*
    {
        if (envelope.isEmpty())
            return nullptr;

        auto* envelopeXml = into.createNewChildElement ("ENVELOPE");

        for (auto& point : envelope.points)
        {
            auto* pointXml = envelopeXml->createNewChildElement ("POINT");
            pointXml->setAttribute ("frame", torq::String (point.frame));
            pointXml->setAttribute ("value", point.value);
        }

        return envelopeXml;
    };

    if (auto* xml = writeEnvelope (t.volumeEnvelope))
        xml->setAttribute ("parameter", "volume");

    if (auto* xml = writeEnvelope (t.panEnvelope))
        xml->setAttribute ("parameter", "pan");

    for (size_t e = 0; e < t.surroundEnvelopes.size(); ++e)
        if (auto* xml = writeEnvelope (t.surroundEnvelopes[e]))
            xml->setAttribute ("parameter", torq::StringArray { "surroundX", "surroundY", "surroundWidth", "lfe", "surroundZ", "surroundSize" }[(int) e]);

    for (auto& e : t.effectEnvelopes)
    {
        if (auto* xml = writeEnvelope (e.envelope))
        {
            xml->setAttribute ("parameter", "effect");
            xml->setAttribute ("slot", (int) e.slotId);
            xml->setAttribute ("id", e.parameterId);
        }
    }
}

void readEnvelopes (SessionState& state, torq::uint32 trackId, const torq::XmlElement& from, double frameScale)
{
    // Torqwave Synth's slots saved before its menus grew (nine oscillators, then LFOs 3 and 4): a lane on a
    // modulation slot's Source or Destination there holds values over the menu as it was, put back on the same
    // choices in the longer one.
    std::map<torq::uint32, int> synthMenus;

    if (auto* effects = from.getChildByName ("EFFECTS"))
        for (auto* slot : effects->getChildWithTagNameIterator ("SLOT"))
            if (auto* stateXml = slot->getChildByName ("STATE"))
                if (const auto destinations = WaveSynth::destinationsWhenSaved (stateXml->getAllSubText()); destinations > 0 && destinations < WaveSynth::numDestinations)
                    synthMenus[(torq::uint32) slot->getIntAttribute ("id")] = destinations;

    for (auto* envelopeXml : from.getChildWithTagNameIterator ("ENVELOPE"))
    {
        const auto name = envelopeXml->getStringAttribute ("parameter");
        AutomationTarget target;

        if (name == "volume")
            target = AutomationParameter::volume;
        else if (name == "pan")
            target = AutomationParameter::pan;
        else if (const auto e = torq::StringArray { "surroundX", "surroundY", "surroundWidth", "lfe", "surroundZ", "surroundSize" }.indexOf (name); e >= 0)
            target = surroundParameters[(size_t) e];
        else if (name == "effect")
            target = AutomationTarget::effect ((torq::uint32) envelopeXml->getIntAttribute ("slot"), envelopeXml->getStringAttribute ("id"));
        else
            continue;

        Envelope envelope;

        for (auto* pointXml : envelopeXml->getChildWithTagNameIterator ("POINT"))
        {
            auto frame = pointXml->getStringAttribute ("frame").getLargeIntValue();

            if (! torq::exactlyEqual (frameScale, 1.0))
                frame = (torq::int64) std::llround ((double) frame * frameScale);

            envelope.points.push_back ({ frame, (float) pointXml->getDoubleAttribute ("value") });
        }

        if (target.parameter == AutomationParameter::effect && synthMenus.count (target.slotId) > 0)
            for (auto& point : envelope.points)
                point.value = WaveSynth::slotChoiceFrom (target.parameterId, point.value, synthMenus.at (target.slotId));

        SessionEdits::setEnvelope (state, trackId, target, std::move (envelope));
    }
}

torq::String save (const SessionState& state, const torq::File& target,
                   const std::function<std::unique_ptr<torq::XmlElement> (torq::uint32 trackId)>& trackEffects)
{
    // A sampler among the tracks' instruments names its samples relative to the session's folder too.
    const Sampler::SavingInto saving (target.getParentDirectory());

    torq::XmlElement root ("TORQWAVE_SESSION");
    root.setAttribute ("version", 1);
    root.setAttribute ("sampleRate", state.sampleRate);
    root.setAttribute ("tempo", state.tempo);
    root.setAttribute ("beatsPerBar", state.beatsPerBar);

    if (state.surround)
        root.setAttribute ("surround", true);

    if (state.surround && state.sevenOne)
        root.setAttribute ("sevenOne", true);

    if (state.spatial)
    {
        root.setAttribute ("spatial", true);
        root.setAttribute ("spatialMonitor", spatialMonitorModeName (state.spatialMonitor));
    }

    if (state.layerClips)
        root.setAttribute ("layerClips", true);

    if (! state.loop.isEmpty())
    {
        root.setAttribute ("loopStart", torq::String (state.loop.getStart()));
        root.setAttribute ("loopEnd", torq::String (state.loop.getEnd()));
    }

    if (state.barsAndBeats)
        root.setAttribute ("barsAndBeats", true);

    if (state.musicalKey.isNotEmpty())
        root.setAttribute ("key", state.musicalKey);

    // Sends name their bus by its place in the file, since ids are given out afresh on loading.
    std::map<torq::uint32, int> indexOf;

    for (size_t i = 0; i < state.tracks.size(); ++i)
        indexOf[state.tracks[i].id] = (int) i;

    for (auto& t : state.tracks)
    {
        auto* track = root.createNewChildElement ("TRACK");
        track->setAttribute ("name", t.name);

        if (t.isBus)
            track->setAttribute ("bus", true);

        if (t.isMaster)
            track->setAttribute ("master", true);

        if (t.isFolder)
            track->setAttribute ("folder", true);

        if (t.isVca)
            track->setAttribute ("vca", true);

        if (t.isPattern)
            track->setAttribute ("pattern", true);

        if (t.automationMode != AutomationMode::read)
            track->setAttribute ("automation", automationModeName (t.automationMode));

        if (! t.isBus && ! t.isControl() && ! t.isPattern)
        {
            track->setAttribute ("instrument", t.isInstrument);
            track->setAttribute ("musical", t.musical);
        }

        if (t.isFolder && t.collapsed)
            track->setAttribute ("collapsed", true);

        if (t.isPattern)
        {
            track->setAttribute ("collapsed", t.collapsed);
            if (t.patternBusId != 0 && indexOf.count (t.patternBusId) > 0)
                track->setAttribute ("patternBus", indexOf[t.patternBusId]);
        }

        if (t.rackOnly)
            track->setAttribute ("rackOnly", true);

        if (t.folderId != 0 && indexOf.count (t.folderId) > 0)
            track->setAttribute ("inFolder", indexOf[t.folderId]);

        if (t.vcaId != 0 && indexOf.count (t.vcaId) > 0)
            track->setAttribute ("inVca", indexOf[t.vcaId]);

        if (t.drumGrid)
            track->setAttribute ("drumGrid", true);

        if (t.playsMidiOut())
        {
            track->setAttribute ("midiOut", t.midiOutPort);
            track->setAttribute ("midiOutName", t.midiOutName);

            if (t.midiOutChannel > 0)
                track->setAttribute ("midiOutChannel", t.midiOutChannel);

            if (! torq::exactlyEqual (t.midiOutOffsetMs, 0.0))
                track->setAttribute ("midiOutOffset", t.midiOutOffsetMs);
        }

        if (t.midiFromTrackId != 0 && indexOf.count (t.midiFromTrackId) > 0)
            track->setAttribute ("midiFrom", indexOf[t.midiFromTrackId]);

        if (! t.drumMap.empty())
        {
            DrumSound::write (t.drumMap, *track->createNewChildElement ("DRUMMAP"));
        }

        if (t.outputBusId != 0 && indexOf.count (t.outputBusId) > 0)
            track->setAttribute ("output", indexOf[t.outputBusId]);
        else if (t.deviceOutput >= 0)
            track->setAttribute ("deviceOutput", t.deviceOutput);

        if (t.fiveOne)
            track->setAttribute ("fiveOne", true);

        if (t.sevenOne)
            track->setAttribute ("sevenOne", true);

        if (! t.isControl() && ! t.surroundPan.isDefault())
        {
            track->setAttribute ("surroundX", t.surroundPan.x);
            track->setAttribute ("surroundY", t.surroundPan.y);
            track->setAttribute ("surroundWidth", t.surroundPan.width);

            if (t.surroundPan.lfeDb > SurroundPan::lfeOff)
                track->setAttribute ("lfeDb", t.surroundPan.lfeDb);

            if (! torq::exactlyEqual (t.surroundPan.z, 0.0f))
                track->setAttribute ("surroundZ", t.surroundPan.z);

            if (! torq::exactlyEqual (t.surroundPan.size, 0.0f))
                track->setAttribute ("surroundSize", t.surroundPan.size);
        }

        if (! t.isMaster && ! t.isControl())
        {
            if (t.spatialRole != SpatialRole::bed)
                track->setAttribute ("spatialRole", spatialRoleName (t.spatialRole));

            if (t.binauralMode != BinauralMode::mid)
                track->setAttribute ("binauralMode", binauralModeName (t.binauralMode));

            if (! t.spatialObjectStereo)
                track->setAttribute ("spatialObjectStereo", false);
        }

        if (t.ducking.isOn() && indexOf.count (t.ducking.keyTrackId) > 0)
        {
            auto* duck = track->createNewChildElement ("DUCKING");
            duck->setAttribute ("key", indexOf[t.ducking.keyTrackId]);
            duck->setAttribute ("amountDb", t.ducking.amountDb);
            duck->setAttribute ("thresholdDb", t.ducking.thresholdDb);
            duck->setAttribute ("attackMs", t.ducking.attackMs);
            duck->setAttribute ("releaseMs", t.ducking.releaseMs);
        }

        for (auto& chain : t.sidechains)
        {
            if (indexOf.count (chain.keyTrackId) > 0)
            {
                auto* side = track->createNewChildElement ("SIDECHAIN");
                side->setAttribute ("slot", (int) chain.slotId);
                side->setAttribute ("key", indexOf[chain.keyTrackId]);
            }
        }

        for (auto& mod : t.modulators)
            track->addChildElement (mod.toXml().release());

        for (auto& send : t.sends)
        {
            if (indexOf.count (send.busId) == 0)
                continue;

            auto* sendXml = track->createNewChildElement ("SEND");
            sendXml->setAttribute ("bus", indexOf[send.busId]);
            sendXml->setAttribute ("gainDb", send.gainDb);
            sendXml->setAttribute ("preFader", send.preFader);
        }
        track->setAttribute ("gainDb", t.gainDb);
        track->setAttribute ("pan", t.pan);
        track->setAttribute ("mute", t.mute);
        track->setAttribute ("solo", t.solo);

        if (t.soloSafe)
            track->setAttribute ("soloSafe", true);

        if (t.invertPolarity)
            track->setAttribute ("invert", true);

        if (t.group != 0)
            track->setAttribute ("group", t.group);

        if (t.colour >= 0)
            track->setAttribute ("colour", t.colour);

        if (t.hidden)
            track->setAttribute ("hidden", true);

        if (t.note.isNotEmpty())
            track->setAttribute ("note", t.note);

        if (! t.input.isDefault())
        {
            track->setAttribute ("inputFirst", t.input.first);
            track->setAttribute ("inputChannels", t.input.channels);
        }

        SessionFile::writeEnvelopes (t, *track);

        if (trackEffects != nullptr)
            if (auto effects = trackEffects (t.id))
                track->addChildElement (effects.release());

        if (t.isFrozen())
        {
            auto* frozen = track->createNewChildElement ("FROZEN");
            frozen->setAttribute ("file", t.frozenFile.getRelativePathFrom (target.getParentDirectory()));
            frozen->setAttribute ("absolute", t.frozenFile.getFullPathName());
        }

        for (auto& c : t.clips)
        {
            auto* clip = track->createNewChildElement ("CLIP");
            clip->setAttribute ("name", c.name);
            clip->setAttribute ("file", c.source.getRelativePathFrom (target.getParentDirectory()));
            clip->setAttribute ("absolute", c.source.getFullPathName());
            clip->setAttribute ("position", torq::String (c.position));
            clip->setAttribute ("offset", torq::String (c.offset));
            clip->setAttribute ("length", torq::String (c.length));
            clip->setAttribute ("gainDb", c.gainDb);
            clip->setAttribute ("fadeIn", torq::String (c.fadeIn));
            clip->setAttribute ("fadeOut", torq::String (c.fadeOut));

            if (c.fadeInShape != FadeShape::sCurve)
                clip->setAttribute ("fadeInShape", FadeShapes::id (c.fadeInShape));

            if (c.fadeOutShape != FadeShape::sCurve)
                clip->setAttribute ("fadeOutShape", FadeShapes::id (c.fadeOutShape));

            if (c.locked)
                clip->setAttribute ("locked", true);

            if (c.muted)
                clip->setAttribute ("muted", true);

            if (c.colour >= 0)
                clip->setAttribute ("colour", c.colour);

            if (c.groupId != 0)
                clip->setAttribute ("group", (int) c.groupId);

            if (c.note.isNotEmpty())
                clip->setAttribute ("note", c.note);

            // Following the tempo: its own tempo and warp markers (the file is the original; the
            // offset and length are of it stretched, which is done again on opening).
            if (c.tempoFollow.follows())
            {
                clip->setAttribute ("tempo", torq::String (c.tempoFollow.bpm, 6));

                for (auto& w : c.tempoFollow.warps)
                {
                    auto* warpXml = clip->createNewChildElement ("WARP");
                    warpXml->setAttribute ("frame", torq::String (w.frame));
                    warpXml->setAttribute ("beat", torq::String (w.beat, 9));
                }
            }

            if (! c.gainEnvelope.isEmpty())
            {
                auto* gainXml = clip->createNewChildElement ("GAIN");

                for (auto& point : c.gainEnvelope.points)
                {
                    auto* pointXml = gainXml->createNewChildElement ("POINT");
                    pointXml->setAttribute ("frame", torq::String (point.frame));
                    pointXml->setAttribute ("value", point.value);
                }
            }

            // Its effects: the pitch shift and the chain (the render is made again on opening).
            if (c.effects.isOn())
            {
                auto* effectsXml = clip->createNewChildElement ("CLIPEFFECTS");

                if (! torq::exactlyEqual (c.effects.semitones, 0.0))
                    effectsXml->setAttribute ("semitones", torq::String (c.effects.semitones, 6));

                if (auto rack = torq::parseXML (c.effects.chain))
                    effectsXml->addChildElement (rack.release());
            }

            if (! c.takes.empty())
            {
                clip->setAttribute ("activeTake", c.activeTake);

                for (auto& take : c.takes)
                {
                    auto* takeXml = clip->createNewChildElement ("TAKE");
                    takeXml->setAttribute ("file", take.source.getRelativePathFrom (target.getParentDirectory()));
                    takeXml->setAttribute ("absolute", take.source.getFullPathName());
                    takeXml->setAttribute ("shift", torq::String (take.shift));
                }

                if (c.compFade >= 0)
                    clip->setAttribute ("compFade", torq::String (c.compFade));

                for (auto& seg : c.comp)
                {
                    auto* segXml = clip->createNewChildElement ("COMP");
                    segXml->setAttribute ("from", torq::String (seg.from));
                    segXml->setAttribute ("take", seg.take);
                }
            }
        }

        for (auto& c : t.noteClips)
        {
            auto* clip = track->createNewChildElement ("NOTECLIP");
            clip->setAttribute ("name", c.name);
            clip->setAttribute ("position", torq::String (c.position));

            if (c.offset > 0)
                clip->setAttribute ("offset", torq::String (c.offset));

            clip->setAttribute ("length", torq::String (c.length));

            if (c.loopLength > 0)
                clip->setAttribute ("loop", torq::String (c.loopLength));

            if (c.muted)
                clip->setAttribute ("muted", true);

            if (c.channel != 1)
                clip->setAttribute ("channel", c.channel);

            if (c.colour >= 0)
                clip->setAttribute ("colour", c.colour);

            if (c.patternId != 0)
            {
                for (size_t pi = 0; pi < state.patterns.size(); ++pi)
                    if (state.patterns[pi].id == c.patternId)
                    {
                        clip->setAttribute ("pattern", (int) pi);
                        break;
                    }
            }

            for (auto& n : c.notes)
            {
                auto* note = clip->createNewChildElement ("NOTE");
                note->setAttribute ("pitch", n.pitch);
                note->setAttribute ("start", torq::String (n.start));
                note->setAttribute ("length", torq::String (n.length));
                note->setAttribute ("velocity", n.velocity);

                if (n.probability < 1.0f)
                    note->setAttribute ("probability", n.probability);

                if (n.ratchets > 1)
                    note->setAttribute ("ratchets", n.ratchets);

                if (n.microTiming != 0)
                    note->setAttribute ("microTiming", n.microTiming);
            }

            for (auto& lane : c.lanes)
            {
                auto* laneXml = clip->createNewChildElement ("LANE");
                laneXml->setAttribute ("controller", lane.controller);

                for (auto& point : lane.envelope.points)
                {
                    auto* pointXml = laneXml->createNewChildElement ("POINT");
                    pointXml->setAttribute ("frame", torq::String (point.frame));
                    pointXml->setAttribute ("value", point.value);
                }
            }
        }
    }

    for (auto& c : state.tempoChanges)
    {
        auto* change = root.createNewChildElement ("TEMPO");
        change->setAttribute ("bar", torq::String (c.bar));
        change->setAttribute ("tempo", c.tempo);
        change->setAttribute ("beatsPerBar", c.beatsPerBar);
    }

    if (state.notes.isNotEmpty())
        root.createNewChildElement ("NOTES")->addTextElement (state.notes);

    if (state.video != torq::File())
    {
        auto* video = root.createNewChildElement ("VIDEO");
        video->setAttribute ("file", state.video.getRelativePathFrom (target.getParentDirectory()));
        video->setAttribute ("absolute", state.video.getFullPathName());
        video->setAttribute ("start", state.videoStart);
    }

    if (state.timecode.isSet())
    {
        auto* timecode = root.createNewChildElement ("TIMECODE");
        timecode->setAttribute ("rate", TimeFormat::key (state.timecode.rate));
        timecode->setAttribute ("start", TimeFormat::countedText (state.timecode.start, state.timecode.rate));
    }

    for (auto& m : state.markers)
    {
        auto* marker = root.createNewChildElement ("MARKER");
        marker->setAttribute ("name", m.name);
        marker->setAttribute ("start", torq::String (m.start));

        if (m.isRegion())
            marker->setAttribute ("length", torq::String (m.length));

        if (m.colour >= 0)
            marker->setAttribute ("colour", m.colour);
    }

    // Sections, and the chain by their places in this list (ids are given out afresh on loading).
    for (auto& sec : state.sections)
    {
        auto* section = root.createNewChildElement ("SECTION");
        section->setAttribute ("name", sec.name);
        section->setAttribute ("start", torq::String (sec.start));
        section->setAttribute ("length", torq::String (sec.length));

        if (sec.colour >= 0)
            section->setAttribute ("colour", sec.colour);
    }

    torq::StringArray chain;

    for (auto id : state.arrangement)
        for (size_t i = 0; i < state.sections.size(); ++i)
            if (state.sections[i].id == id)
                chain.add (torq::String ((int) i));

    for (auto& b : state.midiBindings)
    {
        if (b.target.isTrack() && indexOf.count (b.target.trackId) == 0)
            continue;

        auto* learned = root.createNewChildElement ("MIDILEARN");
        learned->setAttribute ("channel", b.channel);
        learned->setAttribute ("controller", b.controller);
        learned->setAttribute ("target", MidiBinding::kindName (b.target.kind));

        if (b.target.isTrack())
            learned->setAttribute ("track", indexOf[b.target.trackId]);
    }

    // Mixer scenes: each strip and send names its track or bus by its place, as sends do.
    for (auto& scene : state.scenes)
    {
        auto* sceneXml = root.createNewChildElement ("SCENE");
        sceneXml->setAttribute ("name", scene.name);

        for (auto& strip : scene.strips)
        {
            if (indexOf.count (strip.trackId) == 0)
                continue;

            auto* stripXml = sceneXml->createNewChildElement ("STRIP");
            stripXml->setAttribute ("track", indexOf[strip.trackId]);
            stripXml->setAttribute ("gainDb", strip.gainDb);
            stripXml->setAttribute ("pan", strip.pan);

            if (strip.mute)
                stripXml->setAttribute ("mute", true);

            if (strip.solo)
                stripXml->setAttribute ("solo", true);

            if (strip.invertPolarity)
                stripXml->setAttribute ("invert", true);

            if (! strip.surroundPan.isDefault())
            {
                stripXml->setAttribute ("surroundX", strip.surroundPan.x);
                stripXml->setAttribute ("surroundY", strip.surroundPan.y);
                stripXml->setAttribute ("surroundWidth", strip.surroundPan.width);
                stripXml->setAttribute ("lfeDb", strip.surroundPan.lfeDb);

                if (! torq::exactlyEqual (strip.surroundPan.z, 0.0f))
                    stripXml->setAttribute ("surroundZ", strip.surroundPan.z);

                if (! torq::exactlyEqual (strip.surroundPan.size, 0.0f))
                    stripXml->setAttribute ("surroundSize", strip.surroundPan.size);
            }

            for (auto& send : strip.sends)
            {
                if (indexOf.count (send.busId) == 0)
                    continue;

                auto* sendXml = stripXml->createNewChildElement ("SEND");
                sendXml->setAttribute ("bus", indexOf[send.busId]);
                sendXml->setAttribute ("gainDb", send.gainDb);
                sendXml->setAttribute ("preFader", send.preFader);
            }
        }
    }

    if (! chain.isEmpty())
    {
        auto* arrangement = root.createNewChildElement ("ARRANGEMENT");
        arrangement->setAttribute ("sections", chain.joinIntoString (","));

        if (state.playArrangement)
            arrangement->setAttribute ("play", true);
    }

    for (auto& pat : state.patterns)
    {
        auto* patXml = root.createNewChildElement ("PATTERN");
        patXml->setAttribute ("name", pat.name);
        patXml->setAttribute ("bars", pat.bars);
        patXml->setAttribute ("stepsPerBar", pat.stepsPerBar);
        patXml->setAttribute ("swing", pat.swing);

        if (pat.colour >= 0)
            patXml->setAttribute ("colour", pat.colour);

        for (auto& ch : pat.channels)
        {
            if (indexOf.count (ch.trackId) == 0)
                continue;

            auto* chXml = patXml->createNewChildElement ("CHANNEL");
            chXml->setAttribute ("track", indexOf[ch.trackId]);

            if (ch.channel != 1)
                chXml->setAttribute ("channel", ch.channel);

            if (ch.muted)
                chXml->setAttribute ("muted", true);

            for (auto& n : ch.notes)
            {
                auto* note = chXml->createNewChildElement ("NOTE");
                note->setAttribute ("pitch", n.pitch);
                note->setAttribute ("start", torq::String (n.start));
                note->setAttribute ("length", torq::String (n.length));
                note->setAttribute ("velocity", n.velocity);

                if (n.probability < 1.0f)
                    note->setAttribute ("probability", n.probability);

                if (n.ratchets > 1)
                    note->setAttribute ("ratchets", n.ratchets);

                if (n.microTiming != 0)
                    note->setAttribute ("microTiming", n.microTiming);
            }

            for (auto& lane : ch.lanes)
            {
                auto* laneXml = chXml->createNewChildElement ("LANE");
                laneXml->setAttribute ("controller", lane.controller);

                for (auto& point : lane.envelope.points)
                {
                    auto* pointXml = laneXml->createNewChildElement ("POINT");
                    pointXml->setAttribute ("frame", torq::String (point.frame));
                    pointXml->setAttribute ("value", point.value);
                }
            }
        }
    }

    torq::TemporaryFile temp (target);

    if (! root.writeTo (temp.getFile()))
        return "Could not write " + temp.getFile().getFullPathName();

    if (! temp.overwriteTargetFileWithTemporary())
        return "Could not replace " + target.getFullPathName();

    return {};
}

Loaded load (const torq::File& file, torq::AudioFormatManager& formats)
{
    Loaded result;
    const auto root = torq::XmlDocument::parse (file);

    if (root == nullptr || ! PreviousName::hasTag (*root, "TORQWAVE_SESSION"))
    {
        result.error = file.getFileName() + " is not a Torqwave session.";
        return result;
    }

    // Where its samplers look first for samples named relative to it.
    Sampler::setSessionFolder (file.getParentDirectory());

    auto& state = result.state;
    state.sampleRate = root->getDoubleAttribute ("sampleRate", 48000.0);
    state.tempo = torq::jlimit (20.0, 400.0, root->getDoubleAttribute ("tempo", 120.0));
    state.beatsPerBar = torq::jlimit (1, 16, root->getIntAttribute ("beatsPerBar", 4));
    state.surround = root->getBoolAttribute ("surround");
    state.sevenOne = state.surround && root->getBoolAttribute ("sevenOne");
    state.spatial = root->getBoolAttribute ("spatial");
    if (state.spatial)
    {
        state.surround = false;
        state.sevenOne = false;
        if (const auto m = spatialMonitorModeNamed (root->getStringAttribute ("spatialMonitor", "Binaural")))
            state.spatialMonitor = *m;
    }
    state.layerClips = root->getBoolAttribute ("layerClips");
    state.barsAndBeats = root->getBoolAttribute ("barsAndBeats");

    if (const auto key = NoteTools::parseKey (root->getStringAttribute ("key")))
        state.musicalKey = key->name();

    if (const auto loopStart = root->getStringAttribute ("loopStart").getLargeIntValue(), loopEnd = root->getStringAttribute ("loopEnd").getLargeIntValue();
        loopStart >= 0 && loopEnd > loopStart)
        state.loop = { loopStart, loopEnd };
    std::map<torq::String, AudioDocument::Snapshot> audio;   // by full path: each file read once
    std::map<int, torq::uint32> groups;                      // a clip group's saved id, and its id now
    std::vector<std::pair<size_t, bool>> undecided;          // tracks saved before tracks had kinds: index, and whether an instrument heads the chain

    // Before kinds, an instrument sat first in any track's chain: that marks an instrument track.
    const auto hasInstrumentPlugin = [] (const torq::XmlElement& trackXml)
    {
        if (auto* effects = trackXml.getChildByName ("EFFECTS"))
            for (auto* slot : effects->getChildWithTagNameIterator ("SLOT"))
                if (auto* plugin = slot->getChildByName ("PLUGIN"); plugin != nullptr && plugin->getBoolAttribute ("isInstrument"))
                    return true;

        return false;
    };

    // The relative path first, so a session moved with its audio still finds it.
    const auto locate = [&] (const torq::XmlElement& xml)
    {
        auto source = file.getParentDirectory().getChildFile (xml.getStringAttribute ("file"));

        if (! source.existsAsFile())
            source = torq::File (xml.getStringAttribute ("absolute"));

        const auto key = source.getFullPathName();

        if (audio.find (key) == audio.end())
        {
            auto loaded = AudioFileIO::load (source, formats);

            if (loaded.snapshot != nullptr && loaded.error.isEmpty() && ! torq::exactlyEqual (loaded.sampleRate, state.sampleRate))
                loaded.snapshot = SampleRateConverter::convert (*loaded.snapshot, loaded.sampleRate, state.sampleRate);

            audio[key] = loaded.error.isEmpty() ? loaded.snapshot : nullptr;

            if (audio[key] == nullptr)
                result.missing.addIfNotAlreadyThere (source.getFullPathName());
        }

        return std::pair { source, audio[key] };
    };

    for (auto* trackXml : root->getChildWithTagNameIterator ("TRACK"))
    {
        auto& track = trackXml->getBoolAttribute ("master") ? state.addMaster() : trackXml->getBoolAttribute ("bus") ? state.addBus() : trackXml->getBoolAttribute ("folder") ? state.addFolder()
                    : trackXml->getBoolAttribute ("vca") ? state.addVca() : trackXml->getBoolAttribute ("pattern") ? state.addPatternTrack() : state.addTrack();
        track.collapsed = track.isFolder ? trackXml->getBoolAttribute ("collapsed")
                        : (track.isPattern ? trackXml->getBoolAttribute ("collapsed", true) : false);
        track.patternBusId = track.isPattern ? (torq::uint32) trackXml->getIntAttribute ("patternBus", -1) : 0u;
        track.folderId = (torq::uint32) trackXml->getIntAttribute ("inFolder", -1);   // an index until every track is read
        track.vcaId = (torq::uint32) trackXml->getIntAttribute ("inVca", -1);         // likewise

        if (const auto mode = automationModeNamed (trackXml->getStringAttribute ("automation", "Read")); mode && ! track.isFolder && ! track.isPattern)
            track.automationMode = *mode;

        if (! track.isBus && ! track.isControl() && ! track.isPattern)
        {
            track.drumGrid = trackXml->getBoolAttribute ("drumGrid");
            track.midiOutPort = trackXml->getStringAttribute ("midiOut");
            track.midiOutName = trackXml->getStringAttribute ("midiOutName");
            track.midiOutChannel = torq::jlimit (0, 16, trackXml->getIntAttribute ("midiOutChannel"));
            track.midiOutOffsetMs = torq::jlimit (-SessionTrack::maxMidiOutOffsetMs, SessionTrack::maxMidiOutOffsetMs, trackXml->getDoubleAttribute ("midiOutOffset"));
            track.midiFromTrackId = (torq::uint32) trackXml->getIntAttribute ("midiFrom", -1);   // an index until every track is read

            if (auto* map = trackXml->getChildByName ("DRUMMAP"))
                track.drumMap = DrumSound::read (*map);
        }

        track.outputBusId = (torq::uint32) trackXml->getIntAttribute ("output", -1);   // likewise

        if (const auto pair = trackXml->getIntAttribute ("deviceOutput", -1); ! track.isControl() && ! track.isPattern && pair >= 0 && pair < SessionTrack::maxDeviceOutputs - 1)
            track.deviceOutput = pair;

        track.fiveOne = ! track.isBus && ! track.isControl() && ! track.isPattern && trackXml->getBoolAttribute ("fiveOne");
        track.sevenOne = ! track.isBus && ! track.isControl() && ! track.isPattern && ! track.fiveOne && trackXml->getBoolAttribute ("sevenOne");
        track.isInstrument = ! track.isBus && ! track.isControl() && ! track.isPattern && trackXml->getBoolAttribute ("instrument");
        track.rackOnly = track.isInstrument && trackXml->getBoolAttribute ("rackOnly");
        track.musical = track.isPattern || (! track.isBus && ! track.isControl() && trackXml->getBoolAttribute ("musical"));

        if (! track.isBus && ! track.isControl() && ! track.isPattern && ! trackXml->hasAttribute ("instrument"))
            undecided.emplace_back (state.tracks.size() - 1, hasInstrumentPlugin (*trackXml));

        if (! track.isControl())
        {
            SessionEdits::setSurroundPan (state, track.id, { (float) trackXml->getDoubleAttribute ("surroundX", 0.0),
                                                            (float) trackXml->getDoubleAttribute ("surroundY", 1.0),
                                                            (float) trackXml->getDoubleAttribute ("surroundWidth", 1.0),
                                                            (float) trackXml->getDoubleAttribute ("lfeDb", SurroundPan::lfeOff),
                                                            (float) trackXml->getDoubleAttribute ("surroundZ", 0.0),
                                                            (float) trackXml->getDoubleAttribute ("surroundSize", 0.0) });

            if (! track.isMaster)
            {
                if (const auto role = spatialRoleNamed (trackXml->getStringAttribute ("spatialRole", "Bed")))
                    track.spatialRole = *role;
                if (const auto bm = binauralModeNamed (trackXml->getStringAttribute ("binauralMode", "Mid")))
                    track.binauralMode = *bm;
                track.spatialObjectStereo = trackXml->getBoolAttribute ("spatialObjectStereo", true);
            }
        }

        if (const auto* duck = trackXml->getChildByName ("DUCKING"))
        {
            track.ducking.keyTrackId = (torq::uint32) duck->getIntAttribute ("key", -1);   // likewise
            track.ducking.amountDb = (float) duck->getDoubleAttribute ("amountDb", -12.0);
            track.ducking.thresholdDb = (float) duck->getDoubleAttribute ("thresholdDb", -40.0);
            track.ducking.attackMs = (float) duck->getDoubleAttribute ("attackMs", 10.0);
            track.ducking.releaseMs = (float) duck->getDoubleAttribute ("releaseMs", 300.0);
        }
        else
        {
            track.ducking.keyTrackId = (torq::uint32) -1;
        }

        for (auto* side : trackXml->getChildWithTagNameIterator ("SIDECHAIN"))   // keys as indices, likewise
            track.sidechains.push_back ({ (torq::uint32) side->getIntAttribute ("slot"), (torq::uint32) side->getIntAttribute ("key", -1) });

        for (auto* modXml : trackXml->getChildWithTagNameIterator ("MODULATOR"))
            if (auto m = TrackModulator::fromXml (*modXml))
                track.modulators.push_back (std::move (*m));
        track.name = trackXml->getStringAttribute ("name", track.name);

        for (auto* sendXml : trackXml->getChildWithTagNameIterator ("SEND"))
        {
            SessionSend send;
            send.busId = (torq::uint32) sendXml->getIntAttribute ("bus", -1);   // an index until every track is read
            send.gainDb = (float) sendXml->getDoubleAttribute ("gainDb");
            send.preFader = sendXml->getBoolAttribute ("preFader");
            track.sends.push_back (send);
        }
        track.gainDb = (float) trackXml->getDoubleAttribute ("gainDb");
        track.pan = (float) trackXml->getDoubleAttribute ("pan");
        track.mute = trackXml->getBoolAttribute ("mute");
        track.solo = trackXml->getBoolAttribute ("solo");
        track.soloSafe = trackXml->getBoolAttribute ("soloSafe");
        track.invertPolarity = trackXml->getBoolAttribute ("invert");
        track.group = torq::jlimit (0, SessionTrack::maxGroups, trackXml->getIntAttribute ("group"));
        track.colour = torq::jlimit (-1, 7, trackXml->getIntAttribute ("colour", -1));
        track.hidden = trackXml->getBoolAttribute ("hidden");
        track.note = trackXml->getStringAttribute ("note");

        if (const auto channels = trackXml->getIntAttribute ("inputChannels"); ! track.isBus && (channels == 1 || channels == 2))
            track.input = { torq::jmax (0, trackXml->getIntAttribute ("inputFirst")), channels };

        SessionFile::readEnvelopes (state, track.id, *trackXml);

        if (auto* effects = trackXml->getChildByName ("EFFECTS"))
            result.effects[track.id] = std::make_shared<torq::XmlElement> (*effects);

        // Frozen audio that cannot be found leaves the track unfrozen, playing its clips live again.
        if (auto* frozenXml = trackXml->getChildByName ("FROZEN"); frozenXml != nullptr && ! track.isBus)
            if (const auto [source, frozenAudio] = locate (*frozenXml); frozenAudio != nullptr)
            {
                track.frozenFile = source;
                track.frozenAudio = frozenAudio;
            }

        for (auto* clipXml : trackXml->getChildWithTagNameIterator ("CLIP"))
        {
            const auto [source, clipAudio] = locate (*clipXml);

            if (clipAudio == nullptr)
                continue;

            SessionClip clip;
            clip.id = state.nextId++;
            clip.name = clipXml->getStringAttribute ("name", source.getFileNameWithoutExtension());
            clip.source = source;
            clip.audio = clipAudio;
            clip.position = torq::jmax ((torq::int64) 0, clipXml->getStringAttribute ("position").getLargeIntValue());

            // A clip following the tempo: its offset and length are of its audio stretched, to be
            // stretched again (TempoFollow::Renderer); its markers kept only when in order.
            if (const auto tempo = clipXml->getDoubleAttribute ("tempo"); tempo >= 20.0 && tempo <= 400.0)
            {
                clip.tempoFollow.bpm = tempo;
                clip.tempoFollow.original = clipAudio;

                for (auto* warpXml : clipXml->getChildWithTagNameIterator ("WARP"))
                    clip.tempoFollow.warps.push_back ({ warpXml->getStringAttribute ("frame").getLargeIntValue(), warpXml->getDoubleAttribute ("beat") });

                const auto& w = clip.tempoFollow.warps;
                const auto ordered = std::adjacent_find (w.begin(), w.end(), [] (auto& a, auto& b) { return b.frame <= a.frame || b.beat <= a.beat; }) == w.end()
                                     && (w.empty() || (w.front().frame > 0 && w.front().beat > 0.0 && w.back().frame < clipAudio->getNumFrames()));

                if (! ordered)
                    clip.tempoFollow.warps.clear();

                clip.offset = torq::jmax ((torq::int64) 0, clipXml->getStringAttribute ("offset").getLargeIntValue());
                clip.length = torq::jmax ((torq::int64) 0, clipXml->getStringAttribute ("length").getLargeIntValue());
            }
            else
            {
                clip.offset = torq::jlimit ((torq::int64) 0, clip.audio->getNumFrames(), clipXml->getStringAttribute ("offset").getLargeIntValue());
                clip.length = torq::jlimit ((torq::int64) 0, clip.audio->getNumFrames() - clip.offset,
                                            clipXml->getStringAttribute ("length").getLargeIntValue());
            }
            clip.gainDb = (float) clipXml->getDoubleAttribute ("gainDb");
            clip.fadeIn = torq::jlimit ((torq::int64) 0, clip.length, clipXml->getStringAttribute ("fadeIn").getLargeIntValue());
            clip.fadeOut = torq::jlimit ((torq::int64) 0, clip.length, clipXml->getStringAttribute ("fadeOut").getLargeIntValue());
            clip.fadeInShape = FadeShapes::fromId (clipXml->getStringAttribute ("fadeInShape"));
            clip.fadeOutShape = FadeShapes::fromId (clipXml->getStringAttribute ("fadeOutShape"));
            clip.locked = clipXml->getBoolAttribute ("locked");
            clip.muted = clipXml->getBoolAttribute ("muted");
            clip.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, clipXml->getIntAttribute ("colour", -1));
            clip.note = clipXml->getStringAttribute ("note");

            // Groups take fresh ids, as clips do, the same for every clip saved in one group.
            if (const auto group = clipXml->getIntAttribute ("group"); group != 0)
            {
                auto& id = groups[group];

                if (id == 0)
                    id = state.nextId++;

                clip.groupId = id;
            }

            if (auto* gainXml = clipXml->getChildByName ("GAIN"))
                for (auto* pointXml : gainXml->getChildWithTagNameIterator ("POINT"))
                    clip.gainEnvelope.points.push_back ({ pointXml->getStringAttribute ("frame").getLargeIntValue(),
                                                         torq::jlimit (SessionClip::minGainDb, SessionClip::maxGainDb,
                                                                       (float) pointXml->getDoubleAttribute ("value")) });

            if (auto* effectsXml = clipXml->getChildByName ("CLIPEFFECTS"))
            {
                const auto semitones = effectsXml->getDoubleAttribute ("semitones");

                if (std::isfinite (semitones))
                    clip.effects.semitones = torq::jlimit (-SessionClip::Effects::maxSemitones, SessionClip::Effects::maxSemitones, semitones);

                if (auto* rack = effectsXml->getChildByName ("TORQWAVE_RACK"); rack != nullptr && rack->getNumChildElements() > 0)
                    clip.effects.chain = rack->toString (torq::XmlElement::TextFormat().singleLine().withoutHeader());
            }

            // Takes, kept only when every one's audio is there; otherwise the clip plays the one it had.
            std::vector<SessionClip::Take> takes;

            for (auto* takeXml : clipXml->getChildWithTagNameIterator ("TAKE"))
            {
                const auto [takeSource, takeAudio] = locate (*takeXml);
                takes.push_back ({ takeSource, takeAudio, takeXml->getStringAttribute ("shift").getLargeIntValue() });
            }

            const auto active = clipXml->getIntAttribute ("activeTake");

            if (torq::isPositiveAndBelow (active, (int) takes.size())
                && std::all_of (takes.begin(), takes.end(), [] (auto& t) { return t.audio != nullptr; })
                && takes[(size_t) active].audio == clip.audio)
            {
                clip.takes = std::move (takes);
                clip.activeTake = active;
                clip.compFade = torq::jmax ((torq::int64) -1, clipXml->getStringAttribute ("compFade", "-1").getLargeIntValue());

                // A comp, kept only when it is sorted and names takes there are.
                std::vector<SessionClip::CompSegment> comp;

                for (auto* segXml : clipXml->getChildWithTagNameIterator ("COMP"))
                    comp.push_back ({ segXml->getStringAttribute ("from").getLargeIntValue(), segXml->getIntAttribute ("take", -1) });

                const auto valid = std::all_of (comp.begin(), comp.end(), [&] (auto& seg) { return torq::isPositiveAndBelow (seg.take, (int) clip.takes.size()); })
                                   && std::adjacent_find (comp.begin(), comp.end(), [] (auto& a, auto& b) { return b.from <= a.from || b.take == a.take; }) == comp.end();

                if (valid)
                    clip.comp = std::move (comp);
            }

            track.clips.push_back (std::move (clip));
        }

        for (auto* clipXml : trackXml->getChildWithTagNameIterator ("NOTECLIP"))
        {
            NoteClip clip;
            clip.name = clipXml->getStringAttribute ("name");
            clip.position = clipXml->getStringAttribute ("position").getLargeIntValue();
            clip.offset = clipXml->getStringAttribute ("offset").getLargeIntValue();
            clip.length = clipXml->getStringAttribute ("length").getLargeIntValue();
            clip.loopLength = clipXml->getStringAttribute ("loop").getLargeIntValue();
            clip.muted = clipXml->getBoolAttribute ("muted");
            clip.colour = clipXml->getIntAttribute ("colour", -1);
            clip.channel = torq::jlimit (1, 16, clipXml->getIntAttribute ("channel", 1));
            const auto patIndex = clipXml->getIntAttribute ("pattern", -1);
            clip.patternId = patIndex >= 0 ? (torq::uint32) (patIndex + 1) : 0u;

            for (auto* noteXml : clipXml->getChildWithTagNameIterator ("NOTE"))
                clip.notes.push_back ({ noteXml->getIntAttribute ("pitch"), noteXml->getStringAttribute ("start").getLargeIntValue(),
                                        noteXml->getStringAttribute ("length").getLargeIntValue(), (float) noteXml->getDoubleAttribute ("velocity"),
                                        torq::jlimit (0.0f, 1.0f, (float) noteXml->getDoubleAttribute ("probability", 1.0)),
                                        torq::jlimit (1, 8, noteXml->getIntAttribute ("ratchets", 1)),
                                        noteXml->getIntAttribute ("microTiming", 0) });

            for (auto* laneXml : clipXml->getChildWithTagNameIterator ("LANE"))
            {
                ControllerLane lane;
                lane.controller = laneXml->getIntAttribute ("controller", 1);

                for (auto* pointXml : laneXml->getChildWithTagNameIterator ("POINT"))
                    lane.envelope.points.push_back ({ pointXml->getStringAttribute ("frame").getLargeIntValue(), (float) pointXml->getDoubleAttribute ("value") });

                clip.lanes.push_back (std::move (lane));
            }

            if (! track.isBus)
            {
                clip = SessionEdits::tidiedNoteClip (std::move (clip));
                clip.id = state.nextId++;
                track.noteClips.push_back (std::move (clip));
            }
        }
    }

    if (auto* notesXml = root->getChildByName ("NOTES"))
        state.notes = notesXml->getAllSubText();

    // The relative path first, as for audio; a video not found is kept, for the panel to say so.
    if (auto* videoXml = root->getChildByName ("VIDEO"))
    {
        state.video = file.getParentDirectory().getChildFile (videoXml->getStringAttribute ("file"));

        if (! state.video.existsAsFile() && videoXml->getStringAttribute ("absolute").isNotEmpty())
            state.video = torq::File (videoXml->getStringAttribute ("absolute"));

        state.videoStart = torq::jmax (0.0, videoXml->getDoubleAttribute ("start"));
    }

    // A rate not known, or a start that doesn't read at it, leaves the session without a timecode.
    if (auto* timecodeXml = root->getChildByName ("TIMECODE"))
    {
        const auto rate = TimeFormat::fromKey (timecodeXml->getStringAttribute ("rate"));

        if (const auto start = TimeFormat::parseCounted (timecodeXml->getStringAttribute ("start"), rate))
            state.timecode = { rate, *start };
    }

    for (auto* markerXml : root->getChildWithTagNameIterator ("MARKER"))
    {
        Marker m;
        m.name = markerXml->getStringAttribute ("name");
        m.start = torq::jmax ((torq::int64) 0, markerXml->getStringAttribute ("start").getLargeIntValue());
        m.length = torq::jmax ((torq::int64) 0, markerXml->getStringAttribute ("length").getLargeIntValue());
        m.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, markerXml->getIntAttribute ("colour", -1));
        state.markers.push_back (m);
    }

    MarkerEdits::sort (state.markers);

    // Sections, in order and not overlapping (one that would is dropped), and the chain.
    for (auto* sectionXml : root->getChildWithTagNameIterator ("SECTION"))
    {
        const auto start = sectionXml->getStringAttribute ("start").getLargeIntValue();
        const auto length = sectionXml->getStringAttribute ("length").getLargeIntValue();

        if (start < 0 || length <= 0 || (! state.sections.empty() && start < state.sections.back().getEnd()))
        {
            state.sections.push_back ({});   // keeps the places the chain counts by; removed below
            continue;
        }

        state.sections.push_back ({ state.nextId++, sectionXml->getStringAttribute ("name"), start, length,
                                    torq::jlimit (-1, (int) TrackColours::palette.size() - 1, sectionXml->getIntAttribute ("colour", -1)) });
    }

    if (const auto* arrangementXml = root->getChildByName ("ARRANGEMENT"))
    {
        for (auto& place : torq::StringArray::fromTokens (arrangementXml->getStringAttribute ("sections"), ",", {}))
            if (const auto i = place.getIntValue(); torq::isPositiveAndBelow (i, (int) state.sections.size()) && state.sections[(size_t) i].id != 0)
                state.arrangement.push_back (state.sections[(size_t) i].id);

        state.playArrangement = arrangementXml->getBoolAttribute ("play") && ! state.arrangement.empty();
    }

    state.sections.erase (std::remove_if (state.sections.begin(), state.sections.end(), [] (auto& sec) { return sec.id == 0; }), state.sections.end());

    for (auto* learned : root->getChildWithTagNameIterator ("MIDILEARN"))
    {
        MidiBinding b;
        b.channel = torq::jlimit (1, 16, learned->getIntAttribute ("channel", 1));
        b.controller = torq::jlimit (0, 127, learned->getIntAttribute ("controller"));
        const auto kind = MidiBinding::kindNamed (learned->getStringAttribute ("target"));
        const auto track = learned->getIntAttribute ("track", -1);

        if (! kind.has_value())
            continue;

        b.target.kind = *kind;

        if (b.target.isTrack())
        {
            if (! torq::isPositiveAndBelow (track, (int) state.tracks.size()))
                continue;

            b.target.trackId = state.tracks[(size_t) track].id;
        }

        SessionEdits::bindMidi (state, b);
    }

    // Mixer scenes, their tracks and buses by place; strips and sends naming none are left out.
    for (auto* sceneXml : root->getChildWithTagNameIterator ("SCENE"))
    {
        MixScene scene;
        scene.id = state.nextId++;
        scene.name = sceneXml->getStringAttribute ("name", "Scene " + torq::String ((int) state.scenes.size() + 1));
        const auto trackAt = [&state] (int place) { return torq::isPositiveAndBelow (place, (int) state.tracks.size()) ? &state.tracks[(size_t) place] : nullptr; };

        for (auto* stripXml : sceneXml->getChildWithTagNameIterator ("STRIP"))
        {
            const auto* track = trackAt (stripXml->getIntAttribute ("track", -1));

            if (track == nullptr || scene.find (track->id) != nullptr)
                continue;

            MixScene::Strip strip;
            strip.trackId = track->id;
            strip.gainDb = (float) stripXml->getDoubleAttribute ("gainDb");
            strip.pan = torq::jlimit (-1.0f, 1.0f, (float) stripXml->getDoubleAttribute ("pan"));
            strip.mute = stripXml->getBoolAttribute ("mute");
            strip.solo = stripXml->getBoolAttribute ("solo");
            strip.invertPolarity = stripXml->getBoolAttribute ("invert");
            strip.surroundPan = { (float) stripXml->getDoubleAttribute ("surroundX", 0.0), (float) stripXml->getDoubleAttribute ("surroundY", 1.0),
                                  (float) stripXml->getDoubleAttribute ("surroundWidth", 1.0), (float) stripXml->getDoubleAttribute ("lfeDb", SurroundPan::lfeOff),
                                  torq::jlimit (-1.0f, 1.0f, (float) stripXml->getDoubleAttribute ("surroundZ", 0.0)),
                                  torq::jlimit (0.0f, 1.0f, (float) stripXml->getDoubleAttribute ("surroundSize", 0.0)) };

            for (auto* sendXml : stripXml->getChildWithTagNameIterator ("SEND"))
                if (const auto* bus = trackAt (sendXml->getIntAttribute ("bus", -1)); bus != nullptr && bus->takesBusInput() && bus->id != track->id)
                    strip.sends.push_back ({ bus->id, (float) sendXml->getDoubleAttribute ("gainDb"), sendXml->getBoolAttribute ("preFader") });

            scene.strips.push_back (std::move (strip));
        }

        state.scenes.push_back (std::move (scene));
    }

    // Multi-channel patterns, their channel tracks by place.
    for (auto* patXml : root->getChildWithTagNameIterator ("PATTERN"))
    {
        SessionPattern pat;
        pat.id = state.nextId++;
        pat.name = patXml->getStringAttribute ("name", "Pattern " + torq::String ((int) state.patterns.size() + 1));
        pat.bars = torq::jlimit (1, SessionPattern::maxBars, patXml->getIntAttribute ("bars", 1));
        pat.stepsPerBar = patXml->getIntAttribute ("stepsPerBar", 16);
        pat.swing = torq::jlimit (0.5, NoteQuantize::maxSwing, patXml->getDoubleAttribute ("swing", 0.5));
        pat.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, patXml->getIntAttribute ("colour", -1));

        for (auto* chXml : patXml->getChildWithTagNameIterator ("CHANNEL"))
        {
            const auto place = chXml->getIntAttribute ("track", -1);

            if (! torq::isPositiveAndBelow (place, (int) state.tracks.size()))
                continue;

            PatternChannel ch;
            ch.trackId = state.tracks[(size_t) place].id;
            ch.channel = torq::jlimit (1, 16, chXml->getIntAttribute ("channel", 1));
            ch.muted = chXml->getBoolAttribute ("muted");

            for (auto* noteXml : chXml->getChildWithTagNameIterator ("NOTE"))
                ch.notes.push_back ({ noteXml->getIntAttribute ("pitch"), noteXml->getStringAttribute ("start").getLargeIntValue(),
                                      noteXml->getStringAttribute ("length").getLargeIntValue(), (float) noteXml->getDoubleAttribute ("velocity", 0.8),
                                      torq::jlimit (0.0f, 1.0f, (float) noteXml->getDoubleAttribute ("probability", 1.0)),
                                      torq::jlimit (1, 8, noteXml->getIntAttribute ("ratchets", 1)),
                                      noteXml->getIntAttribute ("microTiming", 0) });

            for (auto* laneXml : chXml->getChildWithTagNameIterator ("LANE"))
            {
                ControllerLane lane;
                lane.controller = laneXml->getIntAttribute ("controller", 1);

                for (auto* pointXml : laneXml->getChildWithTagNameIterator ("POINT"))
                    lane.envelope.points.push_back ({ pointXml->getStringAttribute ("frame").getLargeIntValue(), (float) pointXml->getDoubleAttribute ("value") });

                ch.lanes.push_back (std::move (lane));
            }

            pat.channels.push_back (std::move (ch));
        }

        state.patterns.push_back (std::move (pat));
    }

    // Resolve NOTECLIP pattern indices (stored temporarily as index + 1) to real pattern ids.
    for (auto& t : state.tracks)
        for (auto& c : t.noteClips)
            if (c.patternId > 0)
            {
                const auto idx = (size_t) (c.patternId - 1);
                c.patternId = idx < state.patterns.size() ? state.patterns[idx].id : 0u;
            }

    for (auto* changeXml : root->getChildWithTagNameIterator ("TEMPO"))
        SessionEdits::setTempoChange (state, { changeXml->getStringAttribute ("bar").getLargeIntValue(),
                                               torq::jlimit (20.0, 400.0, changeXml->getDoubleAttribute ("tempo", 120.0)),
                                               torq::jlimit (1, 16, changeXml->getIntAttribute ("beatsPerBar", 4)) });

    // A track saved before tracks had kinds is an instrument track when an instrument heads its
    // chain, or it has note clips and no audio clips; clips on the wrong kind of track go onto a
    // track of their own after it, once the indices below are resolved.
    for (const auto& [index, instrument] : undecided)
        state.tracks[index].isInstrument = instrument || (state.tracks[index].clips.empty() && ! state.tracks[index].noteClips.empty());

    // Indices to ids; clear every track's unresolved indices first so cycle checks in
    // setTrackOutput and setSend only ever traverse resolved track ids. Sends and outputs
    // to anything but a bus, cycles, and places in anything but a folder are dropped.
    const auto pending = state.tracks;

    for (size_t i = 0; i < pending.size(); ++i)
    {
        state.tracks[i].sends.clear();
        state.tracks[i].folderId = 0;
        state.tracks[i].vcaId = 0;
        state.tracks[i].midiFromTrackId = 0;
        state.tracks[i].outputBusId = 0;
        state.tracks[i].patternBusId = 0;
        state.tracks[i].ducking = {};
        state.tracks[i].sidechains.clear();
    }

    for (size_t i = 0; i < pending.size(); ++i)
    {
        if (pending[i].folderId < pending.size())
            SessionEdits::setTrackFolder (state, state.tracks[i].id, pending[pending[i].folderId].id);

        if (pending[i].vcaId < pending.size())
            SessionEdits::setTrackVca (state, state.tracks[i].id, pending[pending[i].vcaId].id);

        if (pending[i].midiFromTrackId < pending.size())
            SessionEdits::setMidiFrom (state, state.tracks[i].id, pending[pending[i].midiFromTrackId].id);

        if (pending[i].outputBusId < pending.size())
            SessionEdits::setTrackOutput (state, state.tracks[i].id, pending[pending[i].outputBusId].id);

        if (pending[i].isPattern && pending[i].patternBusId < pending.size() && state.tracks[pending[i].patternBusId].takesBusInput())
            state.tracks[i].patternBusId = state.tracks[pending[i].patternBusId].id;

        for (auto send : pending[i].sends)
        {
            if (send.busId < pending.size())
            {
                send.busId = pending[send.busId].id;
                SessionEdits::setSend (state, state.tracks[i].id, send);
            }
        }
    }

    // Ducking once every track's has been cleared of indices, as the check for loops follows
    // keys through the other tracks; a loop or settings out of range are dropped.
    for (size_t i = 0; i < pending.size(); ++i)
    {
        if (auto ducking = pending[i].ducking; ducking.keyTrackId < pending.size())
        {
            ducking.keyTrackId = pending[ducking.keyTrackId].id;
            SessionEdits::setDucking (state, state.tracks[i].id, ducking);
        }
    }

    // Sidechains likewise, after the ducking, as the check for loops follows both.
    for (size_t i = 0; i < pending.size(); ++i)
        for (auto& chain : pending[i].sidechains)
            if (chain.keyTrackId < pending.size())
                SessionEdits::setSidechain (state, state.tracks[i].id, chain.slotId, pending[chain.keyTrackId].id);

    SessionEdits::separateClipKinds (state);
    state.tidyMaster();
    return result;
}

std::vector<PatternSummary> listPatterns (const torq::File& file)
{
    std::vector<PatternSummary> out;
    if (! file.existsAsFile())
        return out;

    auto root = torq::XmlDocument::parse (file);
    if (root == nullptr || ! root->hasTagName ("TORQWAVE_SESSION"))
        return out;

    const double rate = torq::jlimit (8000.0, 384000.0, root->getDoubleAttribute ("sampleRate", 48000.0));
    const double tempo = torq::jlimit (20.0, 400.0, root->getDoubleAttribute ("tempo", 120.0));

    int idx = 0;
    for (auto* patXml : root->getChildWithTagNameIterator ("PATTERN"))
    {
        PatternSummary s;
        s.index = idx++;
        s.name = patXml->getStringAttribute ("name", "Pattern " + torq::String (idx));
        s.bars = torq::jlimit (1, SessionPattern::maxBars, patXml->getIntAttribute ("bars", 1));
        s.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, patXml->getIntAttribute ("colour", -1));
        s.tempo = tempo;
        s.sampleRate = rate;

        int active = 0;
        for (auto* chXml : patXml->getChildWithTagNameIterator ("CHANNEL"))
        {
            if (chXml->getBoolAttribute ("muted"))
                continue;
            if (chXml->getChildByName ("NOTE") != nullptr || chXml->getChildByName ("LANE") != nullptr)
                ++active;
        }
        s.activeChannels = active;
        out.push_back (std::move (s));
    }
    return out;
}

std::optional<ExtractedPattern> extractPattern (const torq::File& file, int patternIndex)
{
    if (! file.existsAsFile() || patternIndex < 0)
        return std::nullopt;

    auto root = torq::XmlDocument::parse (file);
    if (root == nullptr || ! root->hasTagName ("TORQWAVE_SESSION"))
        return std::nullopt;

    std::vector<const torq::XmlElement*> trackXmls;
    for (auto* trackXml : root->getChildWithTagNameIterator ("TRACK"))
        trackXmls.push_back (trackXml);

    const torq::XmlElement* patXml = nullptr;
    int idx = 0;
    for (auto* candidate : root->getChildWithTagNameIterator ("PATTERN"))
    {
        if (idx++ == patternIndex)
        {
            patXml = candidate;
            break;
        }
    }
    if (patXml == nullptr)
        return std::nullopt;

    ExtractedPattern out;
    out.sampleRate = torq::jlimit (8000.0, 384000.0, root->getDoubleAttribute ("sampleRate", 48000.0));
    out.tempo = torq::jlimit (20.0, 400.0, root->getDoubleAttribute ("tempo", 120.0));
    out.beatsPerBar = torq::jlimit (1, 16, root->getIntAttribute ("beatsPerBar", 4));
    out.musicalKey = root->getStringAttribute ("key");
    out.name = patXml->getStringAttribute ("name", "Pattern " + torq::String (patternIndex + 1));
    out.bars = torq::jlimit (1, SessionPattern::maxBars, patXml->getIntAttribute ("bars", 1));
    out.stepsPerBar = torq::jlimit (4, 64, patXml->getIntAttribute ("stepsPerBar", 16));
    out.swing = torq::jlimit (0.5, NoteQuantize::maxSwing, patXml->getDoubleAttribute ("swing", 0.5));
    out.colour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, patXml->getIntAttribute ("colour", -1));

    for (auto* chXml : patXml->getChildWithTagNameIterator ("CHANNEL"))
    {
        const int place = chXml->getIntAttribute ("track", -1);
        if (! torq::isPositiveAndBelow (place, (int) trackXmls.size()))
            continue;

        const auto* trackXml = trackXmls[(size_t) place];
        ExtractedPattern::Channel ch;
        ch.trackName = trackXml->getStringAttribute ("name", "Track " + torq::String (place + 1));
        ch.drumGrid = trackXml->getBoolAttribute ("drumGrid");
        if (auto* mapXml = trackXml->getChildByName ("DRUMMAP"))
            ch.drumMap = DrumSound::read (*mapXml);
        ch.trackColour = torq::jlimit (-1, (int) TrackColours::palette.size() - 1, trackXml->getIntAttribute ("colour", -1));
        ch.midiChannel = torq::jlimit (1, 16, chXml->getIntAttribute ("channel", 1));
        ch.muted = chXml->getBoolAttribute ("muted");

        for (auto* noteXml : chXml->getChildWithTagNameIterator ("NOTE"))
            ch.notes.push_back ({ noteXml->getIntAttribute ("pitch"),
                                  noteXml->getStringAttribute ("start").getLargeIntValue(),
                                  noteXml->getStringAttribute ("length").getLargeIntValue(),
                                  (float) noteXml->getDoubleAttribute ("velocity", 0.8),
                                  torq::jlimit (0.0f, 1.0f, (float) noteXml->getDoubleAttribute ("probability", 1.0)),
                                  torq::jlimit (1, 8, noteXml->getIntAttribute ("ratchets", 1)),
                                  noteXml->getIntAttribute ("microTiming", 0) });

        for (auto* laneXml : chXml->getChildWithTagNameIterator ("LANE"))
        {
            ControllerLane lane;
            lane.controller = laneXml->getIntAttribute ("controller", 1);
            for (auto* pointXml : laneXml->getChildWithTagNameIterator ("POINT"))
                lane.envelope.points.push_back ({ pointXml->getStringAttribute ("frame").getLargeIntValue(),
                                                  (float) pointXml->getDoubleAttribute ("value") });
            ch.lanes.push_back (std::move (lane));
        }

        if (auto* fx = trackXml->getChildByName ("EFFECTS"))
            ch.effects = std::make_shared<torq::XmlElement> (*fx);

        out.channels.push_back (std::move (ch));
    }

    return out;
}
}
