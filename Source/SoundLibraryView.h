#pragma once

#include "SoundLibrary.h"
#include "SoundLibraryPreview.h"
#include "WindowPlaces.h"

/** The Sound Library window's contents: the folders you choose to scan (Add Folder..., and the
    Folders menu to rescan, remove or show one), a search box, and the sounds found, a page at a
    time from the index, in a table to sort by clicking its headers.

    Nothing is scanned until a folder is added; adding one scans it, and Rescan brings every
    folder up to date. Scans run on a thread of their own with their own connection to the index,
    and the table and the line below it follow them as they go.

    Dragging selected rows carries their files out as a file drag, as dragging them from the
    Finder does: into the main window's multitrack view or editor, the Finder or another app.
    Double-clicking a row asks for the sound to be opened.

    On the left, By Folder or By Category. By Folder (the first shown) lists the watched folders,
    each opening into the folders inside it that hold sounds, with how many sounds are in each and
    deeper; choosing one shows only those. The list comes from the index, so a volume that is away
    doesn't hold it up. By Category lists the UCS categories: all sounds, those with none, and each
    category (opening into its subcategories), with how many of the sounds found are in each;
    choosing one shows only those. Changing between them shows every sound again. Right-clicking
    rows sets their category by hand, or clears what was set by hand.

    Your own ratings, favourites and tags: clicking a row's stars rates it (its own rating again
    clears it) and its heart marks it a favourite; with the list in front, the keys 0 to 5 rate
    the selected sounds and F marks them; the right-click menu rates, marks and tags them. The bar
    above the list shows only favourites, only sounds rated at least so many stars, or only those
    with a tag.

    The right-click menu also writes the selected sounds' categories and tags into their WAV files
    (see SoundMetadata.h), after asking, on a thread of its own; the folders are rescanned after.

    Below the table, the preview shows the sound last selected (see SoundLibraryPreview); the space
    bar plays and stops it, unless the search box is typed in. Parts dragged out of the preview are
    written beside the index, in its Parts folder. */
