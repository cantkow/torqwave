#include "SequenceLibraryView.h"
#include "SequenceMidi.h"
#include "SequencePropertiesDialog.h"
#include "NoteTools.h"
#include "Instrument.h"
#include "Theme.h"

namespace
{
    const torq::String dragPrefix { "tqseq:" };

    torq::String detailsOf (const SequenceLibrary::Entry& e)
    {
        torq::StringArray parts;
        const auto bars = e.bars;

        if (e.isKit)
            parts.add ("kit of " + torq::String (e.parts) + (e.parts == 1 ? " part" : " parts"));

        if (bars > 0.0)
            parts.add (torq::exactlyEqual (bars, std::round (bars)) ? torq::String ((int) bars) + (torq::exactlyEqual (bars, 1.0) ? " bar" : " bars")
                                                                    : torq::String (bars, 2) + " bars");

        if (e.key.isNotEmpty())
            parts.add (e.key);

        if (e.energy > 0)
            parts.add ("energy " + torq::String (e.energy));

        if (! e.hasInstrument)
            parts.add ("no instrument");

        if (e.rating > 0)
            parts.add (torq::String::repeatedString (torq::String::fromUTF8 ("\xe2\x98\x85"), e.rating));

        if (e.favourite)
            parts.add (torq::String::fromUTF8 ("\xe2\x99\xa5"));

        return parts.joinIntoString (" · ");
    }
}

//==============================================================================
class SequenceLibraryView::SequenceItem final : public torq::TreeViewItem
{
public:
    SequenceItem (SequenceLibraryView& v, SequenceLibrary::Entry e) : view (v), entry (std::move (e)) {}

    bool mightContainSubItems() override              { return false; }
    torq::String getUniqueName() const override       { return entry.file.getFileName(); }
    int getItemHeight() const override                { return entry.description.isNotEmpty() ? 36 : 22; }
    torq::var getDragSourceDescription() override     { return dragDescriptionFor (entry.file); }

    torq::String getTooltip() override
    {
        torq::StringArray lines;

        if (entry.style.isNotEmpty())
            lines.add (SequenceFile::styleName (entry.style));

        if (! entry.character.isEmpty())
            lines.add (entry.character.joinIntoString (", "));

        if (! entry.tags.isEmpty())
            lines.add ("Tags: " + entry.tags.joinIntoString (", "));

        return lines.joinIntoString ("\n");
    }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        if (isSelected())
            g.fillAll (Theme::selection);

        auto r = torq::Rectangle<int> (0, 0, width, height).reduced (4, 0);

        // The description, a line under the rest.
        if (entry.description.isNotEmpty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.5f));
            g.drawText (entry.description, r.removeFromBottom (height - 20).withTrimmedBottom (3), torq::Justification::topLeft, true);
        }

        const auto details = detailsOf (entry);
        g.setFont (torq::FontOptions (12.0f));
        const auto detailWidth = torq::jmin (r.getWidth() / 2, torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), details) + 8);
        g.setColour (Theme::dimText);
        g.drawText (details, r.removeFromRight (detailWidth), torq::Justification::centredRight, true);
        g.setColour (isSelected() ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (13.0f));
        g.drawText ((view.isPlaying (entry.file) ? torq::String::fromUTF8 ("\xe2\x96\xb6 ") : torq::String()) + entry.name, r, torq::Justification::centredLeft, true);
    }

    void itemDoubleClicked (const torq::MouseEvent&) override
    {
        if (view.onUse != nullptr)
            view.onUse (entry.file);
    }

    void itemSelectionChanged (bool isNowSelected) override
    {
        if (isNowSelected)
            view.selected (entry.file);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
        {
            view.clicked (entry.file);
            return;
        }

        // A right-click on a selected one keeps the selection, so Make Kit can take them all.
        const auto selection = view.selectedFiles();
        torq::Array<torq::File> sequences;

        for (auto& f : selection)
            if (f.hasFileExtension (SequenceFile::extension))
                sequences.add (f);

        torq::PopupMenu menu, rating;

        for (int stars = 0; stars <= 5; ++stars)
            rating.addItem (20 + stars, stars == 0 ? torq::String ("No Rating") : torq::String::repeatedString (torq::String::fromUTF8 ("\xe2\x98\x85"), stars),
                            true, entry.rating == stars);

        if (view.onLoadIntoPatternChannel != nullptr || view.onImportAsPattern != nullptr)
        {
            if (view.onLoadIntoPatternChannel != nullptr && ! entry.isKit)
            {
                const auto target = view.getPatternTargetLabel != nullptr ? view.getPatternTargetLabel() : torq::String();
                menu.addItem (11, target.isNotEmpty() ? ("Load into " + target) : torq::String ("Load into Active Pattern Channel"), target.isNotEmpty());
            }
            if (view.onImportAsPattern != nullptr)
                menu.addItem (12, "Import as New Pattern");
            menu.addSeparator();
        }

        menu.addItem (9, "Similar");
        menu.addItem (10, "Properties...", ! entry.factory);
        menu.addSeparator();
        menu.addItem (4, "Edit in Sequencer", view.onEdit != nullptr && ! entry.isKit);
        menu.addItem (5, "Export MIDI File...");
        menu.addItem (6, "Make Kit from Selected...", sequences.size() >= 2);
        menu.addSeparator();
        menu.addSubMenu ("Rating", rating);
        menu.addItem (7, "Favourite", true, entry.favourite);
        menu.addSeparator();

        if (entry.factory)
            menu.addItem (8, "Copy to My Library");

        menu.addItem (1, "Show in Finder");
        menu.addItem (2, "Rename...", ! entry.factory);
        menu.addItem (3, "Move to Trash", ! entry.factory);
        const auto file = entry.file;
        const auto favourite = entry.favourite;
        torq::Component::SafePointer<SequenceLibraryView> safe (&view);

        menu.showMenuAsync (torq::PopupMenu::Options(), [safe, file, favourite, selection, sequences] (int result)
        {
            if (safe == nullptr)
                return;

            const auto onSelection = selection.contains (file) ? selection : torq::Array<torq::File> { file };
            torq::String error;

            if (result == 11 && safe->onLoadIntoPatternChannel != nullptr)
                safe->onLoadIntoPatternChannel (file);
            else if (result == 12 && safe->onImportAsPattern != nullptr)
                safe->onImportAsPattern (file);
            else if (result == 4 && safe->onEdit != nullptr)
                safe->onEdit (file);
            else if (result == 9)
                safe->showSimilar (file);
            else if (result == 10)
                safe->askForProperties (file);
            else if (result == 5)
                safe->askToExportMidi (file);
            else if (result == 6)
                safe->askToMakeKit (sequences, "Kit");
            else if (result == 8)
                safe->copyToLibrary (onSelection);
            else if (result >= 20 && result <= 25)
            {
                for (auto& f : onSelection)
                    if (error.isEmpty())
                        error = SequenceLibrary::setRating (f, result - 20);
            }
            else if (result == 7)
            {
                for (auto& f : onSelection)
                    if (error.isEmpty())
                        error = SequenceLibrary::setFavourite (f, ! favourite);
            }
            else if (result == 1)
                file.revealToUser();
            else if (result == 3 && file.moveToTrash())
                safe->refresh();
            else if (result == 2)
            {
                auto* box = new torq::AlertWindow (file.hasFileExtension (SequenceFile::kitExtension) ? "Rename Kit" : "Rename Sequence", {},
                                                   torq::MessageBoxIconType::NoIcon, safe.getComponent());
                box->addTextEditor ("name", file.getFileNameWithoutExtension(), "Name");
                box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
                box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
                box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, file, box] (int chosen)
                {
                    if (chosen != 1 || safe == nullptr || box->getTextEditorContents ("name").trim().isEmpty())
                        return;

                    torq::String renameError;
                    const auto renamed = SequenceLibrary::rename (file, box->getTextEditorContents ("name"), renameError);

                    if (renameError.isNotEmpty())
                        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Rename", renameError);

                    safe->refresh();

                    if (renamed != torq::File())
                        safe->select (renamed);
                }), true);
            }

            if (result == 7 || (result >= 20 && result <= 25))
            {
                if (error.isNotEmpty())
                    torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, result == 7 ? "Favourite" : "Rating", error);

                safe->refresh();
            }
        });
    }

    const SequenceLibrary::Entry& getEntry() const noexcept { return entry; }

