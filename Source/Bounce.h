#pragma once

#include "Session.h"

/** Bouncing a track: rendering it as it goes to the mix, through its effects, volume, pan and
    automation, into a file that replaces it on a track of its own. */
namespace Bounce
{
    /** The session with only this track in it, sends removed, unmuted and unsoloed, and into the
        mix even if it plays out of an interface pair, with the keys it ducks under and its
        effects' sidechains listen to (SessionEdits::addKeys): mixed, it gives the track's own
        sound (not through buses), placed by its surround pan in a 5.1 master. */
    SessionState isolate (const SessionState&, torq::uint32 trackId);

    /** Puts a bounce into the session: a new track right after the source, named after it, with
        the audio as one clip at position (the file is the clip's source), the source's sends,
        which now carry the bounced audio, its output (a bus or an interface pair), its surround pan
        and its folder, and a 5.1 track's 5.1-ness when the bounce has six channels; the source is
        muted.
        Returns the new track's id, or 0 when the source track is no longer there. */
    torq::uint32 land (SessionState&, torq::uint32 trackId, const torq::File&, AudioDocument::Snapshot, torq::int64 position);

    /** The session with only this placed pattern clip and the instrument tracks (plus their buses,
        VCAs, and sidechain keys) that its pattern plays, unmuted and unsoloed, ready for offline
        Quick Render to audio. */
    SessionState isolatePatternClip (const SessionState&, torq::uint32 clipId);

    /** The session with a single synthetic placement of `patternId` at frame 0 plus its active
        instrument tracks (and buses/VCAs/keys), ready for offline Quick Render from the Pattern
        Editor or Pattern Picker. */
    SessionState isolatePattern (const SessionState&, torq::uint32 patternId);

    /** Lands a quick-rendered pattern audio file onto a new Audio Track (right after sourceClipId's
        track when given, else at the end), optionally muting the source pattern clip. Returns the
        new audio track's id. */
    torq::uint32 landPatternRender (SessionState&, torq::uint32 sourceClipId, const torq::String& name,
                                    const torq::File&, AudioDocument::Snapshot, torq::int64 position,
                                    bool muteSourceClip = true);

    /** The tracks (not buses) that have clips, audio or note clips, in the session's order: what Export Stems writes. */
    std::vector<torq::uint32> stemTracks (const SessionState&);

    /** A folder and what is in it alone, as Export Folder Stems renders it: its tracks and buses
        as they are set (their own mutes too), sending only to buses in the folder, nothing
        soloed, any playing out of an interface pair into the stem instead, the keys they listen
        to from outside the folder (SessionEdits::addKeys), and the folder's volume but not its
        mute. */
    SessionState isolateFolder (const SessionState&, torq::uint32 folderId);

    /** The folders with a track with clips in them, in the session's order: what Export Folder
        Stems writes. */
    std::vector<torq::uint32> stemFolders (const SessionState&);

    /** A stem's file name: "Song - 01 Guitar.wav", numbered by the track's place among the stems
        so names stay apart and sort in order, with characters files can't hold left out. */
    torq::String stemFileName (const torq::String& sessionName, int number, const torq::String& trackName);

    /** What Export Regions writes: each region of the session in time order, with its file in
        the folder, named as stems are ("Song - 01 Verse.wav"), numbered by its place among the
        regions. Point markers are left out. */
    std::vector<std::pair<torq::Range<torq::int64>, torq::File>> regionFiles (const SessionState&, const torq::String& sessionName,
                                                                               const torq::File& folder);

    /** The same for any markers, such as an open file's for the editor's Save Each Region As. */
    std::vector<std::pair<torq::Range<torq::int64>, torq::File>> regionFiles (const Markers&, const torq::String& name,
                                                                               const torq::File& folder);
}
