#include "Bounce.h"
#include "Surround.h"

namespace Bounce
{
namespace
{
/** The VCA faders what is in `alone` has joined, added to it so it plays at the level it does
    in the mix: not soloed, and unmuted too when asked. */
void addVcas (const SessionState& s, SessionState& alone, bool unmute)
{
    std::vector<SessionTrack> vcas;

    for (auto& t : alone.tracks)
        if (const auto* vca = s.vcaOf (t); vca != nullptr && alone.findTrack (vca->id) == nullptr
                                            && std::none_of (vcas.begin(), vcas.end(), [vca] (auto& v) { return v.id == vca->id; }))
        {
            auto copy = *vca;
            copy.solo = false;
            copy.mute = copy.mute && ! unmute;
            copy.folderId = 0;
            vcas.push_back (std::move (copy));
        }

    for (auto& v : vcas)
        alone.tracks.push_back (std::move (v));
}
}

SessionState isolate (const SessionState& s, torq::uint32 trackId)
{
    auto alone = s;
    alone.tracks.clear();

    if (const auto* track = s.findTrack (trackId))
    {
        auto t = *track;
        t.sends.clear();
        t.mute = false;
        t.solo = false;
        t.deviceOutput = -1;   // its own sound, not where it plays
        alone.tracks.push_back (std::move (t));
    }

    addVcas (s, alone, true);
    SessionEdits::addKeys (s, alone);   // what it ducks under, and its effects' sidechains listen to
    return alone;
}

torq::uint32 land (SessionState& s, torq::uint32 trackId, const torq::File& file, AudioDocument::Snapshot audio, torq::int64 position)
{
    const auto source = std::find_if (s.tracks.begin(), s.tracks.end(), [trackId] (auto& t) { return t.id == trackId; });

    if (source == s.tracks.end())
        return 0;

    const auto index = (int) std::distance (s.tracks.begin(), source);
    const auto name = source->name + " Bounce";
    const auto sends = source->sends;
    const auto folderId = source->folderId;
    const auto outputBusId = source->outputBusId;
    const auto deviceOutput = source->deviceOutput;
    const auto surroundPan = source->surroundPan;
    const auto fiveOne = source->fiveOne && audio != nullptr && audio->getNumChannels() == Surround::fiveOneChannels;
    const auto sevenOne = source->sevenOne && audio != nullptr && audio->getNumChannels() == Surround::sevenOneChannels;
    source->mute = true;

    auto& added = s.addTrack();
    added.name = name;
    added.surroundPan = surroundPan;
    added.fiveOne = fiveOne;
    added.sevenOne = sevenOne;
    const auto id = added.id;
    SessionEdits::addClip (s, (int) s.tracks.size() - 1, file, std::move (audio), position);

    for (auto& send : sends)
        SessionEdits::setSend (s, id, send);

    // In the source's folder, so the folder's mute, solo and volume act on it as they did, and
    // playing where the source played.
    SessionEdits::setTrackFolder (s, id, folderId);

    if (outputBusId != 0)
        SessionEdits::setTrackOutput (s, id, outputBusId);
    else if (deviceOutput >= 0)
        SessionEdits::setTrackDeviceOutput (s, id, deviceOutput);

    // From the end, where addTrack put it, to just after the source.
    std::rotate (s.tracks.begin() + index + 1, s.tracks.end() - 1, s.tracks.end());
    return id;
}

namespace
{
SessionState buildIsolatedPatternSession (const SessionState& s, const SessionPattern& pat, const NoteClip& patClip)
{
    auto alone = s;
    alone.tracks.clear();

    // Collect active instrument track IDs referenced by non-muted channels of this pattern.
    std::vector<torq::uint32> wantedIds;
    auto wantTrack = [&] (torq::uint32 id)
    {
        if (id != 0 && std::find (wantedIds.begin(), wantedIds.end(), id) == wantedIds.end())
            wantedIds.push_back (id);
    };

    for (const auto& ch : pat.channels)
        if (! ch.muted && (! ch.notes.empty() || ! ch.lanes.empty()))
            wantTrack (ch.trackId);

    // Transitively include any buses those tracks feed via outputBusId or sends.
    for (size_t i = 0; i < wantedIds.size(); ++i)
    {
        if (const auto* tr = s.findTrack (wantedIds[i]))
        {
            if (tr->outputBusId != 0)
                wantTrack (tr->outputBusId);
            for (const auto& send : tr->sends)
                wantTrack (send.busId);
            if (tr->folderId != 0)
                wantTrack (tr->folderId);
        }
    }

    for (const auto& tr : s.tracks)
    {
        if (std::find (wantedIds.begin(), wantedIds.end(), tr.id) == wantedIds.end())
            continue;

        auto copy = tr;
        copy.clips.clear();
        copy.noteClips.clear(); // only the target pattern clip should drive these instruments
        copy.mute = false;
        copy.solo = false;
        copy.deviceOutput = -1;
        alone.tracks.push_back (std::move (copy));
    }

    // Add a clean Pattern Track carrying only the target pattern clip (unmuted).
    auto& patTrack = alone.addPatternTrack ("Pattern Render");
    patTrack.mute = false;
    patTrack.solo = false;
    auto clipCopy = patClip;
    clipCopy.muted = false;
    patTrack.noteClips.push_back (std::move (clipCopy));

    addVcas (s, alone, true);
    SessionEdits::addKeys (s, alone);
    return alone;
}
}

SessionState isolatePatternClip (const SessionState& s, torq::uint32 clipId)
{
    const auto where = s.findNoteClip (clipId);
    if (! where.has_value())
        return {};

    const auto& clip = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    if (! clip.isPattern())
        return {};

    const auto* pat = s.findPattern (clip.patternId);
    if (pat == nullptr)
        return {};

    return buildIsolatedPatternSession (s, *pat, clip);
}

SessionState isolatePattern (const SessionState& s, torq::uint32 patternId)
{
    const auto* pat = s.findPattern (patternId);
    if (pat == nullptr)
        return {};

    const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (s.tempoMap()));
    NoteClip synthetic;
    synthetic.id = s.nextId;
    synthetic.name = pat->name;
    synthetic.patternId = pat->id;
    synthetic.position = 0;
    synthetic.offset = 0;
    synthetic.length = patLen;
    synthetic.loopLength = patLen;
    synthetic.colour = pat->colour;
    return buildIsolatedPatternSession (s, *pat, synthetic);
}