private:
    SequenceLibraryView& view;
    SequenceLibrary::Entry entry;
};

//==============================================================================
class SequenceLibraryView::FolderItem final : public torq::TreeViewItem
{
public:
    FolderItem (SequenceLibraryView& v, torq::String n) : view (v), name (std::move (n)) {}

    bool mightContainSubItems() override              { return true; }
    torq::String getUniqueName() const override       { return name; }
    int getItemHeight() const override                { return 22; }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        g.setColour (Theme::textStrong);
        g.setFont (torq::FontOptions (13.0f, torq::Font::bold));
        g.drawText (name + (count > 0 ? "  (" + torq::String (count) + ")" : torq::String()), 4, 0, width - 8, height, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (view.groupedByRole())
                view.folderMenu (path());
        }
        else
            setOpen (! isOpen());
    }

    // Sequences dragged here from the panel move here (with Option, a copy); .tqseq files from the
    // Finder are copied here.
    bool isInterestedInDragSource (const torq::DragAndDropTarget::SourceDetails& details) override
    {
        return view.groupedByRole() && ! path().isEmpty() && ! isFactoryPath (path()) && fileOfDrag (details.description).existsAsFile();
    }

    void itemDropped (const torq::DragAndDropTarget::SourceDetails& details, int) override
    {
        view.dropInto (path(), { fileOfDrag (details.description).getFullPathName() },
                       torq::ModifierKeys::currentModifiers.isAltDown());
    }

    bool isInterestedInFileDrag (const torq::StringArray& files) override
    {
        return view.groupedByRole() && ! path().isEmpty() && ! isFactoryPath (path()) && std::any_of (files.begin(), files.end(), [] (auto& f)
        {
            return SequenceFile::isSequenceOrKit (torq::File (f)) || torq::File (f).hasFileExtension (SequenceLibrary::packExtension);
        });
    }

    // A pack dropped here opens into the library, each sequence by its own role.
    void filesDropped (const torq::StringArray& files, int) override
    {
        for (auto& f : files)
            if (torq::File (f).hasFileExtension (SequenceLibrary::packExtension))
                view.openPack (torq::File (f));

        view.dropInto (path(), files, true);
    }

    /** The folders from the library down to this one (empty for the library itself). */
    torq::StringArray path() const
    {
        torq::StringArray names;

        for (const torq::TreeViewItem* item = this; item != nullptr && item->getParentItem() != nullptr; item = item->getParentItem())
            names.insert (0, item->getUniqueName());

        return names;
    }

    /** The child folder with this name, made when missing. */
    FolderItem& folder (const torq::String& child)
    {
        for (int i = 0; i < getNumSubItems(); ++i)
            if (auto* f = dynamic_cast<FolderItem*> (getSubItem (i)); f != nullptr && f->name == child)
                return *f;

        auto* f = new FolderItem (view, child);
        addSubItem (f);
        return *f;
    }

    SequenceLibraryView& view;
    const torq::String name;
    int count = 0;   // sequences in it and below
};

//==============================================================================
class SequenceLibraryView::SearchItem final : public torq::TreeViewItem
{
public:
    SearchItem (SequenceLibraryView& v, torq::String n, torq::String d, int c) : view (v), name (std::move (n)), described (std::move (d)), count (c) {}

    bool mightContainSubItems() override              { return false; }
    torq::String getUniqueName() const override       { return "search:" + name; }
    int getItemHeight() const override                { return 22; }
    torq::String getTooltip() override                { return described; }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        if (isSelected())
            g.fillAll (Theme::selection);

        g.setColour (isSelected() ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (13.0f));
        g.drawText (name + "  (" + torq::String (count) + ")", 4, 0, width - 8, height, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
        {
            view.applySearch (name);
            return;
        }

        torq::PopupMenu menu;
        menu.addItem (1, "Show");
        menu.addItem (2, "Save the Filters as They Are Now Here");
        menu.addItem (3, "Remove");
        torq::Component::SafePointer<SequenceLibraryView> safe (&view);
        const auto searchName = name;

        menu.showMenuAsync (torq::PopupMenu::Options(), [safe, searchName] (int result)
        {
            if (safe == nullptr)
                return;

            if (result == 1)
                safe->applySearch (searchName);
            else if (result == 2)
                safe->saveSearch (searchName);
            else if (result == 3)
            {
                if (const auto error = SequenceLibrary::removeSearch (searchName); error.isNotEmpty())
                    torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Saved Searches", error);

                safe->rebuild();
            }
        });
    }

    const torq::String& getName() const noexcept { return name; }

private:
    SequenceLibraryView& view;
    const torq::String name, described;
    const int count;
};

class SequenceLibraryView::SearchesItem final : public torq::TreeViewItem
{
public:
    bool mightContainSubItems() override              { return true; }
    torq::String getUniqueName() const override       { return "Saved Searches"; }
    int getItemHeight() const override                { return 22; }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        g.setColour (Theme::textStrong);
        g.setFont (torq::FontOptions (13.0f, torq::Font::bold));
        g.drawText ("Saved Searches", 4, 0, width - 8, height, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            setOpen (! isOpen());
    }
};

//==============================================================================
SequenceLibraryView::SequenceLibraryView (torq::File folder) : library (std::move (folder))
{
    library.makeFolders();

    addAndMakeVisible (search);
    search.setTextToShowWhenEmpty ("Search names, keys, tags and folders", Theme::dimText);
    search.onTextChange = [this] { rebuild(); };

    addAndMakeVisible (newButton);
    newButton.setTooltip ("Start a new sequence: an instrument track with an empty clip to write the notes in, then save it here");
    newButton.onClick = [this] { if (onNew != nullptr) onNew (selectedFolder()); };

    addAndMakeVisible (folderButton);
    folderButton.setTooltip ("Show the library's folder in the Finder: " + library.getFolder().getFullPathName());
    folderButton.onClick = [this] { library.getFolder().revealToUser(); };

    addAndMakeVisible (sortBox);
    sortBox.addItemList (SequenceLibrary::sortNames(), 1);
    sortBox.setSelectedItemIndex (0, torq::dontSendNotification);
    sortBox.setTooltip ("The order in each folder: by name, by length (fewest bars first), by rating (highest first), the newest first, "
                        "by tempo (slowest first), by key (from C) or by energy (lowest first)");
    sortBox.onChange = [this] { setSort ((SequenceLibrary::Sort) torq::jmax (0, sortBox.getSelectedItemIndex())); };

    addAndMakeVisible (groupBox);

    for (int i = 0; i < SequenceLibrary::groupNames().size(); ++i)
        groupBox.addItem ("By " + SequenceLibrary::groupNames()[i], i + 1);

    groupBox.setSelectedItemIndex (0, torq::dontSendNotification);
    groupBox.setTooltip ("How the folders are made: by role (the library's own folders), or by style, key or energy, each then by role");
    groupBox.onChange = [this] { setGroup ((SequenceLibrary::Group) torq::jmax (0, groupBox.getSelectedItemIndex())); };

    addAndMakeVisible (filtersButton);
    filtersButton.setTooltip ("Narrow the list by style, energy, bars, key and character, show the presets or your own, and save or show searches");
    filtersButton.onClick = [this] { showFiltersMenu(); };

    addAndMakeVisible (favouritesButton);
    favouritesButton.setClickingTogglesState (true);
    favouritesButton.setTooltip ("Show only the sequences and kits marked as favourites (F, or Favourite on the right-click menu)");
    favouritesButton.onClick = [this] { rebuild(); };

    addAndMakeVisible (fitsButton);
    fitsButton.setClickingTogglesState (true);
    fitsButton.setTooltip ("Show only the sequences in the session's key (set in Multitrack > Tempo...), and those with no key, such as drums");
    fitsButton.onClick = [this] { rebuild(); };

    addAndMakeVisible (importButton);
    importButton.setTooltip ("Import MIDI files into the library as sequences, or open a pack of sequences someone shared");
    importButton.onClick = [this] { showImportMenu(); };

    addAndMakeVisible (playOnButton);
    playOnButton.setTooltip ("What a click plays a sequence on: the selected track's live instrument and current patch (falling back to preset sounds when no instrument track is selected), each sequence's own preset voice, or a plug-in chosen for each role");
    playOnButton.onClick = [this] { showPlayOnMenu(); };

    addAndMakeVisible (stopButton);
    stopButton.setTooltip ("Stop the sequence playing");
    stopButton.onClick = [this] { if (preview != nullptr) preview->stop(); };
    stopButton.setEnabled (false);

    addAndMakeVisible (tree);
    tree.setMultiSelectEnabled (true);
    tree.setRootItemVisible (false);
    tree.setDefaultOpenness (false);
    Theme::follow (tree, torq::TreeView::backgroundColourId, Theme::surface);

    addAndMakeVisible (summary);
    Theme::follow (summary, torq::Label::textColourId, Theme::dimText);
    summary.setFont (torq::FontOptions (12.0f));

    refresh();
}

