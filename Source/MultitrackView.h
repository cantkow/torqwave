#pragma once

#include "SessionPlace.h"
#include "AudioEngine.h"

/** The multitrack session: a ruler, a header per track or bus (name, effects, mute, solo, gain,
    pan, and on tracks their sends) and the tracks' clips with their waveforms. Drag a clip to
    move it (onto another track, or below the last for a new one); drag its edges to trim it, and
    the handles at its top corners to set its fades; double-click it to edit its audio in place in
    the editor; right-click it to choose among its takes; Command-drag it up or down to change its gain.
    Shift-click clips to select several: dragging any of them moves them all in time, and cut,
    copy, paste, duplicate and delete work on them together. Click to place the cursor, drag across the
    timeline to select a time range; drop audio files to add them as clips (on a marker, to spot them
    there by their sync points). A track's R button arms it for recording. Drag a track's header up
    or down (by its background) to move the track;
    right-click it to put the track in a group, whose volume, mute and solo changes go together.

    Under the ruler, the marker lane shows the session's markers and regions: click one to move
    the cursor to it (a region selects its range), drag it to move it, double-click it to rename
    it, right-click it to rename or delete it.

    A track's A button shows its volume or pan envelope, or one for a parameter of its effects,
    over its lane: click the line to add a point, drag points to move them, Option-click one to
    delete it.

    With snapping on, whatever is dragged lines up with clip edges, markers, the cursor, the time range
    and the ruler's marks (seconds, or bars and beats) when it comes within a few pixels of one. With crossfading on, a clip
    moved or trimmed so that it partly overlaps another on its track crossfades with it. */