torq::uint32 landPatternRender (SessionState& s, torq::uint32 sourceClipId, const torq::String& name,
                                const torq::File& file, AudioDocument::Snapshot audio, torq::int64 position,
                                bool muteSourceClip)
{
    int insertAfter = (int) s.tracks.size() - 1;
    torq::uint32 folderId = 0;

    if (sourceClipId != 0)
    {
        if (const auto where = s.findNoteClip (sourceClipId); where.has_value())
        {
            insertAfter = where->first;
            folderId = s.tracks[(size_t) where->first].folderId;
            if (muteSourceClip)
                s.tracks[(size_t) where->first].noteClips[(size_t) where->second].muted = true;
        }
    }

    auto& added = s.addTrack();
    added.name = name.isNotEmpty() ? name : torq::String ("Pattern Audio");
    const auto newId = added.id;
    SessionEdits::addClip (s, (int) s.tracks.size() - 1, file, std::move (audio), torq::jmax ((torq::int64) 0, position));

    if (folderId != 0)
        SessionEdits::setTrackFolder (s, newId, folderId);

    if (insertAfter >= 0 && insertAfter + 1 < (int) s.tracks.size() - 1)
        std::rotate (s.tracks.begin() + insertAfter + 1, s.tracks.end() - 1, s.tracks.end());

    return newId;
}

SessionState isolateFolder (const SessionState& s, torq::uint32 folderId)
{
    auto alone = s;
    alone.tracks.clear();

    for (auto& t : s.tracks)
        if (t.id == folderId || t.folderId == folderId)
            alone.tracks.push_back (t);

    for (auto& t : alone.tracks)
    {
        t.solo = false;
        t.deviceOutput = -1;   // what plays out of an interface pair comes into the stem too

        if (t.isFolder)
            t.mute = false;

        t.sends.erase (std::remove_if (t.sends.begin(), t.sends.end(), [&alone] (auto& send) { return alone.findTrack (send.busId) == nullptr; }),
                       t.sends.end());
    }

    addVcas (s, alone, false);
    SessionEdits::addKeys (s, alone);   // keys outside the folder
    return alone;
}

std::vector<torq::uint32> stemFolders (const SessionState& s)
{
    std::vector<torq::uint32> ids;

    for (auto& f : s.tracks)
        if (f.isFolder && std::any_of (s.tracks.begin(), s.tracks.end(), [&f] (auto& t) { return t.folderId == f.id && t.hasClips(); }))
            ids.push_back (f.id);

    return ids;
}

std::vector<torq::uint32> stemTracks (const SessionState& s)
{
    std::vector<torq::uint32> ids;

    for (auto& t : s.tracks)
        if (! t.isBus && t.hasClips())
            ids.push_back (t.id);

    return ids;
}

torq::String stemFileName (const torq::String& sessionName, int number, const torq::String& trackName)
{
    return torq::File::createLegalFileName (sessionName + " - " + torq::String (number).paddedLeft ('0', 2) + " " + trackName) + ".wav";
}

std::vector<std::pair<torq::Range<torq::int64>, torq::File>> regionFiles (const SessionState& s, const torq::String& sessionName,
                                                                           const torq::File& folder)
{
    return regionFiles (s.markers, sessionName, folder);
}

std::vector<std::pair<torq::Range<torq::int64>, torq::File>> regionFiles (const Markers& markers, const torq::String& name,
                                                                           const torq::File& folder)
{
    std::vector<std::pair<torq::Range<torq::int64>, torq::File>> files;

    for (auto& m : markers)
        if (m.isRegion())
            files.emplace_back (torq::Range<torq::int64> (m.start, m.getEnd()),
                                folder.getChildFile (stemFileName (name, (int) files.size() + 1, m.name)));

    return files;
}
}