SequenceLibraryView::~SequenceLibraryView()
{
    setPreview (nullptr);
    tree.setRootItem (nullptr);
}

void SequenceLibraryView::setPreview (SequencePreview* p)
{
    if (preview != nullptr)
        preview->onChange = nullptr;

    preview = p;

    if (preview != nullptr)
        preview->onChange = [this] { previewChanged(); };

    previewChanged();
}

bool SequenceLibraryView::isPlaying (const torq::File& file) const
{
    return preview != nullptr && preview->getState() != SequencePreview::State::stopped && preview->getFile() == file;
}

void SequenceLibraryView::clicked (const torq::File& file)
{
    if (preview == nullptr)
        return;

    // The click that selected it has already started it.
    if (std::exchange (startedBySelecting, torq::File()) == file)
        return;

    // A second click on the one playing stops it.
    if (isPlaying (file))
        preview->stop();
    else
        preview->play (file);
}

void SequenceLibraryView::selected (const torq::File& file)
{
    // Moving through the list while one plays plays each in turn.
    if (preview != nullptr && preview->getState() != SequencePreview::State::stopped && preview->getFile() != file)
    {
        preview->play (file);
        startedBySelecting = file;
    }
}

void SequenceLibraryView::setPlayOn (const SequencePreview::PlayOn& on)
{
    if (preview != nullptr)
        preview->setPlayOn (on);

    if (onPlayOnChanged != nullptr)
        onPlayOnChanged (on);

    previewChanged();
}

void SequenceLibraryView::showPlayOnMenu()
{
    using Kind = SequencePreview::PlayOn::Kind;
    const auto on = preview != nullptr ? preview->getPlayOn() : SequencePreview::PlayOn {};
    const auto instruments = getInstruments != nullptr ? getInstruments() : torq::Array<torq::PluginDescription> {};
    torq::PopupMenu menu, perRole;
    torq::StringArray roleNames;

    for (auto& role : SequenceLibrary::roles())
        if (role.name != "Kits" && role.name != "Inbox")
            roleNames.add (role.name);

    // Each role: its own voice (1000 + 100 * role), or an instrument (+ 1 + its index).
    for (int r = 0; r < roleNames.size(); ++r)
    {
        torq::PopupMenu choices;
        const auto chosen = on.forRole.find (roleNames[r]);
        choices.addItem (1000 + 100 * r, "Its Own Voice", true, chosen == on.forRole.end());

        for (int i = 0; i < instruments.size() && i < 99; ++i)
            choices.addItem (1001 + 100 * r + i, Instrument::title (instruments[i]), true, chosen != on.forRole.end() && chosen->second.isDuplicateOf (instruments[i]));

        perRole.addSubMenu (roleNames[r] + (chosen != on.forRole.end() ? ": " + chosen->second.name : torq::String()), choices);
    }

    menu.addSectionHeader ("Preview On");
    menu.addItem (2, "The Selected Track's Instrument (Preset Fallback)", true, on.kind == Kind::selectedTrack);
    menu.addItem (1, "Each One's Own Voice", true, on.kind == Kind::own);
    menu.addItem (3, "A Plug-in for Each Role", true, on.kind == Kind::perRole);
    menu.addSubMenu ("Choose the Plug-ins", perRole);

    torq::Component::SafePointer<SequenceLibraryView> safe (this);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (playOnButton), [safe, on, instruments, roleNames] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        auto next = on;

        if (result >= 1 && result <= 3)
            next.kind = result == 1 ? Kind::own : result == 2 ? Kind::selectedTrack : Kind::perRole;
        else if (result >= 1000)
        {
            const auto role = roleNames[(result - 1000) / 100];
            const auto index = (result - 1000) % 100 - 1;

            if (index < 0)
                next.forRole.erase (role);
            else
                next.forRole[role] = instruments[index];

            next.kind = Kind::perRole;   // choosing one means using them
        }

        safe->setPlayOn (next);
    });
}

void SequenceLibraryView::previewChanged()
{
    const auto said = preview != nullptr ? preview->describe() : torq::String();
    summary.setText (said.isNotEmpty() ? said : countText, torq::dontSendNotification);
    stopButton.setEnabled (preview != nullptr && preview->getState() != SequencePreview::State::stopped);

    using Kind = SequencePreview::PlayOn::Kind;
    const auto kind = preview != nullptr ? preview->getPlayOn().kind : Kind::selectedTrack;
    playOnButton.setButtonText (kind == Kind::selectedTrack ? "On: Selected Track" : kind == Kind::perRole ? "On: Role Plug-ins" : "On: Own Voice");
    tree.repaint();
}

torq::var SequenceLibraryView::dragDescriptionFor (const torq::File& file)
{
    return dragPrefix + file.getFullPathName();
}

torq::File SequenceLibraryView::fileOfDrag (const torq::var& description)
{
    const auto text = description.toString();
    return text.startsWith (dragPrefix) ? torq::File (text.substring (dragPrefix.length())) : torq::File();
}

void SequenceLibraryView::setSort (SequenceLibrary::Sort s)
{
    sortBy = s;
    sortBox.setSelectedItemIndex ((int) s, torq::dontSendNotification);
    rebuild();
}

void SequenceLibraryView::setFavouritesOnly (bool on)
{
    favouritesButton.setToggleState (on, torq::dontSendNotification);
    rebuild();
}

void SequenceLibraryView::setFitsSession (bool on)
{
    fitsButton.setToggleState (on, torq::dontSendNotification);
    rebuild();
}

void SequenceLibraryView::setGroup (SequenceLibrary::Group g)
{
    if (groupBy != g)
        openness.reset();

    groupBy = g;
    groupBox.setSelectedItemIndex ((int) g, torq::dontSendNotification);
    rebuild();
}

SequenceLibrary::Filters SequenceLibraryView::getFilters() const
{
    auto f = picked;
    f.search = search.getText().trim();
    f.favourites = favouritesButton.getToggleState();
    f.fitsSession = fitsButton.getToggleState();
    return f;
}

