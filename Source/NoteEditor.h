#pragma once

#include <torq/TorqHeader.h>
#include "Session.h"
#include "DrumMaps.h"
#include "NoteTools.h"

/** The piano roll: the selected note clip's notes on a grid of pitch (a keyboard down the left,
    middle C marked) against time (the clip's length, a line at each repeat), edited by hand.

    A click on empty grid puts a note there (step entry): at the grid line at or before the mouse
    when snapping, as long as one grid step, at the velocity the slider shows. Dragging a note
    moves it in pitch and time (the time snapped), dragging its right edge changes its length;
    the selected notes move together; dragging the first repeat line sets the loop length. A
    click selects a note (Shift adds or takes it away), a
    drag on empty grid selects a box of them, Option-click removes one, Delete and Backspace
    remove the selected, Cmd-A selects all; the arrow keys move the selected notes a semitone
    or a grid step (Shift: an octave, or a quarter step). The velocity slider sets the selected
    notes'. A controller lane (the Lane choice: the mod wheel, the pitch bend or any CC) shows
    under the notes as a line over the timeline: a click puts a point there (snapped), dragging
    moves it, Option-click removes it; the lane's value is sent with the notes. The grid divides
    the beat at the clip's start by its choice, or is off. The time
    across is the notes' whole timeline: the part before the clip's start (its offset, after a
    trim or split) and the part past the pattern are washed out, as their notes don't play.

    It opens on the pattern's first repeat (the whole timeline when it doesn't repeat). Cmd-scroll
    or a pinch zooms the time around the mouse, the -, + and Fit buttons zoom it or show the whole
    timeline again, and the scroll bar under the notes (or a sideways or Shift-scroll) moves along
    it; Option-scroll makes the rows taller or shorter, and scrolling moves up and down the keys.

    The keyboard down the left plays: a click sounds its key until the mouse is let go, and a drag
    along it plays the keys it passes. A note sounds too while it is put in, clicked or dragged
    (at its new pitch as it moves).

    The Drums button shows the clip as a drum grid instead: a row for each sound of the track's
    drum map (General MIDI's unless the track has its own; notes outside the map get rows of
    their own at the bottom), a column for each grid step. A click on an empty step puts a note
    there, as long as a step, and a drag up or down from it sets its velocity; a click on a set
    step takes its notes away, a drag sets their velocity. The names down the left play their
    sound, and right-clicking one edits the map. Swing (on a grid of 1/2 or 1/4 beat) moves each
    pair's second line later, in both views, for the grid lines, snapping and the steps. Channel
    sets the MIDI channel the clip's notes and lanes go out on. Tools has the writing tools
    (chords, arpeggiate, humanize, fit to the key, scale lock, the key), and a right-click on a
    note or a set step sets its probability or velocity. Each change is handed back through `apply` as one undoable
    step; what sounds goes to `audition`. readClip gives what to show; the editor reads it ten
    times a second and redraws when it changed. */
