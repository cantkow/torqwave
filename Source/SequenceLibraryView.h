#pragma once

#include "SequenceLibrary.h"
#include "SequencePreview.h"

/** The Sequence Library panel: the library's roles, sub-roles and the user's folders as a tree,
    each sequence and kit with its bars, key and rating, and a search box that shows the ones
    matching every word. Below it the order in each folder (name, bars, rating, newest, tempo,
    key, energy), how they are grouped (by role, style, key or energy), the Filters menu (style,
    energy, bars, key, character, presets or the user's own, and saved searches), and two
    filters: favourites only, and those that fit the session's key. Saved Searches, above the
    folders, shows each saved filter set again with a click. A sequence's description shows
    under its name. A click plays a sequence (a
    kit: all its parts) through its instrument at the session's tempo (from the session's next bar
    while it plays), and moving through the list with the arrow keys plays each in turn; a second
    click or Stop stops it. Preview On, beside Stop, plays them on their own voices, on the selected
    track's instrument, or on a plug-in chosen for each role. A sequence or kit is dragged into the multitrack view (or to the
    Finder); a double-click puts it in the session at the cursor. 0 to 5 rate the selected ones and
    F marks them as favourites. Right-click for Similar, Properties..., Export MIDI File, Rating, Favourite, Make Kit from
    the selected sequences, Show in Finder, Rename and Move to Trash; right-click a folder to make
    a folder, a sequence or a kit in it, import MIDI files into it or save it as a pack. Import...
    brings in MIDI files or opens a pack. Every folder shows, empty ones too. New... starts a new
    sequence.

    Above the user's folders, Presets holds the factory presets that ship with the app, by role
    and sub-role. They play, drop and drag like the user's own and can be rated and marked as
    favourites, but can't be moved, renamed or trashed: Copy to My Library or a drag onto one of
    the user's folders makes a copy to change, and Edit in Sequencer opens a new copy. */