void SequenceLibraryView::setFilters (const SequenceLibrary::Filters& f)
{
    picked = f;
    picked.search = {};
    picked.favourites = picked.fitsSession = false;
    search.setText (f.search, false);
    favouritesButton.setToggleState (f.favourites, torq::dontSendNotification);
    fitsButton.setToggleState (f.fitsSession, torq::dontSendNotification);
    rebuild();
}

void SequenceLibraryView::showSimilar (const torq::File& file)
{
    const auto entry = std::find_if (entries.begin(), entries.end(), [&file] (auto& e) { return e.file == file; });

    if (entry == entries.end())
        return;

    setFilters (SequenceLibrary::similarTo (*entry));
    select (file);
}

void SequenceLibraryView::saveSearch (const torq::String& name)
{
    if (const auto error = SequenceLibrary::saveSearch (name, getFilters()); error.isNotEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Save Search", error);

    rebuild();
}

void SequenceLibraryView::applySearch (const torq::String& name)
{
    for (auto& [saved, filters] : SequenceLibrary::savedSearches())
        if (saved == name)
        {
            setFilters (filters);
            return;
        }
}

torq::StringArray SequenceLibraryView::shownSearches() const
{
    torq::StringArray names;

    if (root != nullptr)
        for (int i = 0; i < root->getNumSubItems(); ++i)
            if (auto* searches = dynamic_cast<SearchesItem*> (root->getSubItem (i)))
                for (int j = 0; j < searches->getNumSubItems(); ++j)
                    if (auto* s = dynamic_cast<SearchItem*> (searches->getSubItem (j)))
                        names.add (s->getName());

    return names;
}

void SequenceLibraryView::askForProperties (const torq::File& file)
{
    const auto entry = std::find_if (entries.begin(), entries.end(), [&file] (auto& e) { return e.file == file; });

    if (entry == entries.end() || entry->factory)
        return;

    SequencePropertiesDialog::Options options;
    options.title = entry->isKit ? "Kit Properties" : "Sequence Properties";
    options.intro = entry->name;
    options.isKit = entry->isKit;
    options.styles = SequenceLibrary::stylesIn (entries);
    torq::Component::SafePointer<SequenceLibraryView> safe (this);

    SequencePropertiesDialog::show (this, options, SequenceLibrary::propertiesOf (*entry), [safe, file] (const SequencePropertiesDialog::Result& r)
    {
        if (const auto error = SequenceLibrary::setProperties (file, r.properties); error.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Properties", error);

        if (safe != nullptr)
            safe->refresh();
    });
}

void SequenceLibraryView::showFiltersMenu()
{
    torq::PopupMenu menu, styles, energies, bars, keys, character, show, searches;
    const auto styleList = SequenceLibrary::stylesIn (entries);
    const auto keyList = SequenceLibrary::keysIn (entries);
    torq::StringArray genres;

    for (auto& s : styleList)
        genres.addIfNotAlreadyThere (SequenceFile::splitStyle (s).first);

    // Styles: 1000 any; 1001 on, each genre's whole, then its styles.
    torq::StringArray styleIds;
    styles.addItem (1000, "Any Style", true, picked.style.isEmpty());

    for (auto& genre : genres)
    {
        styles.addSeparator();
        styleIds.add (genre);
        styles.addItem (1000 + styleIds.size(), "All " + genre, true, picked.style == genre);

        for (auto& s : styleList)
            if (SequenceFile::splitStyle (s).first == genre)
            {
                styleIds.add (s);
                styles.addItem (1000 + styleIds.size(), "    " + SequenceFile::splitStyle (s).second, true, picked.style == s);
            }
    }

    energies.addItem (200, "Any Energy", true, picked.energy == 0);

    for (int e = 1; e <= 5; ++e)
        energies.addItem (200 + e, torq::String (e) + (e == 1 ? " (intro tool)" : e == 5 ? " (peak)" : ""), true, picked.energy == e);

    bars.addItem (300, "Any Length", true, picked.bars == 0);

    for (int b : { 1, 2, 4, 8 })
        bars.addItem (300 + b, torq::String (b) + (b == 1 ? " bar" : " bars"), true, picked.bars == b);

    keys.addItem (2000, "Any Key", true, picked.key.isEmpty());

    for (int i = 0; i < keyList.size(); ++i)
        keys.addItem (2001 + i, keyList[i], true, NoteTools::parseKey (picked.key).has_value() && NoteTools::parseKey (picked.key) == NoteTools::parseKey (keyList[i]));

    const auto& pairs = SequenceFile::characterPairs();

    for (size_t i = 0; i < pairs.size(); ++i)
    {
        character.addItem (400 + (int) i * 2, pairs[i].first, true, picked.character.contains (pairs[i].first));
        character.addItem (401 + (int) i * 2, pairs[i].second, true, picked.character.contains (pairs[i].second));
        character.addSeparator();
    }

    show.addItem (500, "Presets and Mine", true, picked.source == SequenceLibrary::Filters::Source::both);
    show.addItem (501, "Presets Only", true, picked.source == SequenceLibrary::Filters::Source::presets);
    show.addItem (502, "Mine Only", true, picked.source == SequenceLibrary::Filters::Source::mine);

    const auto saved = SequenceLibrary::savedSearches();

    for (size_t i = 0; i < saved.size(); ++i)
        searches.addItem (3000 + (int) i, saved[i].first);

    const auto ticked = [] (const torq::String& name, bool on) { return on ? name + torq::String::fromUTF8 (" \xe2\x80\xa2") : name; };
    menu.addSubMenu (ticked ("Style", picked.style.isNotEmpty()), styles, ! styleList.isEmpty());
    menu.addSubMenu (ticked ("Energy", picked.energy > 0), energies);
    menu.addSubMenu (ticked ("Bars", picked.bars > 0), bars);
    menu.addSubMenu (ticked ("Key", picked.key.isNotEmpty()), keys, ! keyList.isEmpty());
    menu.addSubMenu (ticked ("Character", ! picked.character.isEmpty()), character);
    menu.addSubMenu (ticked ("Show", picked.source != SequenceLibrary::Filters::Source::both), show);

    if (picked.role.isNotEmpty())
        menu.addItem (610, "Only " + picked.role, true, true);

    if (picked.nearEnergy > 0)
        menu.addItem (611, "Nearest Energy " + torq::String (picked.nearEnergy) + " First", true, true);

    menu.addSeparator();
    menu.addItem (600, "Save Search...", ! getFilters().isEmpty());
    menu.addSubMenu ("Saved Searches", searches, ! saved.empty());
    menu.addItem (601, "Clear Filters", ! getFilters().isEmpty());
    menu.addSeparator();
    menu.addItem (602, "Transpose Drops to the Session's Key", true, SequenceLibrary::transposesDrops());

    torq::Component::SafePointer<SequenceLibraryView> safe (this);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (filtersButton), [safe, styleIds, keyList, saved] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        auto& c = safe->picked;
        const auto& pairList = SequenceFile::characterPairs();

        if (result >= 1000 && result <= 1000 + styleIds.size())
            c.style = result == 1000 ? torq::String() : styleIds[result - 1001];
        else if (result >= 200 && result <= 205)
            c.energy = result - 200;
        else if (result >= 300 && result <= 308)
            c.bars = result - 300;
        else if (result >= 2000 && result <= 2000 + keyList.size())
            c.key = result == 2000 ? torq::String() : keyList[result - 2001];
        else if (result >= 400 && result < 400 + (int) pairList.size() * 2)
        {
            // A pole, ticked or not; its opposite goes.
            const auto& pair = pairList[(size_t) (result - 400) / 2];
            const auto pole = (result - 400) % 2 == 0 ? pair.first : pair.second;
            const auto had = c.character.contains (pole);
            c.character.removeString (pair.first);
            c.character.removeString (pair.second);

            if (! had)
                c.character.add (pole);
        }
        else if (result >= 500 && result <= 502)
            c.source = (SequenceLibrary::Filters::Source) (result - 500);
        else if (result == 610)
            c.role = {};
        else if (result == 611)
            c.nearEnergy = 0;
        else if (result == 601)
        {
            safe->setFilters ({});
            return;
        }
        else if (result == 602)
        {
            SequenceLibrary::setTransposesDrops (! SequenceLibrary::transposesDrops());

            if (safe->onTransposeDropsChanged != nullptr)
                safe->onTransposeDropsChanged (SequenceLibrary::transposesDrops());

            return;
        }
        else if (result >= 3000 && result < 3000 + (int) saved.size())
        {
            safe->setFilters (saved[(size_t) result - 3000].second);
            return;
        }
        else if (result == 600)
        {
            auto* box = new torq::AlertWindow ("Save Search", "Saves these filters by name, shown under Saved Searches above the folders:\n" + safe->getFilters().describe(),
                                               torq::MessageBoxIconType::NoIcon, safe.getComponent());
            box->addTextEditor ("name", safe->picked.style.isNotEmpty() ? SequenceFile::styleName (safe->picked.style) : torq::String(), "Name");
            box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
            box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
            box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, box] (int chosenButton)
            {
                if (chosenButton == 1 && safe != nullptr)
                    safe->saveSearch (box->getTextEditorContents ("name"));
            }), true);
            return;
        }

        safe->rebuild();
    });
}