class MultitrackView final : public torq::Component,
                             public torq::FileDragAndDropTarget,
                             public torq::DragAndDropTarget,
                             private torq::ChangeListener,
                             private torq::ScrollBar::Listener,
                             private torq::Timer
{
public:
    explicit MultitrackView (AudioEngine&);
    ~MultitrackView() override;

    /** Asks for a clip's source file in the editor (a clip's menu: Open Source File). */
    std::function<void (const torq::File&)> onOpenInEditor;

    /** Sound design, asked of the app: a clip opened in the editor linked to it (a double-click,
        or its menu's Edit in Place), its Clip Effects window, the selected clips combined into
        one sound, and a clip's sound filed in the Sound Library. */
    std::function<void (torq::uint32 clipId)> onEditClip, onClipEffects, onAddToLibrary;
    std::function<void (torq::uint32 clipId, bool drums)> onConvertToMidi;
    std::function<void (std::vector<SessionEdits::Crossfade>)> onEditCrossfades;   // to open in the crossfade editor
    std::function<void (const std::vector<torq::uint32>& clipIds)> onCombineClips;
    std::function<void (const torq::StringArray& files, int track, torq::int64 frame)> onFilesDropped;

    /** Files dropped on a point marker (within markerReach pixels of its line, in the lanes or the
        marker lane): to spot there, each sound's sync point on the marker's frame. Without this
        set, they go to onFilesDropped as anywhere else. */
    std::function<void (const torq::StringArray& files, int track, torq::int64 marker)> onFilesSpotted;
    static constexpr float markerReach = 6.0f;

    /** The frame of the point marker whose line is nearest x within markerReach, if any. */
    std::optional<torq::int64> pointMarkerNear (float x) const;
    /** A sequence (.tqseq) or kit (.tqkit) dropped, from the Sequence Library or the Finder, on
        the track (or past the last) at the frame: onTrack is false with Option held, for a new
        track from its voice (a kit always makes tracks of its own). */
    std::function<void (const torq::File& sequence, int track, torq::int64 frame, bool onTrack)> onSequenceDropped;

    /** A note clip's menu's Add to Sequence Library... */
    std::function<void (torq::uint32 noteClipId)> onAddToSequenceLibrary;

    /** A row of the Files panel dropped: that open file to add as a clip, on the track (or past the last) at the frame. */
    std::function<void (int openFile, int track, torq::int64 frame)> onOpenFileDropped;

    /** A clip's menu: a new sampler track from the clip, across the keys or (slices) cut at its hits. */
    std::function<void (torq::uint32 clipId, bool slices)> onSamplerFromClip;
    std::function<void()> onSelectionChanged;

    /** Option-dragging a clip's end (or start) and letting go: stretch the clip to this length, by
        this ratio of its own (within TimeStretch::shortest to longest), keeping its start (or end)
        where it is. */
    std::function<void (torq::uint32 clipId, double ratio, bool keepEnd)> onStretchClip;

    /** Where the clip being stretched would play now (empty when none is). */
    torq::Range<torq::int64> getStretchPreview() const noexcept   { return stretchTo; }

    /** Asks for a track effect's editor window. */
    std::function<void (torq::AudioPluginInstance&)> onEditPlugin;

    /** Asks for the note clip dialog: for a new clip on the track (clipId 0), or to change this one. */
    std::function<void (torq::uint32 trackId, torq::uint32 clipId)> onEditNotes;

    /** Opens the 3D Spatial Monitor panel (wired by MainComponent). */
    std::function<void()> onOpenSpatialMonitor;

    /** Adds MIDI learn's items for a track to its header's menu (the app's MidiLearn). */
    std::function<void (torq::PopupMenu&, torq::uint32 trackId)> addMidiLearnMenu;

    /** A note clip double-clicked: asks for it in the piano roll. */
    std::function<void (torq::uint32 clipId)> onOpenNotes;
    std::function<void (torq::uint32 clipId)> onOpenScore;

    /** Multi-channel Pattern Editor & Picker hooks (Option B). */
    std::function<void (torq::uint32 patternId)> onOpenPattern;
    std::function<void (torq::uint32 patternId, torq::uint32 trackId)> onOpenPatternChannel;
    std::function<void (torq::uint32 patternId, int track, torq::int64 frame)> onPatternDropped;
    std::function<void (const torq::File& sessionFile, int patternIndex, int track, torq::int64 frame)> onProjectPatternDropped;
    std::function<void (torq::uint32 patternId)> onSavePatternToLibrary;
    std::function<void (torq::uint32 clipId)> onQuickRenderPatternClip;

    /** Arms or disarms Pattern Brush mode (non-zero = clicking/dragging empty timeline stamps linked pattern instances). */
    void setPatternBrush (torq::uint32 patternId) noexcept { patternBrushId = patternId; repaint(); }
    torq::uint32 getPatternBrush() const noexcept          { return patternBrushId; }

    /** The note clip clicked last, or 0: what the piano roll and Clip Properties follow. A plain
        click selects one clip, audio or notes, alone; Shift-click adds a clip of either kind to
        the selection or takes it out, so a selection can hold both kinds, moved, nudged,
        quantized, muted, copied, pasted, duplicated and deleted together. */
    torq::uint32 getSelectedNoteClip() const noexcept   { return selectedNoteClip; }
    void selectNoteClip (torq::uint32 clipId, bool adding = false);

    /** True when the clip clicked last was a note clip: what Clip Properties shows. */
    bool isNoteClipLast() const noexcept                { return lastPickedNotes && selectedNoteClip != 0; }

    /** Every selected note clip, in the session's order. */
    std::vector<torq::uint32> getSelectedNoteClips() const;
    bool isNoteClipSelected (torq::uint32 clipId) const  { return selectedNoteClips.count (clipId) > 0; }
    void showNoteClipMenu (torq::uint32 clipId);

    /** The menu of a right-click on the lanes away from a clip (or below them, or on the ruler
        away from a marker): add a track, an instrument track or a bus; on an instrument track
        add notes or a trigger there; paste there; select every clip. Its items that work at a
        place first move the cursor to `p` (the track there selected). */
    torq::PopupMenu laneMenuAt (torq::Point<int> p);

    /** Puts a one-note clip (a hit: C4, a tenth of a second) at the cursor on the track, selected. */
    void addTrigger (torq::uint32 trackId);

    /** The tool in hand, for the toolbar under the view. Select is the usual mouse: clicks and
        drags select, move and trim clips, and a drag across empty lane space rubber-bands the
        clips it crosses, audio and notes (Shift adds them to the selection). Draw: a drag along
        an instrument track's lane makes a note clip there (below the last track, on a new
        instrument track); on clips it works as Select. Split: a click on a clip (audio or notes)
        cuts it at the click. Stretch: a drag on a clip's edge stretches it, audio (as Option-drag
        does) or notes. Glue: a click on a note clip joins it with the next one on its track.
        Range: a drag anywhere across the lanes selects a time range (as a drag along the marker
        lane under the ruler does with any tool), leaving the clips as they are. Mute: a click on
        a clip, audio or notes, silences it or lets it be heard again. */
    enum class Tool { select, draw, split, stretch, glue, range, mute };
    void setTool (Tool);
    Tool getTool() const noexcept                 { return tool; }

    /** Cuts the clip or note clip under a point at that frame (snapped; a clip's cut moved to a
        zero crossing when that is on); with Shift, every track's clips there. */
    void splitAt (torq::Point<int>, bool everyTrack = false);

    /** Joins a note clip with the next one on its track (the next to start after it), as one
        undo step; nothing without a next. */
    void mergeWithNext (torq::uint32 clipId);
    torq::uint32 nextNoteClip (torq::uint32 clipId) const;

    /** True when a clip or a note clip is selected (what Cut, Copy, Delete, Split and Duplicate work on). */
    bool hasSelectedClip() const noexcept           { return ! selectedClips.empty() || ! selectedNoteClips.empty(); }

    /** Adds an effect at the end of a track's chain (as its FX menu does) and, once it is in, asks
        for its window through onEditPlugin, so a new effect is in front without a click on Edit.
        A failure to load is shown. */
    void addTrackEffect (torq::uint32 trackId, const torq::PluginDescription&);
    void replaceTrackEffect (torq::uint32 trackId, int slot, const torq::PluginDescription&);

    /** Gives a track this instrument (in place of the one it had), first in its chain, its window
        opened as a new effect's is. */
    void setTrackInstrument (torq::uint32 trackId, const torq::PluginDescription&);
    void removeTrackInstrument (torq::uint32 trackId);

    /** Makes a track an instrument track (one with no audio clips) or an audio track (one with no
        note clips; its instrument is removed), as one undo step. */
    void setTrackKind (torq::uint32 trackId, bool instrument);

    /** Gives a track the musical timebase or the time one (SessionEdits::setTrackMusical) as one
        undo step ("Musical Timebase", "Linear Timebase"). */
    void setTrackMusical (torq::uint32 trackId, bool musical);
    void showInstrumentWindow (torq::uint32 trackId);
    void showEffectsMenu (torq::uint32 trackId, torq::Component& target);
    std::unique_ptr<torq::Component> createSendsPanel (torq::uint32 trackId);
    std::unique_ptr<torq::Component> createEffectsPanel (torq::uint32 trackId);
    torq::uint32 ensurePatternBusId (torq::uint32 patternTrackId);

    /** Adds a track named after the instrument, selects it and gives it the instrument. */
    void addInstrumentTrack (const torq::PluginDescription&);

    /** Selects a track or bus by id (0: none). */
    void chooseTrack (torq::uint32 trackId);

    /** The track's instrument menu (as its Inst button shows): the instruments to choose or swap in,
        the one it has ticked, its window and Remove Instrument. */
    void showInstrumentMenu (torq::uint32 trackId, torq::Component& target);

    torq::int64 getCursor() const noexcept        { return cursor; }
    void setCursor (torq::int64 frame);

    /** Moves the cursor to a frame and scrolls it into view (a tenth of the way in) when it is
        out of view, keeping the zoom. */
    void showFrame (torq::int64 frame);

    /** The time range dragged across the timeline (empty when there is none). */
    torq::Range<torq::int64> getTimeSelection() const noexcept { return timeSelection; }
    void setTimeSelection (torq::Range<torq::int64>);

    /** The tracks armed for recording (their ids, in the session's order). Each records from its
        own input; buses can't be armed. */
    std::vector<torq::uint32> getArmedTracks() const;
    bool isArmed (torq::uint32 trackId) const;
    void setArmed (torq::uint32 trackId, bool armed);

    /** Sets what a track records from, as one undo step. The I button on a track offers the
        device's inputs. */
    void setTrackInput (torq::uint32 trackId, TrackInput);

    /** Shows the takes under way: the part of the session they cover on the armed tracks (or a
        new track below the last), empty when nothing is recording. */
    void showRecording (torq::Range<torq::int64>);

    /** Adds a marker where the session is playing, or else a region over the time range or a
        marker at the cursor, as an undo step. */
    void addMarker();

    /** Adds a point marker at a frame, as an undo step; double-clicking an empty spot in the
        marker lane does this (snapped, with snapping on). */
    void addMarkerAt (torq::int64 frame);

    /** Adds a region from the start of the earliest selected clip to the end of the latest, as an
        undo step, named after the clip when there is only one, otherwise "Region 01" and so on.
        False with no clip selected. */
    bool addRegionFromSelectedClips();

    /** Moves the cursor to the nearest marker or region edge after it (or before it). Returns
        false when there is none. */
    bool goToMarker (bool forwards);

    /** Makes the time range run from the marker (or region edge) at or before the cursor to the
        next one after it, or to the end of the last clip. False when there is no such range. */
    bool selectBetweenMarkers();
    bool selectRegionAtCursor();

    /** Selects the region after (or before) the one the time range starts at, or the cursor, and
        scrolls to it; false when there is none. */
    bool selectAdjacentRegion (bool forwards);

    /** Adds a marker every step frames through the time selection, or the whole session, as one
        undo step; returns how many were added (see MarkerEdits::addAtIntervals). */
    int addMarkersAtIntervals (torq::int64 step);

    /** Turns the session's point markers into regions up to the next one, or the end of the last
        clip, as one undo step; returns how many were turned (see MarkerEdits::regionsFromPoints). */
    int regionsFromMarkers();

    /** Renames the session's markers in sequence as one undo step (see MarkerEdits::renameInSequence). */
    bool renameMarkersInSequence (const torq::String& base);

    /** The selected track (the one last clicked), or -1. */
    int getSelectedTrack() const;

    /** The selected track's id, or 0. */
    torq::uint32 getSelectedTrackId() const noexcept { return selectedTrackId; }

    /** Selects the track or bus with this id (as a click on its header does). */
    void selectTrackWithId (torq::uint32 trackId);
    torq::uint32 getSelectedClip() const noexcept { return selectedClip; }

    /** Puts one of a clip's takes in use (from loop recording), as one undo step. A right-click
        on a clip with takes offers them. */
    void chooseTake (torq::uint32 clipId, int index);

    /** Shows or hides a track's take lanes: one row per take under its lane, each clip's takes
        drawn there. Dragging across a take lane comps that range of the take into the clip
        (SessionEdits::compTake); clicking a take's name plays it throughout. */
    void setTakeLanesShown (torq::uint32 trackId, bool shown);
    bool areTakeLanesShown (torq::uint32 trackId) const   { return takeLanesShown.count (trackId) > 0; }

    /** Comps take `index` of a clip over session frames [start, end), or plays it throughout,
        each as one undo step. */
    void compTake (torq::uint32 clipId, int index, torq::int64 start, torq::int64 end);
    void playTakeThroughout (torq::uint32 clipId, int index);

    /** Asked to flatten a clip's comp into a take (MainComponent writes its file). */
    std::function<void (torq::uint32 clipId)> onFlattenComp;

    /** Every selected clip, in the session's order. getSelectedClip() is the one clicked last,
        which commands for a single clip (split, gain, takes) work on. */
    std::vector<torq::uint32> getSelectedClips() const;
    bool isClipSelected (torq::uint32 clipId) const  { return selectedClips.count (clipId) > 0; }
    void selectAllClips();         // audio and note clips on the shown tracks

    /** Selects every clip on the selected track; false with none selected. */
    bool selectClipsOnTrack();

    /** Selects every clip, on the shown tracks, that starts at or after the cursor. */
    void selectClipsAfterCursor();

    /** Selects every clip, on the shown tracks, that plays any part of the time range; false
        when there is no time range. */
    bool selectClipsInRange();

    /** Selects the region at the cursor as the time range and every clip playing part of it;
        false, changing nothing, when the cursor is in no region. */
    bool selectClipsInRegion();

    void deleteSelectedClip();     // every selected clip

    /** True when points of a shown envelope, or of a shown clip gain line, are selected (a click
        on a point selects it, Shift-click adds or removes one). */
    bool hasSelectedPoints() const;
    int getNumSelectedPoints() const;

    /** Removes the selected points, as one undo step; false, changing nothing, when none are. */
    bool deleteSelectedPoints();

    /** True when Edit > Cut, Copy and Delete act on the time range: one drawn with the Range tool
        or across the ruler, with no click on a clip, a point or an empty lane since. */
    bool hasRangeForEdits() const noexcept        { return rangeForEdits && ! timeSelection.isEmpty(); }

    /** Takes the time range out of each track with something in it, as the Ripple setting says:
        No Ripple clears it and leaves the time empty; Ripple Track closes the gap on those tracks;
        Ripple All Tracks takes the time out of the session, markers and all, as Delete Time does.
        With cutting, the clips in it are copied first, for Paste. One undo step ("Delete Range"
        or "Cut Range"). False, changing nothing, with no range or nothing in it. */
    bool deleteRange (bool cutting);

    /** Copies the clips in the time range, cut to it, for Paste (which places them as clips).
        False with no range or nothing in it. */
    bool copyRange();

    /** The selected clips, copied for pasting (their audio is shared, not duplicated), with
        where they are on the timeline and the tracks relative to each other. */
    bool copySelectedClip();
    bool cutSelectedClip();
    bool canPaste() const;

    /** Pastes the copied clips at the cursor, the topmost onto the selected track (or a new one)
        and the rest onto the tracks below, over what is there. Selects them and moves the cursor
        to their end, so pastes follow each other. */
    void pasteClip();

    /** Repeats the clip clicked last end to end up to the end of the time range, as one undo
        step. False when there is no such clip or the range doesn't end after it. */
    bool repeatSelectedClip();

    /** Places copies of the selected clips right after them, each on its own track, over what is
        there, and selects the copies. */
    void duplicateSelectedClip();

    /** Cuts every selected clip and note clip the cursor crosses, at the cursor, as one undo step
        (one clip alone at a zero crossing near it, when that is on). */
    void splitSelectedClip();

    /** Cuts every clip and note clip under a frame, on every track shown, as one undo step; all at
        the frame itself, so the tracks stay in line. Locked clips are left whole. False when
        there was none to cut. */
    bool splitAllTracksAt (torq::int64 frame);
    bool splitAllTracksAtCursor()                 { return splitAllTracksAt (cursor); }

    /** Moves the selected clips together, each on its own track, so that the earliest starts at
        the cursor, as one undo step. False when there are none, one is locked, or they are there. */
    bool moveSelectedClipsToCursor();

    /** Trims the selected clips the cursor is inside so they start (or end) at the cursor, as
        one undo step; locked clips and clips the cursor isn't inside stay as they are. Returns
        how many were trimmed. */
    int trimSelectedClipsToCursor (bool start);

    /** True when there are selected clips and every one is locked. */
    bool areSelectedClipsLocked() const;

    /** Locks (or unlocks) every selected clip as one undo step ("Lock Clip", "Unlock 2 Clips").
        Locked clips show a lock and can't be dragged, trimmed, faded, nudged, split or deleted
        until they are unlocked; see SessionEdits::setClipLocked. */
    void setSelectedClipsLocked (bool locked);

    /** True when there are selected clips and every one is muted. */
    bool areSelectedClipsMuted() const;

    /** Puts the selected clips on top of the others on their tracks, or under them, as one undo
        step: which part of an overlap is heard when the session layers its clips. */
    void restackSelectedClips (bool toFront);

    /** Whether the session layers overlapping clips (the top one heard) rather than mixing them;
        changing it is an undo step. */
    bool isLayeringClips() const                  { return shown().layerClips; }
    void setLayeringClips (bool);

    /** Mutes (or unmutes) every selected clip as one undo step ("Mute Clip", "Unmute 2 Clips").
        A muted clip is drawn grey and isn't heard, but can be edited as usual. */
    void setSelectedClipsMuted (bool muted);

    /** Gives every selected clip a colour from TrackColours::palette, or -1 for its track's, as
        one undo step ("Clip Colour"). Right-click a clip for its Colour menu. */
    void setSelectedClipsColour (int colour);

    /** Gives every selected clip's fade in (or out) a shape, as one undo step ("Fade In Shape",
        "Fade Out Shape"); locked clips keep theirs. Right-click a clip for its fade shape menus. */
    void setSelectedClipsFadeShape (bool fadeOut, FadeShape);

    /** Crossfades the selected audio clips (Crossfade Selected Clips): on each track, each selected
        clip with the next selected one that touches or overlaps it: clips that overlap over their
        whole overlap, clips that only touch over `seconds` centred where they meet; S-curve both sides (see SessionEdits::crossfadeClips), as one undo step. Returns
        why none could be, or an empty string. */
    torq::String crossfadeSelectedClips (double seconds);

    /** Where a crossfade shows on its track's lane: across its overlap, below the clips' title
        bars. Drag an edge to set its length about its join, the middle to move the join; empty
        when its track is hidden. */
    torq::Rectangle<int> crossfadeBounds (const SessionEdits::Crossfade&) const;

    /** A crossfade's right-click menu: Equal Gain, Equal Power, each side's shape, and Remove
        Crossfade, each one undo step. */
    torq::PopupMenu crossfadeMenu (const SessionEdits::Crossfade&);
    /** Makes two overlapping clips' whole overlap a crossfade (equal gain), selects both, and with
        thenEdit opens it in the crossfade editor; the reason it can't, or empty. */
    torq::String crossfadeOverlap (torq::uint32 out, torq::uint32 in, bool thenEdit);

    /** The crossfades Edit Crossfade... opens: those whose two clips are both selected, else
        those in the time selection. */
    std::vector<SessionEdits::Crossfade> selectedCrossfades() const;

    /** Groups the selected clips, so a click on one selects them all (to move or delete them
        together), or breaks up the groups they are in. Each is one undo step. */
    bool canGroupSelectedClips() const;
    bool areSelectedClipsGrouped() const;
    void groupSelectedClips();
    void ungroupSelectedClips();

    /** Selects a clip alone (and its track), puts the cursor at its start and scrolls it into
        view, keeping the zoom. False when there is no such clip. */
    bool showClip (torq::uint32 clipId);

    /** Shows (as showClip does) the clip after the selected one on its track, in time order, or
        the one before it. With no clip selected, the first clip starting at or after the cursor
        on the selected track, or the last starting before it. False when there is none. */
    bool selectAdjacentClip (bool forwards);

    /** Selects the shown track below the selected one (or above it), scrolling its lane into
        view; with none selected, the first (or last). False at the end. */
    bool selectAdjacentTrack (bool down);

    /** Puts the cursor at a marker (a region also becomes the time range, as clicking it in the
        marker lane does) and scrolls it into view, keeping the zoom. False when there is none. */
    bool showMarker (int index);

    /** Asks for a marker's new name; renaming is an undo step. */
    void renameMarker (int index);

    /** The Arranger strip, under the marker lane: drag along it to draw a section, drag a
        section to move it with everything in it (with Option, a copy), drag its edges to size
        it, double-click it to rename it; right-click for the rest. Each change is an undo step. */
    void renameSection (torq::uint32 id);
    void addSectionFromRange();               // a section over the time range
    bool isPlayingArrangement() const          { return shown().playArrangement; }
    void setPlayArrangement (bool on);
    bool flattenArrangement();

    /** Gives a marker (found by value) a palette colour, or -1 for the default, as an undo step
        ("Colour <name>"). False when it is gone or already has that colour. */
    bool setMarkerColour (const Marker&, int colour);

    /** Deletes a marker as an undo step ("Delete <name>"). False when there is none. */
    bool deleteMarker (int index);

    /** The track lanes' scroll position, in pixels from the top. */
    int getScrollY() const noexcept    { return scrollY; }
    void deleteSelectedTrack();

    /** Deletes a track, bus or folder as an undo step. A folder's tracks stay, out of any folder,
        unless withItsTracks. */
    void deleteTrack (torq::uint32 trackId, bool withItsTracks = false);

    /** Duplicates the selected track as one undo step ("Duplicate Track") and selects the copy.
        Returns the copy's id (0 with none selected); its effects are the caller's to copy. */
    torq::uint32 duplicateSelectedTrack();

    /** Closes the gaps between the selected track's clips (SessionEdits::closeGaps) as one undo
        step ("Close Gaps"). False when nothing moved. */
    bool closeGapsOnSelectedTrack();

    /** Moves each selected clip so it starts on the nearest line of the grid snapping uses (beats
        or bars in bars and beats, else the ruler's marks), as one undo step ("Quantize Clip",
        "Quantize 3 Clips"). Locked clips stay. Returns how many moved. */
    int quantizeSelectedClips();

    /** On the selected note clips' notes, each as one undo step: moved up or down by semitones
        ("Transpose Notes"); given a velocity (1 to 127) or, with `to` 0, scaled ("Note
        Velocity"); their starts moved to the nearest line of the beat divided by `division`
        ("Quantize Notes"), the beats the tempo map's. Each returns how many clips changed. */
    int transposeSelectedNotes (int semitones);
    int setSelectedNotesVelocity (int to, double scale);
    int quantizeSelectedNotes (int division);
    int quantizeSelectedNotes (const NoteQuantize&);   ///< with swing, strength and lengths

    /** Clears the time range on every track (SessionEdits::clearTime) as one undo step ("Clear
        Range"). False with no range or nothing there. */
    bool clearTimeSelection();

    /** Takes the time range out of the session (SessionEdits::deleteTime) as one undo step
        ("Delete Time"), then puts the cursor at its start with no range. False with no range or
        nothing changed. */
    bool deleteTimeSelection();

    /** Puts as much empty time as the range is long in at its start (SessionEdits::insertTime),
        as one undo step ("Insert Time"). The range then covers the new time. False with no range
        or nothing changed. */
    bool insertTimeAtSelection();

    /** Copies the time range from every track (SessionEdits::copyTime) for pasting as time.
        False with no range. */
    bool copyTimeSelection();

    /** Copies the time range, then deletes it as Delete Time does, as one undo step ("Cut
        Time"). False with no range. */
    bool cutTimeSelection();

    /** True when copied time can be pasted: there is some, from a session at this one's rate. */
    bool canPasteTime() const;

    /** Puts the copied time in at the cursor (SessionEdits::pasteTime) as one undo step ("Paste
        Time"), selects it as the time range and moves the cursor to its end, so pastes follow
        each other. */
    bool pasteTime();

    /** Puts a copy of the time range (clips, envelopes and markers on every track) in right
        after it, moving what follows on, as one undo step ("Duplicate Time"); the copy becomes
        the time range, so doing it again repeats it once more. Leaves the copied time as it was.
        False without a time range. */
    bool duplicateTimeSelection();

    /** Hides a track or bus from the lanes (it still plays, and stays in the mixer) or shows it
        again, as an undo step ("Hide Track", "Show Track"). Right-click a header to hide it. */
    void setTrackHidden (torq::uint32 trackId, bool hidden);

    /** Shows every hidden track again, as one undo step. False when none was hidden. */
    bool showAllTracks();

    /** Adds a folder as an undo step ("Add Folder"): above the selected track or bus, with it
        inside, or at the end when a folder or nothing is selected. Returns its id. */
    torq::uint32 addFolder();

    /** The same with this track or bus inside (0: an empty one at the end). */
    torq::uint32 addFolderAround (torq::uint32 trackId);

    /** Collapses a folder, leaving its members out of the lanes (they still play), or expands
        it, as an undo step. A click on a folder header's triangle does this. */
    void setFolderCollapsed (torq::uint32 folderId, bool collapsed);
    void setPatternTrackCollapsed (torq::uint32 patternTrackId, bool collapsed);

    /** Puts a track or bus in a folder (0: out of any) as an undo step. Right-click a header. */
    void setTrackFolder (torq::uint32 trackId, torq::uint32 folderId);

    /** Adds a VCA fader at the end, with a track or bus joining it (0: none), as one undo step. */
    torq::uint32 addVca (torq::uint32 joining);
    void setTrackVca (torq::uint32 trackId, torq::uint32 vcaId);

    /** An external instrument: the track's notes out of a MIDI port (empty: none), on a channel
        (0: the clips' own), sent offsetMs from the audio. Each an undo step. */
    void setTrackMidiOut (torq::uint32 trackId, const torq::String& port, const torq::String& name);
    void setTrackMidiOutChannel (torq::uint32 trackId, int channel);
    void setTrackMidiOutOffset (torq::uint32 trackId, double offsetMs);
    void askMidiOutOffset (torq::uint32 trackId);

    /** The track plays the MIDI another track's plug-ins put out (0: none), as an undo step. */
    void setTrackMidiFrom (torq::uint32 trackId, torq::uint32 fromId);

    /** Sets a track's or bus's note (empty to clear it) as an undo step ("Track Note"). Right-
        click a header and choose Note... to type one; the header shows it as its tooltip. */
    void setTrackNote (torq::uint32 trackId, const torq::String& note);

    /** The grid point after a frame (or before it): the ruler's beats in bars and beats, otherwise
        its marks in seconds, at the current zoom. Never before 0. */
    torq::int64 gridStepFrom (torq::int64 frame, bool later) const;

    /** Moves the selected clips together so that the one clicked last starts on the next grid
        point (or the one before), as an undo step that a run of nudges shares; with no clip
        selected, moves the cursor to it. */
    void nudge (bool later);

    /** Gives a track or bus a colour from TrackColours::palette, or -1 for the automatic one, as
        an undo step. Right-click a header for its Colour menu. */
    void setTrackColour (torq::uint32 trackId, int colour);

    /** Puts a track or bus in a group (1 to SessionTrack::maxGroups) or none (0), as an undo
        step. Right-click a header for its Group menu. */
    void setTrackGroup (torq::uint32 trackId, int group);
    void setTrackSoloSafe (torq::uint32 trackId, bool safe);

    /** Clears the solo (or mute) of every track, bus and folder, as one undo step ("Unsolo All",
        "Unmute All"). False when none was set. */
    bool clearAllSolos();
    bool clearAllMutes();
    void setTrackMute (torq::uint32 trackId, bool mute);
    void setTrackSolo (torq::uint32 trackId, bool solo, bool exclusive = false);
    void setTrackPolarityInverted (torq::uint32 trackId, bool inverted);

    /** Makes a track a 5.1 track or a stereo one, as an undo step ("5.1 Track" or "Stereo Track");
        nothing for a bus, folder or frozen track. */
    void setTrackFiveOne (torq::uint32 trackId, bool fiveOne);

    /** Makes the track stereo (2), 5.1 (6) or 7.1 (8), as one step to undo. */
    void setTrackChannels (torq::uint32 trackId, int channels);

    /** Moves a track or bus to another place in the list, as an undo step; it stays selected. */
    void moveTrack (int from, int to);

    /** Moves each header's meter on: an armed track shows its input, any other track or bus
        its level into the mix (after its volume and pan); a folder has none. Called 30 times a
        second; the level shown falls back over half a second. Each bar's highest peak holds for
        1.5 s, then falls back too; a light on top stays on once a peak reaches 0 dB, until the
        meter is clicked. */
    void updateHeaderMeters();
    float getHeaderLevel (torq::uint32 trackId, int channel) const;
    float getHeaderHold (torq::uint32 trackId, int channel) const;
    bool hasHeaderClipped (torq::uint32 trackId) const;
    void clearHeaderClips (torq::uint32 trackId = 0);
    bool isHeaderShowingInput (torq::uint32 trackId) const;

    /** Where a header dragged from `from` lands on the track at `to`, which also decides its
        folder. Onto a folder's header, a track or bus goes in it, just below it ("Move to
        Folder"); onto its own folder's header, it comes out, just above it ("Take Out of
        Folder"). Onto a track, it moves there and takes that track's folder, or none, so it can
        be dragged out of a folder or into one by its tracks. A folder just moves (moveTrack). */
    void dropTrack (int from, int to);
    bool dropsIntoFolder (int from, int to) const;

    bool isSnapping() const noexcept              { return snapping; }

    /** With this on, splits and dragged clip edges move to the nearest zero crossing of the
        clip's audio, up to zeroCrossingReach seconds away, so the cut doesn't click. */
    bool isFindingZeroCrossings() const noexcept  { return zeroCrossings; }
    void setFindingZeroCrossings (bool on)        { zeroCrossings = on; }
    static constexpr double zeroCrossingReach = 0.005;
    void setSnapping (bool on)                    { snapping = on; }

    /** How deleting or cutting clips closes the time they leave (Multitrack > Ripple). */
    void setRipple (SessionEdits::Ripple r)       { ripple = r; }
    SessionEdits::Ripple getRipple() const noexcept { return ripple; }
    bool isCrossfading() const noexcept           { return crossfading; }

    /** Bars and beats: the ruler counts bars and beats of the session's tempo, the lanes show
        its grid, and snapping goes to its beats (or bars, zoomed out) instead of the ruler's
        seconds. Kept with the session (SessionState::barsAndBeats). */
    void setShowBars (bool show);
    bool isShowingBars() const noexcept           { return shown().barsAndBeats; }

    /** The grid snapping uses in bars and beats, as Cubase's: Auto follows the zoom (beats, or
        bars when zoomed out), the others hold at any zoom. The lanes draw it while its lines are
        far enough apart to see. */
    enum class GridSize { automatic, bar, beat, eighth, sixteenth, thirtySecond, eighthTriplet, sixteenthTriplet };
    static torq::StringArray gridSizeNames();     // in GridSize order: "Auto", "Bar", "1/4", ...
    void setGridSize (GridSize);
    GridSize getGridSize() const noexcept         { return gridSize; }

    /** The grid snapping goes to in bars and beats: the grid size's, or Auto's at this zoom. */
    Metronome::Grid snapGrid() const;

    /** The lines the lanes draw behind the clips across the shown time, left to right. In bars
        and beats: each bar's, each beat's and the snap grid's lines between beats (the ruler's
        marks while those would be closer than 6 pixels). In time: the ruler's ticks. */
    enum class GridLine { bar, beat, division, time };
    std::vector<std::pair<float, GridLine>> laneGrid() const;

    /** How strongly a grid line is drawn: the alpha of Theme::overlay over a lane. */
    static float gridAlpha (GridLine) noexcept;

    /** The loop, drawn as a band along the top of the time ruler: a drag there draws a new one
        (snapping as other drags do), a drag inside moves it, and a drag at either end moves that
        end. Kept with the session (SessionState::loop). */
    torq::Range<torq::int64> getLoop() const noexcept { return loopPreview.has_value() ? *loopPreview : shown().loop; }

    /** Makes the loop the time range, or the selected clips' span when there is none; false,
        changing nothing, with neither. */
    bool setLoopFromSelection();
    void setLoopRange (torq::Range<torq::int64> range, bool enablePlayback = true);
    void clearLoop();

    /** Whether Loop Playback is on, so the band shows it (brighter when it is). */
    std::function<bool()> isLoopPlaybackOn;
    /** Called when the user draws or toggles a loop in the Loop strip so Loop Playback follows. */
    std::function<void (bool)> onSetLoopPlayback;
    static constexpr int loopStripHeight = 18;    // dedicated visible Loop strip along the top of the timeline

    /** With bars shown, the time as well, in a second row under the bar numbers. */
    void setShowTimeWithBars (bool show)          { timeWithBars = show; repaint(); }
    bool isShowingTimeWithBars() const noexcept   { return timeWithBars; }

    /** Shows each clip's gain line across its body, 0 dB half way up, for editing: a click on
        a line adds a point, dragging moves one, Alt-click removes it. Hidden, a clip with points
        still shows its line, fainter. */
    void setShowClipGain (bool show)              { showClipGain = show; repaint(); }
    bool isShowingClipGain() const noexcept       { return showClipGain; }
    void setCrossfading (bool on)                 { crossfading = on; }

    /** Automation modes (AutomationMode), each track's and bus's own: set in its A menu, the
        mixer or Multitrack > Automation, kept out of undo. In Touch, Latch or Write a track's
        volume and pan controls stay live while playing, even when automated, and moving one
        writes into its envelope (heard as it is written); so does turning a control in one of
        its effects' windows. Several tracks write at once, a pass each. */
    bool isWritingAutomation() const;                        ///< any track or bus writes
    bool isWritingAutomation (torq::uint32 trackId) const;   ///< this one writes

    /** Write Automation: every track and bus to Touch, or those that write back to Read. */
    void setWritingAutomation (bool);
    void setAutomationMode (torq::uint32 trackId, AutomationMode);   ///< 0: every track and bus

    /** A pass of automation: a control's values at play positions as it moves. Each call puts
        the passes so far into the session; the first call of a pass is an undo step, and the
        rest merge into it. When a pass ends, the envelope goes back to what it had over
        returnSeconds. A position before the pass's last ends it (playback jumped). */
    static constexpr double returnSeconds = 0.1;
    void startAutomationPass (torq::uint32 trackId, const AutomationTarget&, torq::int64 frame, float value);
    void continueAutomationPass (torq::uint32 trackId, const AutomationTarget&, torq::int64 frame, float value);

    /** A pass that writes several of a track's envelopes at once (the surround pad's x and y),
        one value for each, in the same order; undone as one step. Continuing it with some of
        them moves those, and the others hold. */
    void startAutomationPass (torq::uint32 trackId, const std::vector<AutomationTarget>&, torq::int64 frame, const std::vector<float>& values);
    void continueAutomationPass (torq::uint32 trackId, const std::vector<AutomationTarget>&, torq::int64 frame, const std::vector<float>& values);

    /** The control was let go. In Touch its pass ends; in Latch and Write it goes on, holding the
        last value, until playback stops. */
    void releaseAutomationPass (torq::uint32 trackId, const AutomationTarget&);

    /** Playback stopped: every pass ends. */
    void finishAutomationPasses();

    /** As the session plays, the frame heard: each pass holds its values on to here, and tracks
        in Write that aren't writing yet start, from startedAt when playback has just begun. The
        view's timer calls it. */
    void followPlay (torq::int64 frame, std::optional<torq::int64> startedAt);

    /** A track effect's parameter touched in its window, with the play position when the
        session is playing. Gestures start and release passes; values continue them. */
    void effectParameterTouched (const TrackEffects::ParameterTouch&, std::optional<torq::int64> playFrame);
    bool isAutomationPassUnderWay (torq::uint32 trackId, const AutomationTarget& p) const noexcept
    {
        return findPass (trackId, p) != nullptr;
    }

    /** The envelope shown over a track's lane, if any: volume, pan or an effect parameter. The
        one chosen in the track's A menu; without a choice, a track with automation shows it
        (volume first), unless it was hidden there. */
    std::optional<AutomationTarget> getShownEnvelope (torq::uint32 trackId) const;
    /** The automation menu's list of one plug-in's parameters, in its order: in sub-menus where the plug-in
        names groups (Torqwave Synth's oscillators and sections), each item's ID firstId + its index in
        targets, to which each one's target is added. */
    static torq::PopupMenu parameterMenu (torq::AudioPluginInstance&, torq::uint32 slotId, const SessionTrack&,
                                          const std::optional<AutomationTarget>& showing, int firstId, std::vector<AutomationTarget>& targets,
                                          std::function<void (const AutomationTarget&)> onChoose = {});

    /** Automation menu for a track (mode, show/hide/clear volume, pan, 3D surround, and plug-in envelopes).
        Shown from the track's A button as well as track header and track lane right-click context menus. */
    torq::PopupMenu automationMenuFor (torq::uint32 trackId);

    /** 3D Spatial menu for a track (enable 3D Spatial master, route to 7.1.2 Bed vs 3D Object, stereo pair,
        binaural room distance, and open the Spatial Monitor panel). */
    torq::PopupMenu spatialMenuFor (torq::uint32 trackId);

    /** True when a track has automation that plays: volume, pan or surround envelopes, or an
        envelope of an effect (or instrument) still on it. Lights its A button. */
    bool hasLiveAutomation (const SessionTrack&) const;
    void showEnvelope (torq::uint32 trackId, std::optional<AutomationTarget>);

    void zoomIn();
    void zoomOut();
    void zoomToFit();

    /** The default height of track lanes (and headers), from minLaneHeight to maxLaneHeight;
        trackHeight to start with. Individual tracks can also be resized independently via
        setTrackHeight (or by dragging a track header's bottom edge; Shift-drag resizes all). */
    int getLaneHeight() const noexcept               { return laneHeight; }
    void setLaneHeight (int);
    int getTrackHeight (torq::uint32 trackId) const noexcept;
    void setTrackHeight (torq::uint32 trackId, int height);
    void resetTrackHeight (torq::uint32 trackId);
    std::function<void (int height)> onLaneHeightChanged;

    static constexpr int minLaneHeight = 40, maxLaneHeight = 312, laneHeightStep = 24;

    /** The width of the track list on the left, from headerWidth (to start with) to
        maxListWidth: dragged by the edge between it and the lanes. onListWidthChanged is
        called when such a drag ends, to keep the width. */
    int getListWidth() const noexcept                { return listWidth; }
    void setListWidth (int);
    std::function<void (int width)> onListWidthChanged;
    static constexpr int maxListWidth = 600;

    /** Fills the timeline with a range of the session, with a small margin either side. */
    void zoomToRange (torq::Range<torq::int64>);

    /** The session frames the timeline shows, from its left edge to its right. */
    torq::Range<double> getVisibleFrames() const;

    /** Makes the timeline show these session frames, from its left edge to its right (as far as
        the zoom's limits allow). */
    void showFrames (torq::Range<double>);

    /** Scrolls the lanes so they start at this session frame, keeping the zoom. */
    void scrollTo (double startFrame);

    /** Where the view is in the session, and putting it back there (a place with no zoom kept
        leaves the zoom and scroll as they are; a selected track no longer there is not selected). */
    SessionPlace getPlace() const;
    void setPlace (const SessionPlace&);

    void paint (torq::Graphics&) override;
    void resized() override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseMove (const torq::MouseEvent&) override;
    void mouseExit (const torq::MouseEvent&) override;
    void modifierKeysChanged (const torq::ModifierKeys&) override;

    /** The pointer over an envelope or clip gain point while Option is held (a click deletes it). */
    static const torq::MouseCursor& getDeletePointCursor();
    void mouseDoubleClick (const torq::MouseEvent&) override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;
    void mouseMagnify (const torq::MouseEvent&, float scaleFactor) override;

    bool isInterestedInFileDrag (const torq::StringArray&) override;
    void filesDropped (const torq::StringArray&, int x, int y) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    /** How much a clip's gain changes for each pixel it is Command-dragged. */
    static constexpr float clipGainPerPixel = 0.25f;

    static constexpr int headerWidth = 220, timeRulerHeight = 40, markerLaneHeight = 16, arrangerHeight = 18,
                         arrangerTop = timeRulerHeight + markerLaneHeight, rulerHeight = arrangerTop + arrangerHeight, trackHeight = 104;

private:
    class TrackHeader;
    class SendsPanel;
    class TrackFxPanel;

    enum class Drag { none, range, move, trimStart, trimEnd, fadeIn, fadeOut, envelopePoint, marker, clipGain, clipGainPoint, scrub,
                      stretchStart, stretchEnd, moveNotes, trimNotesStart, trimNotesEnd, stretchNotesStart, stretchNotesEnd, drawNotes, rubberBand, listWidth,
                      loopNew, loopMove, loopStart, loopEnd, compTake, sectionNew, sectionMove, sectionStart, sectionEnd, warpMarker,
                      crossfadeLength, crossfadeMove, brushPattern };

    /** The crossfade under p with the Select tool, neither of its clips locked, and what a press
        there does: near an edge it sets the length, elsewhere it moves the join. */
    std::optional<std::pair<SessionEdits::Crossfade, Drag>> crossfadeDragAt (torq::Point<int> p) const;
    // Two clips overlapping under the point without a crossfade (Select tool), out and in.
    std::optional<std::pair<torq::uint32, torq::uint32>> overlapAt (torq::Point<int> p) const;
    SessionEdits::Crossfade dragCrossfade;     // the crossfade being dragged, as it was

    /** A following clip's warp marker under p (its handle, just under the title bar): the clip and the marker's place. */
    std::optional<std::pair<torq::uint32, int>> warpMarkerAt (torq::Point<int> p) const;

    /** Where a following clip's warp marker plays, as a session frame. */
    torq::int64 warpMarkerFrame (const SessionClip&, const SessionClip::WarpMarker&) const;

    /** The clip menu's Tempo submenu, for a clip that follows the tempo or could. */
    torq::PopupMenu tempoMenu (const SessionClip&);
    void askClipTempo (torq::uint32 clipId);   // Set Clip Tempo...: typed, from its name or the audio
    torq::uint32 dragWarpClip = 0;             // the clip whose marker is being dragged, which marker, and the clip's anchor (beats)
    int dragWarp = -1;
    double dragWarpAnchor = 0.0;

    /** What a press at p in the loop strip does: a new loop, or moving the loop or one of its ends. */
    Drag loopDragAt (torq::Point<int> p) const;

    /** Where a time range's or the loop's edge goes for the mouse at frame: counting in bars, onto
        the grid (the nearest line, as in Cubase), or a nearby clip edge or marker; else as snapped(). */
    torq::int64 snappedToGrid (torq::int64 frame) const;
    int listWidth = headerWidth;
    int preferredListWidth = headerWidth;
    bool overListEdge (torq::Point<int> p) const noexcept   { return p.x >= listWidth - 3 && p.x < listWidth + 4; }
    Tool tool = Tool::select;
    torq::Point<int> rubberStart;             // where a rubber band began
    torq::Rectangle<int> rubberBand;          // the band so far (empty between drags)
    std::set<torq::uint32> rubberClips, rubberNoteClips;   // the selection as the band began (Shift keeps it)
    torq::int64 drawStart = 0, drawEnd = 0;   // while drawing a note clip: the frames it would span
    int drawTrack = -1;                       // the track it would go on (past the last: a new one)
    torq::Range<torq::int64> stretchTo;   // while Option-dragging a clip's edge: where it would play, stretched
    torq::uint32 patternBrushId = 0;      // Pattern Brush mode: stamps linked pattern clips on click/drag
    int brushTrack = -1;
    torq::int64 brushLastFrame = -1;
    torq::uint32 patternDropId = 0;       // live ghost preview while dragging a pattern from PatternPickerView
    int patternDropTrack = -1;
    torq::int64 patternDropFrame = 0;

    /** A point of a clip's gain line, or a place on it. */
    struct ClipGainHit
    {
        int track = -1, clip = -1;         // indices
        int point = -1;                    // -1: on the line between points
    };

    /** A point of a shown envelope, or a place on its line. */
    struct EnvelopeHit
    {
        int track = -1;
        AutomationTarget parameter;
        int point = -1;                    // -1: on the line between points
    };

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void scrollBarMoved (torq::ScrollBar*, double newRangeStart) override;
    void timerCallback() override;

    const SessionState& shown() const             { return preview.has_value() ? *preview : *state; }
    bool moveSelectedClips (torq::int64 delta, const torq::String& description, bool merge);
    void selectClipsWhere (const std::function<bool (const SessionTrack&, const SessionClip&)>& wanted,
                           const std::function<bool (const SessionTrack&, const NoteClip&)>& wantedNotes);

    /** Fills dragGroup and dragNoteGroup with the other selected clips, which move with the one
        dragged (exceptClip or exceptNoteClip, whichever was clicked). */
    void gatherDragGroups (torq::uint32 exceptClip, torq::uint32 exceptNoteClip);
    void setSelectedClipsFlag (bool (*set) (SessionState&, torq::uint32, bool), bool on, const torq::String& verb);
    void rebuildHeaders();
    void layoutHeaders();
    void updateScrollBars();
    void setView (double start, double framesPerPixel);
    void zoomAround (float x, double factor);

    torq::Rectangle<int> timelineArea() const;
    int laneTop (int track) const;
    int trackAt (int y) const;
    int rowOf (int track) const;    // its lane's place among the shown tracks
    int trackY (int track) const;   // the top of its lane below the ruler, unscrolled: the shown tracks above, with their take lanes
    int takeLaneCount (int track) const;   // the take lanes shown under it: its most takes, when shown
    int laneHeightOf (int track) const noexcept;
    int takeLaneHeight() const noexcept   { return torq::jmax (minLaneHeight / 2, laneHeight / 2); }
    torq::Rectangle<int> takeLaneBounds (int track, int take, const SessionClip&) const;
    torq::Rectangle<int> takeNameBounds (int track, int take, const SessionClip&) const;   // the take's name, at the left of its lane
    std::optional<std::pair<std::pair<int, int>, int>> takeLaneAt (torq::Point<int>) const;   // (track, clip) and take under p
    void drawTakeLanes (torq::Graphics&, int track) const;
    void drawWaveform (torq::Graphics&, torq::Rectangle<int> body, int track, const SessionClip&, int take, torq::Colour) const;
    float xForFrame (torq::int64 frame) const;
    torq::int64 frameForX (float x) const;
    torq::Rectangle<int> clipBounds (int track, const SessionClip&) const;
    std::optional<std::pair<int, int>> clipAt (torq::Point<int>) const;
    torq::Rectangle<int> noteClipBounds (int track, const NoteClip&) const;
    std::optional<std::pair<int, int>> noteClipAt (torq::Point<int>) const;
    void drawNoteClip (torq::Graphics&, int track, const NoteClip&) const;
    void drawPatternChannelPreview (torq::Graphics&, int track, const SessionTrack&, const NoteClip& patClip,
                                    const SessionPattern&, const PatternChannel&) const;
    std::optional<std::pair<torq::uint32, torq::uint32>> mirroredPatternAt (torq::Point<int>) const;

    /** The fade handle under p, on the clip it belongs to: Drag::fadeIn, Drag::fadeOut or Drag::none. */
    Drag fadeHandleAt (torq::Point<int> p, int track, const SessionClip&) const;
    torq::Rectangle<float> fadeHandle (int track, const SessionClip&, bool fadeOut) const;

    std::optional<EnvelopeHit> envelopeAt (torq::Point<int>) const;
    std::optional<ClipGainHit> clipGainAt (torq::Point<int>) const;
    torq::Rectangle<float> clipGainArea (int track, const SessionClip&) const;
    torq::int64 clipAudioFrameForX (const SessionClip&, float x) const;
    void drawClipGain (torq::Graphics&, int track, const SessionClip&) const;
    float yForValue (int track, const AutomationTarget&, float value) const;
    float valueForY (int track, const AutomationTarget&, float y) const;
    void drawEnvelope (torq::Graphics&, int track, const AutomationTarget&) const;

    /** The effect parameter an envelope targets, or null when its effect has left the chain. */
    torq::AudioProcessorParameter* findEffectParameter (torq::uint32 trackId, const AutomationTarget&) const;

    /** Where an envelope's line is at a frame: its value, or with no points, the value now in
        charge (the track's setting, or the effect parameter's current value). */
    float lineValueAt (const SessionTrack&, const AutomationTarget&, torq::int64 frame) const;

    /** The ruler's mark spacing in seconds at the current zoom. */
    double rulerTick() const;

    /** A dragged frame, snapped when snapping is on. The cursor and time range count unless
        they are what is being dragged. */
    torq::int64 snapped (torq::int64 frame, torq::uint32 ignoreClip = 0, bool toCursorAndRange = true) const;

    /** In bars and beats: beats between ruler labels, and between marks (the snap grid). */
    std::pair<Metronome::Grid, Metronome::Grid> rulerBeats() const;
    void drawBarsRuler (torq::Graphics&, torq::Rectangle<int> area) const;
    SessionSnap::Targets snapTargets (torq::uint32 ignoreClip, bool toCursorAndRange) const;
    torq::int64 snapTolerance() const;

    void drawRuler (torq::Graphics&, torq::Rectangle<int>) const;
    void drawTimeRuler (torq::Graphics&, torq::Rectangle<int> area) const;

    /** The marker (or region) under p in the marker lane, or -1. Point markers win, then the
        shortest region, so nested regions stay reachable. */
    int markerAt (torq::Point<int>) const;
    void drawMarkers (torq::Graphics&, torq::Rectangle<int> area) const;
    void askForTrackNote (torq::uint32 trackId);
    void showMarkerMenu (int index);
    torq::uint32 sectionAt (torq::Point<int>) const;
    void drawArranger (torq::Graphics&, torq::Rectangle<int> area) const;
    void showSectionMenu (torq::uint32 id);
    torq::PopupMenu arrangerMenu();   // the strip's items: a section from the range, the chain, playing and flattening it
    void askToInsertBars (torq::uint32 id);
    bool editSession (const torq::String& description, const std::function<bool (SessionState&)>& edit);
    void drawClip (torq::Graphics&, int track, const SessionClip&) const;
    void selectTrack (int track, bool preserveClipSelection = false);
    void scrollToTrack (int track);    // its lane in view
    void selectClip (torq::uint32 clipId, bool adding);   // adding: Shift-click, which toggles it

    /** Removes a clip or note clip, adding where it was to spans; false when it stays (locked). */
    bool removeClipKeepingSpan (SessionState&, torq::uint32 clipId, std::vector<SessionEdits::RemovedSpan>&);
    bool removeNoteClipKeepingSpan (SessionState&, torq::uint32 clipId, std::vector<SessionEdits::RemovedSpan>&);
    void showInputMenu (torq::uint32 trackId, torq::Component& target);
    torq::PopupMenu instrumentMenuFor (torq::uint32 trackId);   // choose, swap, open or remove the track's instrument
    /** Add Track, Add Instrument Track (a submenu of instruments), Add Bus, Add Folder (with
        trackId inside, when it is a track or bus). */
    void addTrackItems (torq::PopupMenu&, torq::uint32 trackId = 0);
    void showSends (torq::uint32 trackId, torq::Component& target);
    torq::Component::SafePointer<torq::CallOutBox> activeSendsBox;
    torq::Component::SafePointer<torq::CallOutBox> activeEffectsBox;
    void showAutomationMenu (torq::uint32 trackId, torq::Component& target);
    void showClipMenu (torq::uint32 clipId, torq::PopupMenu first = {});   // first: items put at its top
    void editTrack (torq::uint32 trackId, const torq::String& description, bool merge,
                    const std::function<void (SessionTrack&)>& change);

    AudioEngine& engine;
    Session::State state;
    std::optional<SessionState> preview;   // the session as it would be after the drag under way

    double framesPerPixel = 1000.0, viewStart = 0.0;
    int laneHeight = trackHeight;
    std::unordered_map<torq::uint32, int> trackHeights;
    double wheelHeightAccum = 0.0;
    int scrollY = 0;
    double wheelScrollAccumY = 0.0;
    torq::int64 cursor = 0;
    torq::uint32 selectedClip = 0, selectedTrackId = 0;
    std::set<torq::uint32> selectedClips;  // selectedClip among them
    torq::uint32 selectedNoteClip = 0;
    SessionEdits::Ripple ripple = SessionEdits::Ripple::off;   // what deleting clips does to the time they leave
    std::set<torq::uint32> selectedNoteClips;  // selectedNoteClip among them
    bool lastPickedNotes = false;          // the clip clicked last was a note clip
    NoteClip dragNoteClip;                 // the note clip being moved or trimmed, as it was
    std::vector<std::pair<int, NoteClip>> copiedNoteClips;   // copied in place of audio clips, with their tracks counted from the topmost
    std::vector<std::pair<int, SessionClip>> copiedClips;   // with their tracks counted from the topmost
    double copiedRate = 0.0;               // the session rate the copied clips were at
    SessionTime copiedTime;
    std::set<torq::uint32> armed;
    bool timeWithBars = false;
    std::optional<torq::Range<torq::int64>> loopPreview;   // the loop as a drag in the strip has it
    std::optional<torq::Range<torq::int64>> loopHoverRange; // hovered 1-bar slot in empty Loop strip
    torq::int64 loopGrab = 0;                              // a moved loop: the frame grabbed, from its start
    bool loopDragMoved = false;                            // true once a loop drag moved past a click
    bool loopDragFromBarRuler = false;                     // true when drag started on the bar numbers ruler
    torq::uint32 dragSection = 0;                          // the section being moved or sized
    std::optional<torq::Range<torq::int64>> sectionPreview;   // a section being drawn or sized, or where a moved one lands
    bool sectionCopy = false;                              // a section drag with Option: a copy
    bool showClipGain = false;
    std::set<torq::uint32> takeLanesShown;   // tracks showing their take lanes
    int dragTake = 0;                        // the take being swiped into a comp
    torq::Range<torq::int64> timeSelection, recording;

    Drag drag = Drag::none;
    torq::int64 dragFrame = 0;             // frame under the mouse when the drag began (or the range's anchor)
    SessionClip dragClip;                  // the clip as it was
    std::vector<SessionClip> dragGroup;    // the other selected clips being moved with it, as they were
    std::vector<NoteClip> dragNoteGroup;   // the other selected note clips, moving with the dragged clip
    int trackDropIndex = -1;               // where a track whose header is being dragged would go
    int dragMarker = -1;                   // the marker being dragged, and the frames from its start to the mouse
    torq::int64 dragMarkerGrab = 0;
    int dragTrack = 0;
    EnvelopeHit dragEnvelope;              // the point being dragged
    Envelope dragEnvelopeBase;             // its envelope, with the point, as the drag began
    ClipGainHit dragClipGain;              // the clip gain point being dragged, its line as it began in dragEnvelopeBase
    torq::String dragDescription;          // the undo step a drag makes
    std::vector<torq::uint32> copiedByDrag, copiedNotesByDrag;   // the copies an Option-drag is making

    /** The session as it was, with copies of the dragged clips where moved (the move's result) has
        them; fills copiedByDrag and copiedNotesByDrag with their ids. */
    SessionState withDragCopies (const SessionState& moved);

    GridSize gridSize = GridSize::automatic;
    bool snapping = true, crossfading = true, zeroCrossings = false;
    torq::int64 toZeroCrossing (const SessionClip&, torq::int64 frame) const;

    struct AutomationPass
    {
        torq::uint32 trackId = 0;
        AutomationMode mode = AutomationMode::touch;
        std::vector<AutomationTarget> parameters;
        std::vector<Envelope> before;                       // each parameter's envelope as the pass began
        std::vector<std::vector<AutomationPoint>> points;   // each parameter's
    };

    std::vector<AutomationPass> passes;
    torq::String passStep;                                  // the undo step the passes write into
    bool controlsFollowPlay = false, wasPlaying = false;

    const AutomationPass* findPass (torq::uint32 trackId, const AutomationTarget&) const noexcept;
    void endPass (size_t index);
    void applyAutomationPasses (const torq::String& newStep);
    void holdPasses (torq::int64 frame);

    /** Where automated controls show their envelope's value: the play position while the session
        plays, otherwise the cursor. */
    torq::int64 controlFrame() const;
    std::map<torq::uint32, AutomationTarget> shownEnvelopes;   // chosen in the A menu
    std::set<torq::uint32> hiddenEnvelopes;                    // hidden there: automation stays out of sight

    /** Selected points, all on one line: a track's envelope, or a clip's gain line (clipId set).
        Kept by time and value, so a selection that no longer matches a point removes nothing. */
    struct PointSelection
    {
        torq::uint32 trackId = 0, clipId = 0;
        AutomationTarget parameter;
        std::vector<AutomationPoint> points;

        bool isOn (torq::uint32 track, const AutomationTarget& p, torq::uint32 clip) const
        {
            return clip != 0 ? clipId == clip : clipId == 0 && trackId == track && parameter == p;
        }

        bool contains (const AutomationPoint& point) const
        {
            return std::find (points.begin(), points.end(), point) != points.end();
        }
    };

    std::optional<PointSelection> selectedPoints;
    bool rangeForEdits = false;   // see hasRangeForEdits

    /** Selects one point (dropping the clip selection), or with adding, adds it to the points
        selected on its line or takes it out. */
    void selectPoint (PointSelection line, const AutomationPoint&, bool adding);
    bool isPointSelected (torq::uint32 trackId, const AutomationTarget&, torq::uint32 clipId, const AutomationPoint&) const;

    torq::Component headerArea;
    std::vector<std::unique_ptr<TrackHeader>> headers;
    bool wasPlayingMeters = false;
    torq::ScrollBar hScroll { false }, vScroll { true };

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultitrackView)
};