class NoteEditor final : public torq::Component,
                         private torq::Timer,
                         private torq::ScrollBar::Listener
{
public:
    struct Shown
    {
        NoteClip clip;
        double sampleRate = 48000.0;
        double beatSeconds = 0.5;          // the session's beat at the clip's start
        torq::String trackName;
        bool hasInstrument = true;         // the track can play it
        bool drums = false;                // shown as a drum grid
        std::vector<DrumSound> drumMap = DrumSound::generalMidi();   // the track's sounds, top to bottom
        int beatsPerBar = 4;               // at the clip's start
        torq::String key;                  // the part's key ("A minor"), or empty: the tools guess it from the notes
        bool holdOver = false;             // notes may end up to a pass past the loop's end, held into the next (the Sequencer looping)
        std::vector<ClipNote> ghostNotes;  // notes from other instrument tracks shown faintly behind the active clip

        bool operator== (const Shown& o) const noexcept
        {
            return clip == o.clip && torq::exactlyEqual (sampleRate, o.sampleRate) && torq::exactlyEqual (beatSeconds, o.beatSeconds)
                && trackName == o.trackName && hasInstrument == o.hasInstrument && drums == o.drums && drumMap == o.drumMap
                && beatsPerBar == o.beatsPerBar && key == o.key && holdOver == o.holdOver && ghostNotes == o.ghostNotes;
        }
    };

    std::function<std::optional<Shown>()> readClip;
    std::function<void (const NoteClip&, const torq::String& description)> apply;
    std::function<void (int pitch, float velocity)> audition;   // a velocity of 0 ends the note
    std::function<void (bool drums)> showDrums;                  // the track's clips shown as a drum grid, or not
    std::function<void (const std::vector<DrumSound>&, const torq::String& description)> applyDrumMap;   // an empty map: General MIDI's
    std::function<void (const torq::String& key)> onKeyChosen;  // a key set in the Tools menu, for the part to keep
    std::function<std::pair<torq::uint32, int>()> readNoteIn;    // how many notes have come in from MIDI inputs, and the last one's pitch
    std::function<std::optional<torq::int64>()> readPlayhead;   // the frame playing (the clip's position's frames), none when stopped

    /** Where a frame of the clip's position falls on its notes' timeline, each pass of a loop
        on the same frames; none outside the clip. */
    static std::optional<torq::int64> timelineFrame (const NoteClip&, torq::int64 frame);

    NoteEditor();
    ~NoteEditor() override;

    /** Reads the clip again now (as the timer does). */
    void refresh();

    /** The clip as shown, edits under way included. */
    const std::optional<Shown>& getShown() const noexcept          { return shown; }
    const std::set<int>& getSelectedNotes() const noexcept         { return selected; }   // indices into the clip's notes

    /** Grid steps per beat: 1, 2, 4, 8, 16 or 32, or 0 for no grid. */
    void setGridDivision (int division);
    int getGridDivision() const noexcept                           { return gridDivision; }
    torq::int64 gridStepFrames() const noexcept;

    /** Swing on the grid, from 0.5 (straight) to NoteQuantize::maxSwing; it acts on a grid of 2 or 4 steps a beat. */
    void setSwing (double swing);
    double getSwing() const noexcept                               { return swing; }

    /** The grid's line k: its frame on the notes' timeline, swung. A drum grid's steps are its lines (a beat's quarters with the grid off). */
    torq::int64 lineFrame (torq::int64 k) const;

    /** The MIDI channel of the clip (1 to 16), set as one undoable step. */
    void setChannel (int channel);

    void setVelocity (float velocity);                             // for new notes, and the selected ones
    float getVelocity() const noexcept                             { return (float) velocitySlider.getValue() / 127.0f; }

    /** The note under a point (-1: none), and the point of a note's grid cell: pitch and frame. */
    int noteAt (torq::Point<float>) const;
    int pitchAt (float y) const;
    torq::int64 frameAt (float x) const;                           // frames of the notes' timeline, not snapped
    torq::int64 wholeLength() const noexcept;                      // the timeline: the clip's offset and length
    torq::Rectangle<float> noteBounds (const ClipNote&) const;
    torq::Rectangle<int> rollArea() const;

    /** The time shown: zoom is how many times the whole timeline the roll's width would hold
        (1: all of it, up to maxZoom), from viewStart, a frame of the notes' timeline. zoomAround
        keeps the frame under x where it is; fitTime shows all of it, showPattern the first repeat. */
    void zoomAround (float x, double factor);
    void setView (torq::int64 start, double zoom);
    void fitTime()                                                 { setView (0, 1.0); }
    void showPattern();
    double getZoom() const noexcept                                { return zoom; }

    /** The bottom row of the pitch roll. A clip shown anew (refresh() after showAnew()) is
        scrolled so its notes sit in the middle, again once the roll is laid out if it had no
        room when the clip came. */
    int getLowPitch() const noexcept                               { return lowPitch; }
    int getHighPitch() const;   // the top row shown

    /** The next refresh() shows its clip as a new one (scrolled to its notes, its first repeat,
        nothing selected), even when it has the same id as the one shown now: the Sequencer's
        clip keeps its id from one sequence to the next. */
    void showAnew()                                                { shown.reset(); }
    double maxZoom() const noexcept;
    torq::int64 getViewStart() const noexcept                      { return viewStart; }
    torq::int64 visibleLength() const noexcept;

    /** The rows' height in pixels, from minRowHeight to maxRowHeight (rowHeight to begin with). */
    void setRowHeight (int pixels);
    int getRowHeight() const noexcept                              { return rowPixels; }

    /** The drum grid: whether it is shown, its rows (the map's sounds, then the clip's other
        notes), its steps, a cell's bounds, the cell under a point ({-1, -1}: none) and the note in
        a cell (-1: none). */
    bool showingDrums() const noexcept                             { return ! scoreOnly && shown.has_value() && shown->drums; }

    /** Standard grand-staff notation view (treble + bass staves) and MusicXML 3.1 export. */
    void setShowScore (bool on);
    void setScoreOnlyMode (bool on);
    bool isScoreOnlyMode() const noexcept                          { return scoreOnly; }
    bool showingScore() const noexcept                             { return scoreOnly || (showScore && ! showingDrums()); }
    torq::String exportMusicXml (const torq::File&) const;
    std::vector<DrumSound> drumRows() const;
    int stepCount() const;
    torq::Rectangle<float> cellBounds (int row, int step) const;
    std::pair<int, int> cellAt (torq::Point<float>) const;
    int noteInCell (int row, int step) const;

    /** Changes the track's drum map as one undoable step (an empty map: General MIDI's). */
    void setDrumMap (const std::vector<DrumSound>&, const torq::String& description);

    /** Moves the clip's notes from General MIDI's keys to the map's kit (each sound's own key for
        the General MIDI drum it stands for), or back, as one undoable step; how many notes moved. */
    int remapNotes (bool toKit);

    /** How many of the clip's notes Remap Notes would move, to the kit or back. */
    int notesToRemap (bool toKit) const;

    /** Learning: the next note played on a MIDI input becomes a row's key. learn gives it one
        (as the timer does from readNoteIn); true if a row took it. */
    void startLearning (int row);
    bool isLearning() const noexcept                               { return learningRow >= 0; }
    bool learn (int pitch);

    /** Where the saved drum maps are kept (the user's own unless set, for the tests). */
    void setDrumMapStore (DrumMaps::Store* s)                      { mapStore = s; }

    void selectAll();
    void removeSelected();

    /** The writing tools (the Tools menu), each one undoable step on the selected notes (all of
        them with none selected): chords written from Roman numerals from the clip's start (in
        place of the notes, or added to them), the notes arpeggiated, humanized, or moved into
        the key. */
    torq::String writeChords (const torq::String& progression, double beatsEach, int octave, bool replace);
    void arpeggiate (const NoteTools::Arp&);
    void humanize (const NoteTools::Humanize&);
    void fitToScale();

    /** The chance each selected note plays on a pass (the right-click menu on a note or step). */
    void setProbability (float);
    void setRatchets (int count);
    void setMicroTiming (int offsetFrames);
    void applyGroove (const NoteTools::GrooveTemplate&, float strength = 1.0f);
    void setShowGhostNotes (bool show) noexcept                    { showGhostNotes = show; repaint(); }
    bool isShowingGhostNotes() const noexcept                      { return showGhostNotes; }

    /** The key the tools use: the one set, else the part's, else one guessed from the notes. */
    NoteTools::Scale getKey() const;
    void setKey (const NoteTools::Scale&);

    /** With the scale locked, notes put in, dragged or moved with the arrows stay in the key
        (the arrows step through it), and the rows outside it are shaded. */
    void setScaleLock (bool);
    bool isScaleLocked() const noexcept                            { return scaleLock; }

    /** The controller lane shown under the notes (ControllerLane::pitchBend, a CC, or -1 for none). */
    void setLane (int controller);
    int getLane() const noexcept                                   { return laneController; }
    torq::Rectangle<int> laneArea() const;                         // empty without a lane
    torq::int64 noteEndLimit() const noexcept;                     // the latest a note may end: the timeline's end, or a pass past it held over
    int lanePointAt (torq::Point<float>) const;                    // a point of the shown lane, or -1
    float laneValueAt (float y) const;
    float yForLaneValue (float value) const;

    void paint (torq::Graphics&) override;
    void resized() override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseMove (const torq::MouseEvent&) override;   // the resize cursor over a note's end
    void mouseExit (const torq::MouseEvent&) override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;
    void mouseMagnify (const torq::MouseEvent&, float scaleFactor) override;
    bool keyPressed (const torq::KeyPress&) override;

    static constexpr int keyboardWidth = 44, scoreClefWidth = 96, rowHeight = 12, topBar = 30, laneHeight = 72;
    static constexpr int drumNamesWidth = 130, drumRowHeight = 18;
    static constexpr int minRowHeight = 6, maxRowHeight = 32, scrollHeight = 10;

private:
    enum class Drag { none, move, resize, box, loop, lanePoint, keys, velocity, pending, nothing };   // pending: on empty grid, a note on release, a box once dragged

    void timerCallback() override;
    void scrollBarMoved (torq::ScrollBar*, double newRangeStart) override;
    void commit (const torq::String& description);
    torq::int64 snapped (torq::int64 frame) const;
    int leftWidth() const noexcept;                // the keyboard's, or the drum names'
    torq::int64 straightStep() const noexcept;     // a step's frames without swing (the drum grid's with the grid off too)
    int drumDivision() const noexcept              { return gridDivision > 0 ? gridDivision : 4; }
    void paintRoll (torq::Graphics&, torq::Rectangle<int> area);
    void paintScore (torq::Graphics&, torq::Rectangle<int> area);
    void paintDrums (torq::Graphics&, torq::Rectangle<int> area);
    void exportMusicXmlDialog();
    void paintBars (torq::Graphics&, torq::Rectangle<int> area);   // a line and a number at each bar
    void drumMouseDown (const torq::MouseEvent&);
    void drumMapMenu (int row);
    void editDrumSound (int row, bool adding);
    DrumMaps::Store& drumMaps() const;
    void saveDrumMapAs();
    int learningRow = -1;                  // the map row waiting for a note from a MIDI input, or -1
    torq::uint32 notesInSeen = 0;
    DrumMaps::Store* mapStore = nullptr;
    float yOf (int pitch) const;
    float xOf (torq::int64 frame) const;
    std::optional<torq::int64> playhead;   // on the notes' timeline, as last read
    int ticks = 0;
    bool velocityDragging = false;
    float rowScroll = 0.0f;          // the wheel's scrolling not yet a whole row (a trackpad's small steps add up)   // the velocity slider is being dragged: its change is kept at the end
    void scrollToNotes();
    void moveSelected (int semitones, torq::int64 frames);
    void resizeSelected (torq::int64 frames);            // longer or shorter, each at least a frame and inside the timeline
    void addNoteAt (torq::Point<float>);                 // a note where the mouse is, then dragging on sets its length
    bool onNoteEnd (int note, torq::Point<float>) const; // the mouse is on the note's right end, to drag its length
    void refreshControls();
    void sound (int pitch, float velocity);   // the note heard now, ending the one before
    void showToolsMenu();
    void noteMenu();
    void askForChords();
    void askToArpeggiate();
    void askToHumanize();
    void askForKey();
    std::set<int> chosenNotes() const;        // the selected, or every note with none selected
    torq::int64 beatFrames() const noexcept;
    void silence();

    std::optional<Shown> shown, base;      // what is shown, and as it was when a drag began
    std::set<int> selected;
    int gridDivision = 4;
    double swing = 0.5;
    int firstRow = 0;                      // the drum grid's top row shown
    bool addedNow = false;                 // the drum step under the mouse was set by this click
    int lowPitch = 48;                     // the bottom row shown
    int placedRows = 0;                    // the rows the roll had when scrolled to the notes
    torq::int64 lastLength = 0;            // the length new notes take without a grid
    double zoom = 1.0;                     // see zoomAround
    torq::int64 viewStart = 0;
    int rowPixels = rowHeight;

    Drag drag = Drag::none;
    int dragNote = -1;
    torq::Point<float> dragStart;
    torq::int64 dragFrame = 0;
    int dragPitch = 0;
    torq::Rectangle<float> box;
    bool dragged = false;
    int heard = -1;                        // the pitch sounding through `audition`, or -1
    double auditionReleaseMs = 0.0;        // > 0 when a click-added note's brief audition is waiting to auto-release

    torq::ComboBox gridBox, laneBox, swingBox, channelBox;
    torq::TextButton drumsButton { "Drums" }, scoreButton { "Score" }, exportMusicXmlButton { "MusicXML..." }, toolsButton { "Tools" };
    std::optional<NoteTools::Scale> chosenKey;
    bool showScore = false;
    bool scoreOnly = false;
    bool scaleLock = false;
    bool showGhostNotes = true;
    std::unique_ptr<torq::FileChooser> exportChooser;
    torq::TextButton zoomOutButton { "-" }, zoomInButton { "+" }, fitButton { "Fit" };
    torq::ScrollBar timeScroll { false };
    void updateScroll();
    torq::Label laneLabel;
    int laneController = -1;
    int dragPoint = -1;
    torq::Slider velocitySlider;
    torq::Label gridLabel, velocityLabel, status;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteEditor)
};