void SequenceLibraryView::setFolder (const torq::File& folder)
{
    if (folder == library.getFolder())
        return;

    if (preview != nullptr)
        preview->stop();

    library = SequenceLibrary (folder);
    library.makeFolders();
    openness.reset();
    folderButton.setTooltip ("Show the library's folder in the Finder: " + library.getFolder().getFullPathName());
    refresh();
}

torq::Array<torq::File> SequenceLibraryView::selectedFiles() const
{
    torq::Array<torq::File> files;

    for (int i = 0; i < tree.getNumSelectedItems(); ++i)
        if (auto* s = dynamic_cast<SequenceItem*> (tree.getSelectedItem (i)))
            files.add (s->getEntry().file);

    return files;
}

void SequenceLibraryView::rateSelected (int rating)
{
    torq::String error;

    for (auto& f : selectedFiles())
        if (error.isEmpty())
            error = SequenceLibrary::setRating (f, rating);

    refresh();

    if (error.isNotEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Rating", error);
}

void SequenceLibraryView::toggleFavouriteSelected()
{
    const auto files = selectedFiles();
    const auto all = std::all_of (files.begin(), files.end(), [this] (const torq::File& f)
    {
        return std::any_of (entries.begin(), entries.end(), [&f] (auto& e) { return e.file == f && e.favourite; });
    });
    torq::String error;

    for (auto& f : files)
        if (error.isEmpty())
            error = SequenceLibrary::setFavourite (f, ! all);

    refresh();

    if (error.isNotEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Favourite", error);
}

bool SequenceLibraryView::keyPressed (const torq::KeyPress& key)
{
    if (preview != nullptr && preview->getState() != SequencePreview::State::stopped
        && ! search.hasKeyboardFocus (true)
        && ! key.getModifiers().isAnyModifierKeyDown()
        && (key.isKeyCode (torq::KeyPress::spaceKey) || key.isKeyCode (torq::KeyPress::escapeKey)))
    {
        preview->stop();
        return true;
    }

    if (selectedFiles().isEmpty() || key.getModifiers().isAnyModifierKeyDown())
        return false;

    const auto code = key.getKeyCode();

    if (code >= '0' && code <= '5')
    {
        rateSelected (code - '0');
        return true;
    }

    if (code == 'f' || code == 'F')
    {
        toggleFavouriteSelected();
        return true;
    }

    return false;
}

bool SequenceLibraryView::shouldDropFilesWhenDraggedExternally (const torq::DragAndDropTarget::SourceDetails& details, torq::StringArray& files, bool& canMoveFiles)
{
    const auto file = fileOfDrag (details.description);

    if (! file.existsAsFile())
        return false;

    files.add (file.getFullPathName());
    canMoveFiles = false;
    return true;
}

torq::int64 SequenceLibraryView::folderStamp() const
{
    torq::int64 latest = 0, count = 0;

    for (const auto& found : torq::RangedDirectoryIterator (library.getFolder(), true, "*", torq::File::findFilesAndDirectories))
    {
        latest = torq::jmax (latest, found.getModificationTime().toMilliseconds());
        ++count;
    }

    return latest * 1000 + count;
}

void SequenceLibraryView::refresh()
{
    stamp = folderStamp();
    entries = library.scan();
    folderPaths = library.folders();

    // The factory presets, under Presets.
    for (auto e : SequenceLibrary (SequenceLibrary::factoryFolder()).scan())
    {
        e.path.insert (0, SequenceLibrary::factoryName);
        entries.push_back (std::move (e));
    }

    rebuild();
}

void SequenceLibraryView::setSearch (const torq::String& text)
{
    search.setText (text, false);
    rebuild();
}

void SequenceLibraryView::rebuild()
{
    const auto wasSelected = selectedFiles();

    // The folders opened by hand are kept, not those a search or filter opened.
    if (root != nullptr && ! shownNarrowed)
        openness = root->getOpennessState();

    tree.setRootItem (nullptr);
    root = std::make_unique<FolderItem> (*this, "Sequences");
    const auto filters = getFilters();
    const auto fits = filters.fitsSession;
    const auto narrowed = ! filters.isEmpty();
    shownKey = getSessionKey != nullptr ? getSessionKey().trim() : torq::String();

    const auto passes = [&] (const SequenceLibrary::Entry& e)
    {
        return SequenceLibrary::passes (e, filters, shownKey);
    };

    // Saved Searches first, each with what it finds now.
    if (const auto saved = SequenceLibrary::savedSearches(); ! saved.empty())
    {
        auto* searches = new SearchesItem();
        root->addSubItem (searches);

        for (auto& [name, f] : saved)
            searches->addSubItem (new SearchItem (*this, name, f.describe(), (int) std::count_if (entries.begin(), entries.end(), [&] (auto& e)
            {
                return SequenceLibrary::passes (e, f, shownKey);
            })));
    }

    // Grouped by style, key or energy: those groups in order, each with its roles in their order.
    if (! groupedByRole())
    {
        std::vector<std::pair<torq::String, int>> groups;   // the group, and its place

        for (auto& e : entries)
        {
            if (! passes (e))
                continue;

            const auto group = SequenceLibrary::groupPath (e, groupBy)[0];
            int place = 0;

            if (groupBy == SequenceLibrary::Group::key)
                place = NoteTools::parseKey (e.key).has_value() ? NoteTools::parseKey (e.key)->root * 100 + NoteTools::modes().indexOf (NoteTools::parseKey (e.key)->mode) : 100000;
            else if (groupBy == SequenceLibrary::Group::energy)
                place = e.energy > 0 ? e.energy : 100;
            else
                place = e.style.isEmpty() ? 1 : 0;

            if (std::none_of (groups.begin(), groups.end(), [&] (auto& g) { return g.first == group; }))
                groups.push_back ({ group, place });
        }

        std::sort (groups.begin(), groups.end(), [] (auto& a, auto& b) { return a.second != b.second ? a.second < b.second : a.first.compareNatural (b.first) < 0; });

        for (auto& [group, place] : groups)
            for (auto& role : SequenceLibrary::roles())
                if (std::any_of (entries.begin(), entries.end(), [&] (auto& e) { return passes (e) && SequenceLibrary::groupPath (e, groupBy) == torq::StringArray { group, role.name }; }))
                    root->folder (group).folder (role.name);
    }

    // Presets first, its roles and sub-roles in their order (those holding presets that are shown).
    if (groupedByRole() && std::any_of (entries.begin(), entries.end(), [&] (auto& e) { return e.factory && passes (e); }))
    {
        auto& presets = root->folder (SequenceLibrary::factoryName);

        for (auto& role : SequenceLibrary::roles())
            for (auto& sub : torq::StringArray (role.subRoles).isEmpty() ? torq::StringArray { "" } : role.subRoles)
                for (auto& e : entries)
                    if (e.factory && passes (e) && e.path[1] == role.name && (sub.isEmpty() || e.path[2] == sub))
                    {
                        auto& r = presets.folder (role.name);

                        if (sub.isNotEmpty())
                            r.folder (sub);

                        break;
                    }
    }

    // Every folder, empty ones too: the roles and their sub-roles in their order, then the user's
    // own below them. A search or filter shows the roles and the folders holding what it finds.
    for (auto& path : narrowed || ! groupedByRole() ? std::vector<torq::StringArray> {} : folderPaths)
    {
        auto* at = root.get();

        for (auto& part : path)
            at = &at->folder (part);
    }

    if (groupedByRole())
        for (auto& role : SequenceLibrary::roles())
            root->folder (role.name);

    shownNarrowed = narrowed;
    int shown = 0;

    // In the order of the folders they show in; each keeps its own entry (its own path).
    std::vector<SequenceLibrary::Entry> ordered;
    std::map<torq::String, const SequenceLibrary::Entry*> byFile;

    for (auto& e : entries)
        if (passes (e))
        {
            auto shownAt = e;
            shownAt.path = SequenceLibrary::groupPath (e, groupBy);
            ordered.push_back (std::move (shownAt));
            byFile[e.file.getFullPathName()] = &e;
        }

    SequenceLibrary::sort (ordered, sortBy, filters.nearEnergy);

    for (auto& e : ordered)
    {
        auto* at = root.get();
        ++at->count;

        for (auto& part : e.path)
        {
            at = &at->folder (part);
            ++at->count;
        }

        at->addSubItem (new SequenceItem (*this, *byFile[e.file.getFullPathName()]));
        ++shown;
    }

    tree.setRootItem (root.get());

    if (! narrowed && openness != nullptr)
        root->restoreOpennessState (*openness);

    // With a search or filter, every folder holding a match is open.
    if (narrowed || (! groupedByRole() && openness == nullptr))
    {
        std::function<void (torq::TreeViewItem&)> openAll = [&] (torq::TreeViewItem& item)
        {
            item.setOpen (true);

            for (int i = 0; i < item.getNumSubItems(); ++i)
                openAll (*item.getSubItem (i));
        };

        openAll (*root);
    }

    // What was selected stays selected (a rating or a rescan doesn't lose it).
    std::function<void (torq::TreeViewItem&)> reselect = [&] (torq::TreeViewItem& item)
    {
        for (int i = 0; i < item.getNumSubItems(); ++i)
        {
            auto* sub = item.getSubItem (i);

            if (auto* s = dynamic_cast<SequenceItem*> (sub); s != nullptr && wasSelected.contains (s->getEntry().file))
                sub->setSelected (true, false, torq::dontSendNotification);

            reselect (*sub);
        }
    };

    reselect (*root);

    const auto noun = [] (int n) { return torq::String (n) + (n == 1 ? " sequence" : " sequences"); };
    countText = ! narrowed ? noun (shown) : torq::String (shown) + " of " + torq::String ((int) entries.size()) + " match";

    if (fits && ! NoteTools::parseKey (shownKey).has_value())
        countText << " (the session has no key)";
    else if (fits)
        countText << " in " << shownKey;

    if (! picked.isEmpty())
        countText << ": " << picked.describe();

    filtersButton.setButtonText (picked.isEmpty() ? "Filters" : torq::String::fromUTF8 ("Filters \xe2\x80\xa2"));

    previewChanged();
}

torq::StringArray SequenceLibraryView::shownFolders() const
{
    torq::StringArray names;

    std::function<void (const torq::TreeViewItem&)> walk = [&] (const torq::TreeViewItem& item)
    {
        for (int i = 0; i < item.getNumSubItems(); ++i)
            if (auto* f = dynamic_cast<const FolderItem*> (item.getSubItem (i)))
            {
                names.add (SequenceLibrary::nameOf (f->path()));
                walk (*f);
            }
    };

    if (root != nullptr)
        walk (*root);

    return names;
}

std::vector<torq::File> SequenceLibraryView::shownFiles() const
{
    std::vector<torq::File> files;

    std::function<void (torq::TreeViewItem*)> walk = [&] (torq::TreeViewItem* item)
    {
        if (auto* s = dynamic_cast<SequenceItem*> (item))
            files.push_back (s->getEntry().file);

        for (int i = 0; i < item->getNumSubItems(); ++i)
            walk (item->getSubItem (i));
    };

    if (root != nullptr)
        walk (root.get());

    return files;
}

void SequenceLibraryView::timerCallback()
{
    if (folderStamp() != stamp)
        refresh();
    else if (fitsButton.getToggleState() && getSessionKey != nullptr && getSessionKey().trim() != shownKey)
        rebuild();
}

void SequenceLibraryView::visibilityChanged()
{
    if (isShowing())
    {
        refresh();
        startTimer (3000);
    }
    else
    {
        stopTimer();

        if (preview != nullptr)
            preview->stop();
    }
}

void SequenceLibraryView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);
}