class SoundLibraryView final : public torq::Component,
                               private torq::TableListBoxModel,
                               private torq::Timer
{
public:
    explicit SoundLibraryView (const torq::File& database);
    ~SoundLibraryView() override;

    enum Column { name = 1, length, rate, channels, bits, format, location, description, category, favourite, rating, tags };

    /** Adds a folder and scans it: false, with the reason in the summary, when the index refuses it. */
    bool addFolder (const torq::File&);
    bool removeFolder (const torq::File&);
    torq::Array<torq::File> getFolders()                { return index.getFolders(); }

    /** Brings every folder up to date, on the scanning thread (after any scan running now). */
    void rescan();
    bool isScanning() const;

    /** Shows only the sounds of a category (its name), or of a subcategory (a CatID), or with no
        category, as choosing it on the left does; all empty and false: every sound. */
    void showCategory (const torq::String& category, const torq::String& catId = {}, bool withoutCategory = false);

    /** Shows only the sounds in a folder or deeper, as choosing it By Folder does; none: all. */
    void showFolder (const torq::File&);

    /** The pane on the left: By Folder or By Category, as its buttons choose. The bar beside it
        is dragged to size it; the width asked for (0: a fifth of the window, 170 to 280) is kept
        within what the window allows. */
    enum class Pane { folders, categories };
    void setPaneWidth (int);
    int getPaneWidth() const                            { return paneWidth; }
    std::function<void (int)> onPaneWidthChanged;        // the bar let go after a drag
    void showPane (Pane);
    Pane getPane() const;

    /** How many of the sounds found (by the search) have this CatID ("" for none), or are in this
        category, as the list on the left shows. */
    torq::int64 countWithCatId (const torq::String& catId) const;
    torq::int64 countInCategory (const torq::String& category) const;
    torq::int64 found() const;          // the sounds the search finds, in any category or none

    /** Sets the selected sounds' category by hand (a CatID), or clears it with an empty one, as
        the rows' right-click menu does. */
    bool setCategoryOfSelection (const torq::String& catId);

    /** Rates, marks and tags the selected sounds, as the stars, heart, keys and menu do. */
    bool setRatingOfSelection (int stars);
    bool setFavouriteOfSelection (bool);
    bool addTagToSelection (const torq::String&);
    bool removeTagFromSelection (const torq::String&);

    /** The filters above the list: only favourites, at least so many stars, only one tag (empty: any). */
    void showFavouritesOnly (bool);
    void showMinRating (int stars);
    void showTag (const torq::String&);

    /** Lists only sounds of these formats (names as SoundLibrary::formatChoices() gives them, e.g.
        "WAV file"; others are dropped, and none left means WAV), so a library with every sound as a
        WAV and an AIFF shows each once. WAV alone to start with; the rest are opted into. The
        Formats menu above the list chooses, through toggleFormat (which keeps at least one), and
        reports the choice through onShownFormatsChanged for the app to keep. */
    void showFormats (const torq::StringArray& formatNames);
    torq::StringArray getShownFormats() const           { return shownFormats; }
    void toggleFormat (const torq::String& formatName);  // as the Formats menu does; empty: show every format
    std::function<void (const torq::StringArray&)> onShownFormatsChanged;

    /** Folders left out of the list (a folder of AIFFs beside the WAVs, say), everything inside
        them too. The tree's and a row's right-click menus leave one out, the Folders menu brings
        it back, and the app keeps the list through onFoldersLeftOutChanged. */
    void setFoldersLeftOut (const torq::Array<torq::File>&);
    torq::Array<torq::File> getFoldersLeftOut() const   { return foldersLeftOut; }
    void leaveOutFolder (const torq::File&);             // as the menus do: reports the change
    void showFolderAgain (const torq::File&);
    std::function<void (const torq::Array<torq::File>&)> onFoldersLeftOutChanged;

    /** What the tag filter offers: "Any Tag", then each tag with its count. */
    torq::StringArray getTagChoices() const;

    /** What writing categories and tags into files did. */
    struct Written
    {
        int written = 0, skipped = 0, failed = 0;
        torq::String firstFailure;      // "name: why"
        torq::String describe() const;
    };

    /** Writes each sound's category and tags into its file (those with neither are skipped),
        asking before each file whether to go on. */
    static Written writeIntoFiles (const std::vector<SoundLibrary::Sound>&, const std::function<bool()>& keepGoing = {});

    /** Writes the selected sounds' categories and tags into their files, on a thread of its own,
        as the menu does once it is answered; the line below the list says what it did. */
    void writeSelectionIntoFiles();
    bool isWriting() const                              { return writing.load(); }

    /** Clicking a cell, as the mouse does (the x is from the cell's left edge). */
    void clickCell (int row, Column, int x);

    /** Types into the search box, as the keyboard does. */
    void setSearch (const torq::String&);

    /** Sorts by a column, as clicking its header does (bits and description don't sort). */
    void setSort (Column, bool forwards);

    int getNumRows() override;
    torq::String getText (int row, int column);
    const SoundLibrary::Sound* soundAt (int row);

    /** Selects rows, as clicking and shift-clicking does; the files of those selected. */
    void selectRows (const torq::SparseSet<int>&);
    torq::StringArray getSelectedFiles();

    /** "1,234 sounds in 2 folders", "12 of 1,234 sounds match", "No folders yet: ..." or how a scan is going. */
    torq::String getSummary() const                     { return summary.getText(); }

    /** Called with the files being dragged out; by default they go as a file drag. */
    std::function<void (const torq::StringArray&)> onDragOut;

    /** Called with a sound's file when its row is double-clicked. */
    std::function<void (const torq::File&)> onOpen;

    /** Called with the files to insert at the cursor (Return, or Insert at Cursor in the menu);
        true when they went in. */
    std::function<bool (const torq::StringArray&)> onInsert;

    /** What Return inserts: the selected sounds' files, or, with one sound selected and part of
        its waveform selected in the preview, a file of that part (as dragging it out writes). */
    torq::StringArray getFilesToInsert();

    /** Inserts them through onInsert; false when there is nothing to insert or it didn't go in. */
    bool insertSelection();

    SoundLibraryPreview& getPreview() noexcept          { return preview; }

    /** Plays the preview through this device (alongside whatever else plays through it); null to stop. */
    void setAudioDevice (torq::AudioDeviceManager*);

    bool keyPressed (const torq::KeyPress&) override;

    void resized() override;

private:
    class Scanner;
    class Categories;
    class Folders;
    SoundLibrary::Query query (int offset = 0, int limit = 0) const;
    void showCategoryMenu();
    std::vector<torq::int64> selectedIds();
    void updateTagChoices();
    void askForTag();
    static constexpr int starWidth = 14;
    void askToWriteIntoFiles();
    std::atomic<bool> writing { false };
    torq::String writtenNote;   // what writing into files did, said with the scan after it
    std::unique_ptr<torq::Thread> writer;

    void paintRowBackground (torq::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (torq::Graphics&, int row, int column, int width, int height, bool selected) override;
    void cellDoubleClicked (int row, int column, const torq::MouseEvent&) override;
    void cellClicked (int row, int column, const torq::MouseEvent&) override;
    void selectedRowsChanged (int lastRowSelected) override;
    void sortOrderChanged (int column, bool forwards) override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void timerCallback() override;

    void refresh (bool keepSelection = false);
    void updateSummary();
    void chooseFolder();
    void showFoldersMenu();
    void showFormatsMenu();
    torq::String describeShownFormats() const;   // the Formats button's text

    SoundLibrary::Index index;
    torq::File database;
    std::unique_ptr<Scanner> scanner;
    std::unique_ptr<torq::FileChooser> chooser;

    torq::String text, filterCategory, filterCatId;
    bool filterWithout = false, filterFavourites = false;
    int filterRating = 0;
    torq::String filterTag;
    torq::File filterWithin;
    torq::StringArray shownFormats { "WAV file" };
    torq::Array<torq::File> foldersLeftOut;
    std::vector<std::pair<torq::String, torq::int64>> tagCounts;
    std::map<torq::String, torq::int64> counts;               // by CatID, of the sounds the search finds
    std::map<torq::String, torq::int64> categoryCounts;       // by category
    SoundLibrary::Column sortBy = SoundLibrary::Column::name;
    bool forwards = true;
    torq::int64 rows = 0, total = 0;
    std::map<int, std::vector<SoundLibrary::Sound>> pages;   // the pages read, by number
    torq::String scanNote;                                    // what the last scan did, or why a folder was refused
    bool dragStarted = false, dragFromSelection = false;
    int ticks = 0;
    bool refreshing = false;   // the selection changing because the rows did, not by choice

    torq::TextEditor search;
    torq::TextButton addButton { "Add Folder..." }, foldersButton { "Folders" };
    torq::ToggleButton favouritesButton { "Favourites" };
    torq::ComboBox ratingChoice, tagChoice;
    torq::TextButton formatsButton;
    torq::TableListBox table { {}, this };
    std::unique_ptr<Categories> categories;
    std::unique_ptr<Folders> folderTree;
    torq::TextButton byFolderButton { "By Folder" }, byCategoryButton { "By Category" };
    DividerBar divider;
    int paneWidth = 0;
    torq::Label summary;
    SoundLibraryPreview preview;
    torq::AudioSourcePlayer previewPlayer;
    torq::AudioDeviceManager* device = nullptr;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SoundLibraryView)
};

/** The Sound Library in a window of its own. Closing it hides it; the scan, if any, goes on. */
class SoundLibraryWindow final : public torq::DocumentWindow
{
public:
    explicit SoundLibraryWindow (const torq::File& database);

    SoundLibraryView& getView()                         { return *static_cast<SoundLibraryView*> (getContentComponent()); }
    void closeButtonPressed() override                  { setVisible (false); }
};
