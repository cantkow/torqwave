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
    - Bars (1..8), Steps/Bar (8, 12, 16, 32), and Swing controls
    - PAT / SONG mode toggle and Play/Stop auditioning through the session's real instruments
    - Stacked channel rows for every instrument track with mute LED, instrument click-to-open,
      beat-grouped step pads (left-drag paint, right-drag erase, right-click fill-2/4/8),
      expandable per-step Velocity Graph drawer, and 1-click Piano Roll (NoteEditor) with
      ghost notes from all other channels in the same pattern. */
class PatternEditorView final : public torq::Component,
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
    void closePianoRoll();
    bool isPianoRollOpen() const noexcept            { return pianoRollTrackId != 0; }
    torq::uint32 getPianoRollTrackId() const noexcept { return pianoRollTrackId; }

    /** Switches transport between PAT mode (loops active pattern) and SONG mode. */
    void setPatternPlayMode (bool patMode);
    bool isPatternPlayMode() const noexcept;

    /** Forces an immediate UI sync from the current session state. */
    void refreshNow();

    /** Callbacks wired by MainComponent. */
    std::function<void (torq::uint32 patternId)> onActivePatternChanged;
    std::function<void (torq::uint32 trackId)> onOpenTrackInstrument;
    std::function<void (const torq::PluginDescription&)> onAddInstrumentTrack;
    std::function<void (torq::uint32 patternId)> onSavePatternToLibrary;
    std::function<void (torq::uint32 patternId)> onPlacePatternAtCursor;
    std::function<void (bool patMode)> onPlayModeChanged;
    std::function<void()> onTogglePlay;
    std::function<torq::Array<torq::PluginDescription>()> getInstruments;
    std::function<void (torq::uint32 trackId, int pitch, float velocity)> onAuditionNote;

    void paint (torq::Graphics&) override;
    void resized() override;

private:
    class RackContent;

    void timerCallback() override;
    void syncFromSession();
    void ensureActivePatternExists();
    void configureNoteEditor();
    void showAddInstrumentMenu();
    void showSplitMenu();
    void fillSteps (torq::uint32 trackId, int everyN);
    int defaultPitchForTrack (const SessionTrack&) const noexcept;

    AudioEngine& engine;
    torq::uint32 activePatternId = 0;
    torq::uint32 pianoRollTrackId = 0;
    torq::uint32 lastSessionVersion = 0;
    int lastStepHighlight = -1;
    bool updatingControls = false;

    // Top transport & pattern toolbar
    torq::ComboBox patternBox;
    torq::TextButton newButton { "+ New" }, cloneButton { "Clone" }, splitButton { "Split" },
                     placeButton { "Place" }, saveSeqButton { "Save Seq" };
    torq::ComboBox barsBox, stepsBox;
    torq::Label swingLabel { {}, "Swing" };
    torq::Slider swingSlider { torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight };
    torq::TextButton patModeButton { "PAT" }, songModeButton { "SONG" }, playButton { "Play" };

    // Piano Roll sub-bar (shown when editing a channel in Piano Roll)
    torq::TextButton backToRackButton { "< Channel Rack" };
    torq::Label pianoRollTitle;

    // Rack viewport + inline NoteEditor
    std::unique_ptr<RackContent> rackContent;
    torq::Viewport rackViewport;
    NoteEditor noteEditor;
    torq::TextButton addInstrumentButton { "+ Add Instrument" };

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternEditorView)
};