void SequenceLibraryView::resized()
{
    auto r = getLocalBounds().reduced (6);
    auto top = r.removeFromTop (26);
    folderButton.setBounds (top.removeFromRight (64));
    top.removeFromRight (4);
    newButton.setBounds (top.removeFromRight (56));
    top.removeFromRight (6);
    search.setBounds (top);
    r.removeFromTop (4);
    auto order = r.removeFromTop (24);
    const auto third = (order.getWidth() - 8) / 3;
    sortBox.setBounds (order.removeFromLeft (third));
    order.removeFromLeft (4);
    groupBox.setBounds (order.removeFromLeft (third));
    order.removeFromLeft (4);
    filtersButton.setBounds (order);
    r.removeFromTop (4);
    auto filters = r.removeFromTop (24);
    importButton.setBounds (filters.removeFromRight (70));
    filters.removeFromRight (6);
    const auto half = (filters.getWidth() - 4) / 2;
    favouritesButton.setBounds (filters.removeFromLeft (half));
    filters.removeFromLeft (4);
    fitsButton.setBounds (filters);
    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (24);
    stopButton.setBounds (bottom.removeFromRight (56).reduced (0, 1));
    bottom.removeFromRight (4);
    playOnButton.setBounds (bottom.removeFromRight (124).reduced (0, 1));
    summary.setBounds (bottom);
    tree.setBounds (r);
}

torq::String SequenceLibraryView::selectedFolder() const
{
    auto* item = tree.getSelectedItem (0);

    if (item != nullptr && dynamic_cast<FolderItem*> (item) == nullptr)
        item = item->getParentItem();

    if (auto* folder = dynamic_cast<FolderItem*> (item))
        return groupedByRole() ? SequenceLibrary::nameOf (ownPathFor (folder->path())) : folder->path()[1];

    return {};
}

bool SequenceLibraryView::isFactoryPath (const torq::StringArray& path)
{
    return path[0] == SequenceLibrary::factoryName;
}

torq::StringArray SequenceLibraryView::ownPathFor (const torq::StringArray& path)
{
    if (! isFactoryPath (path))
        return path;

    auto own = path;
    own.remove (0);
    return own;
}

