#pragma once

#include <torq/TorqHeader.h>
#include "Session.h"

class AudioEngine;

/** FL-Studio-style Pattern Picker sidebar panel for Multitrack mode.
    Lists every SessionPattern in the current session with its colour badge, bar length,
    active channel count, and a live multi-channel mini note preview.

    - Drag any pattern directly onto MultitrackView to drop a linked pattern clip snapped to grid.
    - Arm Brush mode to paint/stamp linked pattern instances by clicking or dragging in MultitrackView.
    - Drag .tqseq or .tqkit files from SequenceLibraryView into this panel to import them as
      linked SessionPatterns.
    - Double-click a pattern to open it in the Pattern Editor (Channel Rack). */
class PatternPickerView final : public torq::Component,
                                public torq::DragAndDropTarget,
                                private torq::Timer
{
public:
    explicit PatternPickerView (AudioEngine&);
    ~PatternPickerView() override;

    /** Drag description helpers shared with MultitrackView. */
    static torq::var dragDescriptionFor (torq::uint32 patternId);
    static torq::uint32 patternIdOfDrag (const torq::var& description);

    torq::uint32 getSelectedPatternId() const noexcept { return selectedPatternId; }
    void setSelectedPattern (torq::uint32 patternId, bool notify = true);

    bool isBrushArmed() const noexcept                 { return brushArmed; }
    void setBrushArmed (bool armed, bool notify = true);

    void refreshNow();

    /** Callbacks wired by MainComponent. */
    std::function<void (torq::uint32 patternId)> onPatternSelected;
    std::function<void (torq::uint32 patternId)> onOpenPatternEditor;
    std::function<void (torq::uint32 patternId)> onPlacePatternAtCursor;
    std::function<void (torq::uint32 patternId)> onSavePatternToLibrary;
    std::function<void (torq::uint32 patternId)> onQuickRenderPattern;
    std::function<void (torq::uint32 patternId)> onExportPatternMidi;
    std::function<void (const torq::File& sequenceFile)> onImportSequenceAsPattern;
    std::function<void (bool armed, torq::uint32 patternId)> onBrushChanged;

    void paint (torq::Graphics&) override;
    void resized() override;

    // Accepts .tqseq / .tqkit drops from SequenceLibraryView
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    class ListContent;

    void timerCallback() override;
    void syncFromSession();
    void askRenamePattern (torq::uint32 patternId);

    AudioEngine& engine;
    torq::uint32 selectedPatternId = 0;
    torq::uint32 lastSessionVersion = 0;
    bool brushArmed = false;
    bool dropHover = false;

    torq::TextButton newButton { "+ New" }, cloneButton { "Clone" }, brushButton { "Brush" };
    std::unique_ptr<ListContent> listContent;
    torq::Viewport viewport;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternPickerView)
};
