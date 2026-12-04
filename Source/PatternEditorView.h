#pragma once

#include <torq/TorqHeader.h>
#include "Session.h"
#include "NoteEditor.h"

class AudioEngine;

/** FL-Studio-style multi-channel Pattern Editor (Channel Rack + integrated Piano Roll with
    sibling-channel ghost notes). Edits session-owned SessionPattern objects directly on the
    real session so every linked pattern clip placed in MultitrackView updates in real time.

    Includes:
    - Pattern selector, + New, Clone, Split by Channel, Save to Sequence Library
    - Bars (1..256), Steps/Bar (8, 12, 16, 32), and Swing controls
    - PAT / SONG mode toggle and Play/Stop auditioning through the session's real instruments
    - Stacked channel rows for every instrument track with mute LED, instrument click-to-open,
      beat-grouped step pads (left-drag paint, right-drag erase, right-click fill-2/4/8),
      expandable per-step Velocity Graph drawer, and 1-click Piano Roll (NoteEditor) with
      ghost notes from all other channels in the same pattern. */
class PatternEditorView final : public torq::Component,
                                public torq::DragAndDropTarget,
                                private torq::Timer
{
public:
    explicit PatternEditorView (AudioEngine&);
    ~PatternEditorView() override;

    /** Currently selected SessionPattern id (0 if the session has no patterns yet). */
    torq::uint32 getActivePatternId() const noexcept { return activePatternId; }
    void setActivePattern (torq::uint32 patternId);

    /** Opens or closes the inline Piano Roll (NoteEditor) for one channel of the active pattern. */
    void openPianoRoll (torq::uint32 trackId);
    void openPianoRollForPattern (torq::uint32 patternId, torq::uint32 trackId);
    void closePianoRoll();
    bool isPianoRollOpen() const noexcept            { return pianoRollTrackId != 0; }
    torq::uint32 getPianoRollTrackId() const noexcept { return pianoRollTrackId; }

    /** Explicit per-channel Step Pads vs Mini-Roll display toggle. */
    void setChannelForcePads (torq::uint32 patternId, torq::uint32 trackId, bool forcePads);
    bool isChannelShowingPads (torq::uint32 patternId, torq::uint32 trackId) const;

    /** Highlighted / selected instrument channel row in the Channel Rack (or open Piano Roll). */
    void setSelectedChannel (torq::uint32 trackId, bool notify = true);
    torq::uint32 getSelectedChannelTrackId() const noexcept { return pianoRollTrackId != 0 ? pianoRollTrackId : selectedTrackId; }

    /** Collapsible pattern folds & unused-track folds in the Channel Rack composer view. */
    void setShowAllPatterns (bool showAll);
    bool isShowingAllPatterns() const noexcept       { return showAllPatterns; }
    void setPatternFoldCollapsed (torq::uint32 patternId, bool collapsed);
    bool isPatternFoldCollapsed (torq::uint32 patternId) const;
    void setUnusedTracksExpanded (torq::uint32 patternId, bool expanded);
    bool isUnusedTracksExpanded (torq::uint32 patternId) const;
    int getVisibleChannelRowCount() const;

    /** Switches transport between PAT mode (loops active pattern) and SONG mode. */
    void setPatternPlayMode (bool patMode);
    bool isPatternPlayMode() const noexcept;

    /** Forces an immediate UI sync from the current session state. */
    void refreshNow();

    /** Currently selected/displayed bar count in the Bars toolbar combo box. */
    int getDisplayedBars() const noexcept            { return barsBox.getSelectedId(); }
    torq::String getDisplayedBarsText() const        { return barsBox.getText(); }
    torq::String getDisplayedKeyText() const         { return keyButton.getButtonText(); }

    /** Callbacks wired by MainComponent. */
    std::function<void (torq::uint32 patternId)> onActivePatternChanged;
    std::function<void (torq::uint32 trackId)> onSelectedChannelChanged;
    std::function<void (torq::uint32 trackId)> onOpenTrackInstrument;
    std::function<void (torq::uint32 trackId, torq::Component& anchor)> onOpenTrackEffects;
    std::function<void (const torq::PluginDescription&)> onAddInstrumentTrack;
    std::function<void (torq::uint32 patternId)> onSavePatternToLibrary;
    std::function<void (torq::uint32 patternId, torq::uint32 trackId)> onSaveChannelToLibrary;
    std::function<void (torq::uint32 patternId)> onQuickRenderPattern;
    std::function<void (torq::uint32 patternId)> onExportPatternMidi;
    std::function<void (torq::uint32 patternId)> onPlacePatternAtCursor;
    std::function<void (bool patMode)> onPlayModeChanged;
    std::function<void()> onTogglePlay;
    std::function<torq::Array<torq::PluginDescription>()> getInstruments;
    std::function<void (torq::uint32 trackId, int pitch, float velocity)> onAuditionNote;
    std::function<void (const torq::File& file, torq::uint32 patternId, torq::uint32 trackId)> onDropSequenceOnChannel;

    // Accepts .tqseq drops from SequenceLibraryView onto a channel row (or onto the rack)
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    void paint (torq::Graphics&) override;
    void resized() override;
    bool keyPressed (const torq::KeyPress&) override;

    /** Jumps to an existing empty pattern, or creates a new empty pattern and selects it (FL F4). */
    void selectNextEmptyPattern();
    void stepActivePattern (int delta);

private:
    class RackContent;

    void timerCallback() override;
    void syncFromSession();
    void rebuildBarsBox (int currentBars);
    void ensureActivePatternExists();
    void configureNoteEditor();
    void showAddInstrumentMenu();
    void showMoreMenu();
    void showKeyMenu();
    void askCustomKey();
    void showSplitMenu();
    void askToRenamePattern (torq::uint32 patternId);
    void fillSteps (torq::uint32 trackId, int everyN);
    void auditionStepNote (torq::uint32 trackId, int pitch, float velocity);
    void releaseStepAudition();
    int defaultPitchForTrack (const SessionTrack&) const noexcept;

    AudioEngine& engine;
    torq::uint32 activePatternId = 0;
    torq::uint32 selectedTrackId = 0;
    torq::uint32 pianoRollTrackId = 0;
    torq::uint32 lastSessionVersion = 0;
    int lastStepHighlight = -1;
    bool updatingControls = false;
    bool showAllPatterns = false;
    std::optional<PatternChannel> copiedChannel;
    torq::uint32 stepAuditionTrackId = 0;
    int stepAuditionPitch = -1;
    double stepAuditionReleaseMs = 0.0;

    // Single compact top toolbar (adapts cleanly between Channel Rack and inline Piano Roll)
    torq::TextButton backToRackButton { "< Rack" };
    torq::ComboBox channelBox;
    torq::TextButton modeToggleButton { "SONG" }, playButton { "Play" };
    torq::TextButton prevPatButton { "<" }, nextPatButton { ">" };
    torq::ComboBox patternBox;
    torq::TextButton allPatternsButton { "All" }, newButton { "+ New" }, placeButton { "Place" }, moreButton { "More..." };
    torq::ComboBox barsBox, stepsBox;
    torq::TextButton keyButton { "Key: Any" };
    torq::Label swingLabel { {}, "Swing" };
    torq::Slider swingSlider { torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight };

    // Rack viewport + inline NoteEditor
    std::unique_ptr<RackContent> rackContent;
    torq::Viewport rackViewport;
    NoteEditor noteEditor;
    torq::TextButton addInstrumentButton { "+ Add Instrument" };
    torq::Label hintLabel;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternEditorView)
};