void SequenceLibraryView::copyToLibrary (const torq::Array<torq::File>& files)
{
    torq::StringArray errors;
    torq::File first;

    for (auto& file : files)
    {
        const auto entry = std::find_if (entries.begin(), entries.end(), [&file] (auto& e) { return e.file == file; });

        if (entry == entries.end())
            continue;

        torq::String error;
        const auto copied = library.moveInto (file, ownPathFor (entry->path), true, error);

        if (error.isNotEmpty())
            errors.add (file.getFileName() + ": " + error);
        else if (first == torq::File())
            first = copied;
    }

    refresh();

    if (first != torq::File())
        select (first);

    if (! errors.isEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Copy to My Library", errors.joinIntoString ("\n"));
}

void SequenceLibraryView::folderMenu (const torq::StringArray& path)
{
    if (path.isEmpty())
        return;

    // Presets' folders: new sequences and copies go to the user's folder of the same role.
    if (isFactoryPath (path))
    {
        torq::Array<torq::File> presets;

        for (auto& e : entries)
            if (e.factory && e.path.joinIntoString ("/").startsWith (path.joinIntoString ("/")) && ! e.isKit)
                presets.add (e.file);

        torq::PopupMenu menu;
        menu.addItem (1, "New Sequence Here...", onNew != nullptr && path.size() > 1);
        menu.addItem (2, "Copy to My Library", ! presets.isEmpty());
        menu.addItem (3, "Save as Kit...", ! presets.isEmpty() && presets.size() <= 16);
        const torq::Component::SafePointer<SequenceLibraryView> safe (this);
        menu.showMenuAsync (torq::PopupMenu::Options(), [safe, path, presets] (int result)
        {
            if (safe == nullptr)
                return;

            if (result == 1 && safe->onNew != nullptr)
                safe->onNew (SequenceLibrary::nameOf (ownPathFor (path)));
            else if (result == 2)
                safe->copyToLibrary (presets);
            else if (result == 3)
                safe->askToMakeKit (presets, path[path.size() - 1]);
        });

        return;
    }

    const auto fixed = SequenceLibrary::isFixed (path);
    const auto dir = library.folderAt (path);
    torq::PopupMenu menu;
    const auto sequences = library.sequencesIn (path);
    menu.addItem (1, "New Sequence Here...", onNew != nullptr);
    menu.addItem (2, "New Folder...");
    menu.addSeparator();
    menu.addItem (6, "Save as Kit...", ! sequences.isEmpty());
    menu.addItem (7, "Import MIDI Files Here...");
    menu.addItem (8, "Save as Pack...");
    menu.addSeparator();
    menu.addItem (3, "Show in Finder");
    menu.addItem (4, "Rename...", ! fixed);
    menu.addItem (5, "Move to Trash", ! fixed);

    const torq::Component::SafePointer<SequenceLibraryView> safe (this);
    menu.showMenuAsync (torq::PopupMenu::Options(), [safe, path, dir, sequences] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        if (result == 6)
            safe->askToMakeKit (sequences, path[path.size() - 1]);
        else if (result == 7)
            safe->askToImportMidi (SequenceLibrary::nameOf (path));
        else if (result == 8)
            safe->askToSavePack (path);
        else if (result == 1)
        {
            if (safe->onNew != nullptr)
                safe->onNew (SequenceLibrary::nameOf (path));
        }
        else if (result == 3)
        {
            dir.revealToUser();
        }
        else if (result == 5)
        {
            if (dir.moveToTrash())
                safe->refresh();
        }
        else
        {
            const auto renaming = result == 4;
            auto* box = new torq::AlertWindow (renaming ? "Rename Folder" : "New Folder",
                                               renaming ? torq::String() : "In " + SequenceLibrary::nameOf (path) + ".",
                                               torq::MessageBoxIconType::NoIcon, safe.getComponent());
            box->addTextEditor ("name", renaming ? path[path.size() - 1] : torq::String ("New Folder"), "Name");
            box->addButton (renaming ? "Rename" : "Make", 1, torq::KeyPress (torq::KeyPress::returnKey));
            box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
            box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, path, dir, box, renaming] (int chosen)
            {
                if (chosen != 1 || safe == nullptr)
                    return;

                const auto name = box->getTextEditorContents ("name").trim();
                torq::String error;

                if (renaming)
                {
                    const auto legal = torq::File::createLegalFileName (name);
                    const auto target = dir.getSiblingFile (legal);

                    if (legal.isEmpty())
                        error = "A folder needs a name.";
                    else if (target.exists() && target != dir)
                        error = "There is already a folder called " + legal + " there.";
                    else if (target != dir && ! dir.moveFileTo (target))
                        error = "The folder could not be renamed.";
                }
                else
                {
                    error = safe->library.makeFolder (path, name);
                }

                if (error.isNotEmpty())
                    torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, renaming ? "Rename Folder" : "New Folder", error);

                safe->refresh();
            }), true);
        }
    });
}

void SequenceLibraryView::dropInto (const torq::StringArray& path, const torq::StringArray& files, bool copy)
{
    torq::StringArray errors;
    torq::File first;

    for (auto& f : files)
    {
        const torq::File file (f);

        if (! SequenceFile::isSequenceOrKit (file))
            continue;

        // From outside the library it is always a copy, so the Finder's file stays where it is.
        const auto inLibrary = file.isAChildOf (library.getFolder());

        if (preview != nullptr && preview->getFile() == file && ! copy && inLibrary)
            preview->stop();

        torq::String error;
        const auto moved = library.moveInto (file, path, copy || ! inLibrary, error);

        if (error.isNotEmpty())
            errors.add (file.getFileName() + ": " + error);
        else if (first == torq::File())
            first = moved;
    }

    refresh();

    if (first != torq::File())
        select (first);

    if (! errors.isEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, copy ? "Copy Sequence" : "Move Sequence", errors.joinIntoString ("\n"));
}

void SequenceLibraryView::select (const torq::File& file)
{
    std::function<bool (torq::TreeViewItem&)> find = [&] (torq::TreeViewItem& item)
    {
        for (int i = 0; i < item.getNumSubItems(); ++i)
        {
            auto* sub = item.getSubItem (i);

            if (auto* s = dynamic_cast<SequenceItem*> (sub); s != nullptr && s->getEntry().file == file)
            {
                for (auto* p = sub->getParentItem(); p != nullptr; p = p->getParentItem())
                    p->setOpen (true);

                sub->setSelected (true, true, torq::dontSendNotification);
                tree.scrollToKeepItemVisible (sub);
                return true;
            }

            if (find (*sub))
                return true;
        }

        return false;
    };

    if (root != nullptr)
        find (*root);
}

void SequenceLibraryView::askToMakeKit (const torq::Array<torq::File>& sequences, const torq::String& suggestedName)
{
    if (sequences.isEmpty())
        return;

    auto* box = new torq::AlertWindow ("Make Kit", "Saves the " + torq::String (sequences.size()) + (sequences.size() == 1 ? " sequence" : " sequences")
                                                       + " as a kit in Kits: one file holding every part with its voice. Dropped into a session, "
                                                         "it makes a track for each part under a folder track named for the kit.",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", suggestedName, "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<SequenceLibraryView> (this), box, sequences] (int chosen)
    {
        if (chosen != 1 || safe == nullptr)
            return;

        torq::String error;
        const auto kit = safe->library.saveKit (box->getTextEditorContents ("name"), sequences, error);
        safe->refresh();

        if (error.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Make Kit", error);
        else
            safe->select (kit);
    }), true);
}

