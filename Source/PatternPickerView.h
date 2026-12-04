#pragma once

#include <torq/TorqHeader.h>
#include "SequenceLibrary.h"
#include "Session.h"

class AudioEngine;
class SequencePreview;

/** FL-Studio-style Pattern Picker and cross-project Pattern Library browser for Multitrack mode.
    Top section ("This Project"):
    - Lists every SessionPattern in the current session with its colour badge, bar length,
      active channel count, and live multi-channel mini note preview.
    - Drag any pattern directly onto MultitrackView to drop a linked pattern clip snapped to grid.
    - Arm Brush mode to paint/stamp linked pattern instances by clicking or dragging in MultitrackView.
    - Save any pattern directly into an organized folder in the cross-project Pattern Library.
    - Double-click a pattern to open it in the Pattern Editor (Channel Rack).

    Bottom section ("Pattern Library" organized tree):
    - My Library: all saved user patterns, kits (.tqkit), and sequences (.tqseq) organized by
      Role / Sub-Role or Style across all projects.
    - Other Projects: patterns saved inside other recent .tqsession projects, ready to import or
      drag straight onto the timeline without leaving the current session.
    - Factory Kits: multi-part full patterns organized by musical style.
    - Factory Patterns: single-part factory patterns organized by Role or Style.
    - Click to audition (via SequencePreview), double-click to open and edit as a linked pattern
      in Pattern Editor, drag onto a channel row or Pattern Track, or right-click to load into
      the active channel, edit in Sequencer, rename, or trash. */