class SequenceLibraryView final : public torq::Component,
                                  public torq::DragAndDropContainer,
                                  private torq::Timer
{
public:
    explicit SequenceLibraryView (torq::File folder = SequenceLibrary::defaultFolder());
    ~SequenceLibraryView() override;

    /** Asked by a double-click: put this sequence in the session at the cursor. */
    std::function<void (const torq::File&)> onUse;

    /** Optional Pattern Editor integration on a sequence's right-click menu. */
    std::function<void (const torq::File&)> onLoadIntoPatternChannel;
    std::function<void (const torq::File&)> onImportAsPattern;
    std::function<torq::String()> getPatternTargetLabel;

    /** Asked by Edit in Sequencer on a sequence's menu: open it in the Sequencer window. */
    std::function<void (const torq::File&)> onEdit;

    /** The session's key ("A minor", or empty), for Fits the Session. */
    std::function<torq::String()> getSessionKey;

    /** The instruments a MIDI file's sequences can be given, for Import MIDI Files. */
    std::function<torq::Array<torq::PluginDescription>()> getInstruments;

    /** Asked by New: start a new sequence, in this folder ("Drums > Kick", "Pads", or empty for
        the Inbox): the folder selected in the tree, or the one holding the selected sequence, or
        the folder right-clicked for New Sequence Here. */
    std::function<void (const torq::String& folder)> onNew;

    /** The folder of what is selected, as onNew gives it ("Drums > Kick > Mine"), or empty. */
    torq::String selectedFolder() const;

    /** Right-click on a folder: New Sequence Here, New Folder, Show in Finder, and for the user's
        own folders Rename and Move to Trash. */
    void folderMenu (const torq::StringArray& path);

    /** Moves the sequence files into the folder at path (copy: copies them, as from the Finder
        or with Option), then shows the first where it went. Errors are shown. */
    void dropInto (const torq::StringArray& path, const torq::StringArray& files, bool copy);

    /** Opens the folders down to a sequence and selects it (without playing it). */
    void select (const torq::File&);

    /** The player for clicks (not owned); none leaves clicks silent. */
    void setPreview (SequencePreview*);

    /** Preview On: what clicks play on (each one's own voice, the selected track's instrument, or a
        plug-in for each role), set on the player, then given to onPlayOnChanged to keep. */
    void setPlayOn (const SequencePreview::PlayOn&);
    std::function<void (const SequencePreview::PlayOn&)> onPlayOnChanged;

    /** Scans the folder again (also done every few seconds while shown, when it changed). */
    void refresh();

    /** What a drag of this sequence describes, and the file a description names (or none). */
    static torq::var dragDescriptionFor (const torq::File&);
    static torq::File fileOfDrag (const torq::var& description);

    /** For tests: the sequences shown, in order. */
    std::vector<torq::File> shownFiles() const;
    torq::StringArray shownFolders() const;   // every folder in the tree, as "Drums > Kick"

    void setSearch (const torq::String&);
    void setSort (SequenceLibrary::Sort);
    void setFavouritesOnly (bool);
    void setFitsSession (bool);
    void setGroup (SequenceLibrary::Group);

    /** Everything that narrows the list: the search, the Filters menu's choices, Favourites and
        Fits the Session. Setting it sets each control. */
    SequenceLibrary::Filters getFilters() const;
    void setFilters (const SequenceLibrary::Filters&);

    /** Similar on a sequence's menu: the same role, style and key, the nearest energy first. */
    void showSimilar (const torq::File&);

    /** Saves the filters as they are now under this name (Save Search... asks for it), or shows
        a saved one (a click on it under Saved Searches). Errors are shown. */
    void saveSearch (const torq::String& name);
    void applySearch (const torq::String& name);
    torq::StringArray shownSearches() const;   // under Saved Searches

    /** Properties... on a sequence's menu: Sequence Properties, then written to its file. */
    void askForProperties (const torq::File&);

    /** Asked when Transpose Drops to the Session's Key is switched (in the Filters menu), to keep it. */
    std::function<void (bool)> onTransposeDropsChanged;

    /** Shows the library in another folder (the one chosen in Settings). */
    void setFolder (const torq::File&);
    const torq::File& getFolder() const noexcept   { return library.getFolder(); }

    /** The sequences and kits selected, in the tree's order. */
    torq::Array<torq::File> selectedFiles() const;

    /** Rates the selected sequences and kits (0 clears it), or marks them all as favourites (or,
        when every one is, unmarks them). Errors are shown. */
    void rateSelected (int rating);
    void toggleFavouriteSelected();

    bool keyPressed (const torq::KeyPress&) override;

    void resized() override;
    void paint (torq::Graphics&) override;

    bool shouldDropFilesWhenDraggedExternally (const torq::DragAndDropTarget::SourceDetails&, torq::StringArray& files, bool& canMoveFiles) override;

    /** The Settings row for the library's folder: where it is, Choose... to pick another, and
        Standard to go back to ~/Music/Torqwave/Sequences. `onChange` gets the folder chosen
        (none for the standard one). */
    class FolderSetting final : public torq::Component
    {
    public:
        explicit FolderSetting (std::function<void (const torq::File&)> onChange);
        void resized() override;

    private:
        void show();

        std::function<void (const torq::File&)> changed;
        torq::Label where;
        torq::TextButton choose { "Choose..." }, standard { "Standard" };
        std::unique_ptr<torq::FileChooser> chooser;
    };

    /** Asks for a name, then saves these sequences as a kit in Kits and selects it. */
    void askToMakeKit (const torq::Array<torq::File>& sequences, const torq::String& suggestedName);

    /** Asks where, then writes the sequence (or each part of a kit) as a Standard MIDI File. */
    void askToExportMidi (const torq::File&);

    /** Asks for MIDI files, then for the folder and the instrument, and imports them (`folder`:
        the one offered first). */
    void askToImportMidi (const torq::String& folder);

    /** Asks where, then zips the folder at path into a pack. */
    void askToSavePack (const torq::StringArray& path);

    /** Copies factory presets into the user's library, each in the folder of its role and
        sub-role, then shows the first. Errors are shown. */
    void copyToLibrary (const torq::Array<torq::File>&);

    /** Asks for a pack, or opens this one, into the library. */
    void askToOpenPack();
    void openPack (const torq::File&);

private:
    class FolderItem;
    class SequenceItem;
    class SearchesItem;
    class SearchItem;

    void showFiltersMenu();
    void showPlayOnMenu();
    bool groupedByRole() const noexcept       { return groupBy == SequenceLibrary::Group::role; }

    void rebuild();
    void showImportMenu();
    void clicked (const torq::File&);
    void selected (const torq::File&);
    void previewChanged();
    bool isPlaying (const torq::File&) const;
    void timerCallback() override;
    void visibilityChanged() override;
    torq::int64 folderStamp() const;

    /** Whether a path in the tree is under Presets, and the user's folder it matches (its role and sub-role). */
    static bool isFactoryPath (const torq::StringArray&);
    static torq::StringArray ownPathFor (const torq::StringArray&);

    SequenceLibrary library;
    std::vector<SequenceLibrary::Entry> entries;
    std::vector<torq::StringArray> folderPaths;
    torq::int64 stamp = 0;
    torq::TextEditor search;
    torq::TextButton newButton { "New..." }, folderButton { "Folder" }, stopButton { "Stop" }, playOnButton;
    torq::ComboBox sortBox, groupBox;
    torq::TextButton favouritesButton { "Favourites" }, fitsButton { "Fits the Session" }, importButton { "Import..." }, filtersButton { "Filters" };
    SequenceLibrary::Sort sortBy = SequenceLibrary::Sort::name;
    SequenceLibrary::Group groupBy = SequenceLibrary::Group::role;
    SequenceLibrary::Filters picked;          // the Filters menu's part: style, key, role, energy, bars, character, source, nearest energy
    torq::String shownKey;                    // the session's key the list was filtered by
    std::unique_ptr<torq::FileChooser> chooser;
    SequencePreview* preview = nullptr;
    torq::String countText;
    torq::File startedBySelecting;   // a click's selection started it, so the click doesn't stop it
    torq::TreeView tree;
    std::unique_ptr<FolderItem> root;
    std::unique_ptr<torq::XmlElement> openness;   // the folders opened by hand
    bool shownNarrowed = false;               // a search or filter chose what the tree shows
    torq::Label summary;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SequenceLibraryView)
};