void SequenceLibraryView::askToExportMidi (const torq::File& file)
{
    const auto start = torq::File::getSpecialLocation (torq::File::userDocumentsDirectory).getChildFile (file.getFileNameWithoutExtension() + ".mid");
    chooser = std::make_unique<torq::FileChooser> ("Export MIDI File", start, "*.mid");
    const auto flags = torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles | torq::FileBrowserComponent::warnAboutOverwriting;

    chooser->launchAsync (flags, [file] (const torq::FileChooser& fc)
    {
        const auto target = fc.getResult();

        if (target == torq::File())
            return;

        torq::String error;
        std::vector<SequenceFile::Sequence> parts;

        if (file.hasFileExtension (SequenceKit::extension))
        {
            if (auto kit = SequenceKit::load (file, error))
                parts = std::move (kit->parts);
        }
        else if (auto q = SequenceFile::load (file, error))
        {
            parts.push_back (std::move (*q));
        }

        if (error.isEmpty())
            error = SequenceMidi::exportFile (parts, target.withFileExtension (".mid"));

        if (error.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Export MIDI File", error);
    });
}

void SequenceLibraryView::askToImportMidi (const torq::String& folder)
{
    chooser = std::make_unique<torq::FileChooser> ("Import MIDI Files", torq::File::getSpecialLocation (torq::File::userHomeDirectory), "*.mid;*.midi");
    const auto flags = torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles | torq::FileBrowserComponent::canSelectMultipleItems;

    chooser->launchAsync (flags, [safe = torq::Component::SafePointer<SequenceLibraryView> (this), folder] (const torq::FileChooser& fc)
    {
        const auto files = fc.getResults();

        if (safe == nullptr || files.isEmpty())
            return;

        auto& self = *safe;
        self.library.makeFolders();
        const auto folders = self.library.folderNames();
        const auto instruments = self.getInstruments != nullptr ? self.getInstruments() : torq::Array<torq::PluginDescription>();
        torq::StringArray voices { "None: play on the instrument of the track it is dropped on" };

        for (auto& d : instruments)
            voices.add (Instrument::title (d));

        auto* box = new torq::AlertWindow ("Import MIDI Files",
                                           "Each track with notes in " + (files.size() == 1 ? files[0].getFileName() : torq::String (files.size()) + " files")
                                               + " becomes a sequence, with the file's tempo, time signature and key, as long as whole bars.",
                                           torq::MessageBoxIconType::NoIcon, safe.getComponent());
        box->addComboBox ("folder", folders, "Folder");
        box->getComboBoxComponent ("folder")->setSelectedItemIndex (torq::jmax (0, folders.indexOf (folder)));
        box->addComboBox ("voice", voices, "Instrument");
        box->getComboBoxComponent ("voice")->setSelectedItemIndex (0);
        box->addButton ("Import", 1, torq::KeyPress (torq::KeyPress::returnKey));
        box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
        box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, box, files, folders, instruments] (int chosen)
        {
            if (chosen != 1 || safe == nullptr)
                return;

            const auto path = SequenceLibrary::pathOf (folders[box->getComboBoxComponent ("folder")->getSelectedItemIndex()]);
            const auto voiceIndex = box->getComboBoxComponent ("voice")->getSelectedItemIndex() - 1;
            std::shared_ptr<const torq::XmlElement> voice;

            if (torq::isPositiveAndBelow (voiceIndex, instruments.size()))
                voice = SequenceFile::voiceFor (instruments[voiceIndex]);

            torq::Array<torq::File> fileArray;

            for (auto& f : files)
                fileArray.add (f);

            torq::StringArray errors;
            const auto made = safe->library.importMidi (fileArray, path, voice, errors);
            safe->refresh();

            if (! made.isEmpty())
                safe->select (made[0]);

            if (! errors.isEmpty())
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Import MIDI Files",
                                                        "Imported " + torq::String (made.size()) + (made.size() == 1 ? " sequence." : " sequences.")
                                                            + "\n\n" + errors.joinIntoString ("\n"));
        }), true);
    });
}

void SequenceLibraryView::askToSavePack (const torq::StringArray& path)
{
    const auto start = torq::File::getSpecialLocation (torq::File::userDocumentsDirectory)
                           .getChildFile (torq::File::createLegalFileName (path.joinIntoString (" ")) + SequenceLibrary::packExtension);
    chooser = std::make_unique<torq::FileChooser> ("Save as Pack", start, torq::String ("*") + SequenceLibrary::packExtension);
    const auto flags = torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles | torq::FileBrowserComponent::warnAboutOverwriting;

    chooser->launchAsync (flags, [safe = torq::Component::SafePointer<SequenceLibraryView> (this), path] (const torq::FileChooser& fc)
    {
        const auto target = fc.getResult();

        if (safe == nullptr || target == torq::File())
            return;

        int count = 0;

        const auto pack = target.withFileExtension (SequenceLibrary::packExtension);

        if (const auto error = safe->library.savePack (path, pack, count); error.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Save as Pack", error);
        else
            safe->summary.setText ("Packed " + torq::String (count) + (count == 1 ? " file" : " files") + " into " + pack.getFileName() + ".", torq::dontSendNotification);
    });
}

void SequenceLibraryView::askToOpenPack()
{
    chooser = std::make_unique<torq::FileChooser> ("Open Pack", torq::File::getSpecialLocation (torq::File::userHomeDirectory),
                                                   torq::String ("*") + SequenceLibrary::packExtension + ";*.zip");
    const auto flags = torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles;

    chooser->launchAsync (flags, [safe = torq::Component::SafePointer<SequenceLibraryView> (this)] (const torq::FileChooser& fc)
    {
        if (safe != nullptr && fc.getResult() != torq::File())
            safe->openPack (fc.getResult());
    });
}

void SequenceLibraryView::openPack (const torq::File& pack)
{
    torq::StringArray errors;
    const auto made = library.openPack (pack, errors);
    refresh();

    if (! made.isEmpty())
        select (made[0]);

    const auto said = "Opened " + torq::String (made.size()) + (made.size() == 1 ? " file" : " files") + " from " + pack.getFileName() + " into the library.";

    if (! errors.isEmpty() || made.isEmpty())
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Open Pack", said + (errors.isEmpty() ? torq::String() : "\n\n" + errors.joinIntoString ("\n")));
    else
        summary.setText (said, torq::dontSendNotification);
}

void SequenceLibraryView::showImportMenu()
{
    torq::PopupMenu menu;
    menu.addItem (1, "MIDI Files...");
    menu.addItem (2, "Pack...");
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (importButton), [safe = torq::Component::SafePointer<SequenceLibraryView> (this)] (int result)
    {
        if (safe == nullptr)
            return;

        if (result == 1)
            safe->askToImportMidi (safe->selectedFolder());
        else if (result == 2)
            safe->askToOpenPack();
    });
}

//==============================================================================
SequenceLibraryView::FolderSetting::FolderSetting (std::function<void (const torq::File&)> onChange) : changed (std::move (onChange))
{
    addAndMakeVisible (where);
    where.setMinimumHorizontalScale (0.6f);
    Theme::follow (where, torq::Label::textColourId, Theme::text);

    addAndMakeVisible (choose);
    choose.setTooltip ("Choose the folder the Sequence Library keeps its sequences and kits in");
    choose.onClick = [this]
    {
        chooser = std::make_unique<torq::FileChooser> ("Sequence Library Folder", SequenceLibrary::defaultFolder());
        chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectDirectories,
                              [safe = torq::Component::SafePointer<FolderSetting> (this)] (const torq::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().isDirectory())
            {
                safe->changed (fc.getResult());
                safe->show();
            }
        });
    };

    addAndMakeVisible (standard);
    standard.setTooltip ("Go back to the standard folder: " + SequenceLibrary::standardFolder().getFullPathName());
    standard.onClick = [this]
    {
        changed ({});
        show();
    };

    show();
}

void SequenceLibraryView::FolderSetting::show()
{
    const auto folder = SequenceLibrary::defaultFolder();
    where.setText (folder.getFullPathName(), torq::dontSendNotification);
    where.setTooltip (folder.getFullPathName());
    standard.setEnabled (folder != SequenceLibrary::standardFolder());
}

void SequenceLibraryView::FolderSetting::resized()
{
    auto r = getLocalBounds();
    standard.setBounds (r.removeFromRight (80).reduced (0, 2));
    r.removeFromRight (6);
    choose.setBounds (r.removeFromRight (80).reduced (0, 2));
    r.removeFromRight (6);
    where.setBounds (r);
}