class PatternPickerView final : public torq::Component,
                                public torq::DragAndDropTarget,
                                private torq::Timer
{
public:
    explicit PatternPickerView (AudioEngine&);
    ~PatternPickerView() override;

    /** Reference to a pattern living inside another .tqsession project file. */
    struct ProjectPatternRef
    {
        torq::File sessionFile;
        int patternIndex = -1;

        bool isValid() const noexcept { return sessionFile != torq::File() && patternIndex >= 0; }
    };

    /** How library folders are organized in the Pattern Library tree. */
    enum class LibraryGroup { role, style };

    /** Drag description helpers shared with MultitrackView. */
    static torq::var dragDescriptionFor (torq::uint32 patternId);
    static torq::uint32 patternIdOfDrag (const torq::var& description);
    static torq::var projectPatternDragDescriptionFor (const torq::File& sessionFile, int patternIndex);
    static ProjectPatternRef projectPatternOfDrag (const torq::var& description);

    torq::uint32 getSelectedPatternId() const noexcept { return selectedPatternId; }
    void setSelectedPattern (torq::uint32 patternId, bool notify = true);

    bool isBrushArmed() const noexcept                 { return brushArmed; }
    void setBrushArmed (bool armed, bool notify = true);

    void setLibraryGroup (LibraryGroup);
    LibraryGroup getLibraryGroup() const noexcept      { return libraryGroup; }

    void setSearch (const torq::String&);
    torq::String getSearch() const                     { return searchText; }

    void setPreview (SequencePreview*);
    void setLibraryFolder (const torq::File&);
    void setFactoryFolder (const torq::File&);

    void refreshNow();
    void refreshLibrary();

    /** For tests: every visible branch/leaf path in the organized Pattern Library tree. */
    torq::StringArray shownLibraryPaths() const;
    torq::TreeViewItem* getLibraryTreeRootForTest() const noexcept { return libraryTree.getRootItem(); }

    /** Callbacks wired by MainComponent. */
    std::function<void (torq::uint32 patternId)> onPatternSelected;
    std::function<void (torq::uint32 patternId)> onOpenPatternEditor;
    std::function<void (torq::uint32 patternId)> onPlacePatternAtCursor;
    std::function<void (torq::uint32 patternId)> onSavePatternToLibrary;
    std::function<void (torq::uint32 patternId, const torq::StringArray& folderPath)> onSavePatternToLibraryFolder;
    std::function<void (torq::uint32 patternId)> onQuickRenderPattern;
    std::function<void (torq::uint32 patternId)> onExportPatternMidi;
    std::function<void (const torq::File& sequenceFile)> onOpenSequenceInPatternEditor;
    std::function<void (const torq::File& sequenceFile)> onLoadSequenceIntoChannel;
    std::function<torq::String()> getPatternTargetLabel;
    std::function<void (const torq::File& sequenceFile)> onEditSequenceInSequencer;
    std::function<void (const torq::File& sequenceFile)> onAddSequenceToNewTrack;
    std::function<void (const torq::File& sequenceFile)> onImportSequenceAsPattern;
    std::function<void (const torq::File& oldFile, const torq::File& newFile)> onLibraryFileRenamed;
    std::function<void (const torq::File& deletedFile)> onLibraryFileDeleted;
    std::function<void (const torq::File& sessionFile, int patternIndex)> onImportProjectPattern;
    std::function<void (const torq::File& sessionFile, int patternIndex)> onSaveProjectPatternToLibrary;
    std::function<torq::Array<torq::File>()> getOtherProjectFiles;
    std::function<void (bool armed, torq::uint32 patternId)> onBrushChanged;

    void paint (torq::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    bool keyPressed (const torq::KeyPress&) override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseMove (const torq::MouseEvent&) override;
    void mouseExit (const torq::MouseEvent&) override;

    // Accepts .tqseq / .tqkit drops from SequenceLibraryView and project pattern drops
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    class ListContent;
    class FolderItem;
    class EntryItem;
    class ProjectPatternItem;
    class RootItem;

    struct ProjectCache
    {
        torq::File file;
        torq::String projectName;
        std::vector<SessionFile::PatternSummary> patterns;
    };

    void timerCallback() override;
    void applyThemeColours();
    void syncFromSession();
    void scanLibraryIfNeeded (bool force);
    void rebuildLibraryTree();
    void askRenamePattern (torq::uint32 patternId);
    void askRenameLibraryEntry (const torq::File&);
    void trashLibraryEntry (const torq::File&);
    void openSelectedLibraryItem();
    void updateLibrarySelectionButton();
    void showSaveToLibraryMenu();
    void toggleAudition (const torq::File&);
    bool isAuditioning (const torq::File&) const;

    AudioEngine& engine;
    SequencePreview* preview = nullptr;
    torq::File libraryFolder;
    torq::File factoryFolder;
    bool customLibraryFolder = false;
    bool customFactoryFolder = false;

    torq::uint32 selectedPatternId = 0;
    torq::uint32 lastSessionVersion = 0;
    bool brushArmed = false;
    bool dropHover = false;
    bool projectExpanded = true;
    LibraryGroup libraryGroup = LibraryGroup::role;
    torq::String searchText;

    // Resizable split between This Project (top) and Pattern Library tree (bottom)
    int projectSectionHeight = 172;
    bool userSizedSplit = false;
    bool draggingSplit = false;
    int splitDragStartY = 0;
    int splitDragStartHeight = 0;
    torq::Rectangle<int> projectHeaderBounds, splitBarBounds, libraryHeaderBounds;

    // Cached library scan
    bool libraryScanned = false;
    torq::int64 lastLibraryMtime = 0;
    int libraryPollTicks = 0;
    std::vector<SequenceLibrary::Entry> userEntries;
    std::vector<SequenceLibrary::Entry> factoryKits;
    std::vector<SequenceLibrary::Entry> factoryPatterns;
    std::vector<ProjectCache> otherProjects;
    int totalLibraryItems = 0;

    // Preview state tracking (avoids overwriting SequencePreview::onChange)
    torq::File lastPreviewFile;
    int lastPreviewState = 0;

    torq::TextButton newButton { "+ New" }, cloneButton { "Clone" }, brushButton { "Brush" }, saveButton { "Save" };
    torq::TextEditor searchBox;
    torq::TextButton groupButton { "Role" }, refreshButton { "R" }, openLibraryButton { "Edit" }, stopPreviewButton { "Stop" };
    std::unique_ptr<ListContent> listContent;
    torq::Viewport viewport;
    torq::TreeView libraryTree;
    std::unique_ptr<RootItem> treeRoot;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternPickerView)
};
