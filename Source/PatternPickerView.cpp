#include "PatternPickerView.h"
#include "AudioEngine.h"
#include "SequenceLibraryView.h"
#include "SequencePreview.h"
#include "Theme.h"
#include "TrackColours.h"

namespace
{
    template <typename Fn>
    void editSession (AudioEngine& engine, const torq::String& desc, Fn&& fn)
    {
        auto next = *engine.session.getState();
        if (fn (next))
            engine.session.apply (std::move (next), desc);
    }

    constexpr const char* patternDragPrefix = "torqwave:pattern:";
    constexpr const char* projectPatternDragPrefix = "torqwave:projpat:";
    constexpr int cardHeight = 50;
    constexpr int cardGap = 5;
    constexpr int topBarHeight = 32;
    constexpr int filterBarHeight = 28;
    constexpr int sectionHeaderHeight = 22;
    constexpr int splitBarHeight = 5;

    torq::Colour colourOf (int colourIndex, size_t fallbackIndex)
    {
        if (colourIndex >= 0 && colourIndex < (int) TrackColours::palette.size())
            return torq::Colour (TrackColours::palette[(size_t) colourIndex].argb);

        return torq::Colour (TrackColours::palette[fallbackIndex % TrackColours::palette.size()].argb);
    }

    torq::Colour colourOf (const SessionPattern& pat, size_t index)
    {
        return colourOf (pat.colour, index);
    }

    bool textMatchesSearch (const torq::String& haystack, const torq::String& search)
    {
        const auto trimmed = search.trim();
        if (trimmed.isEmpty())
            return true;

        const auto lower = haystack.toLowerCase();
        torq::StringArray words;
        words.addTokens (trimmed.toLowerCase(), " ", "\"");
        words.removeEmptyStrings();

        for (auto& w : words)
            if (! lower.contains (w))
                return false;

        return true;
    }

    torq::String formatBars (double bars)
    {
        if (bars <= 0.0)
            return {};
        if (torq::exactlyEqual (bars, std::round (bars)))
            return torq::String ((int) std::round (bars)) + "b";
        return torq::String (bars, 1) + "b";
    }

    torq::String entryMeta (const SequenceLibrary::Entry& e)
    {
        torq::StringArray parts;
        if (e.isKit && e.parts > 0)
            parts.add (torq::String (e.parts) + "p");
        if (const auto b = formatBars (e.bars); b.isNotEmpty())
            parts.add (b);
        if (e.key.isNotEmpty())
            parts.add (e.key);
        return parts.joinIntoString (" | ");
    }

    torq::StringArray styleFoldersOf (const SequenceLibrary::Entry& e)
    {
        torq::StringArray out;
        if (e.style.isNotEmpty())
        {
            out.addTokens (e.style, "/", {});
            out.trim();
            out.removeEmptyStrings();
        }
        if (out.isEmpty())
            out.add ("General");
        return out;
    }

    torq::StringArray folderPathForEntry (const SequenceLibrary::Entry& e, PatternPickerView::LibraryGroup group, bool stripKitsRole)
    {
        if (group == PatternPickerView::LibraryGroup::style)
        {
            auto path = styleFoldersOf (e);
            if (! stripKitsRole)
            {
                const auto role = ! e.path.isEmpty() ? e.path[0] : torq::String ("Inbox");
                if (role.isNotEmpty())
                    path.add (role);
            }
            return path;
        }

        if (stripKitsRole)
            return styleFoldersOf (e);

        if (! e.path.isEmpty())
            return e.path;

        return { "Inbox" };
    }

    torq::int64 folderStamp (const torq::File& dir)
    {
        if (! dir.isDirectory())
            return 0;

        torq::int64 stamp = dir.getLastModificationTime().toMilliseconds();
        for (const auto& entry : torq::RangedDirectoryIterator (dir, true, "*", torq::File::findFilesAndDirectories))
            stamp = torq::jmax (stamp, entry.getFile().getLastModificationTime().toMilliseconds());
        return stamp;
    }
}

torq::var PatternPickerView::dragDescriptionFor (torq::uint32 patternId)
{
    return torq::var (torq::String (patternDragPrefix) + torq::String ((int64_t) patternId));
}

torq::uint32 PatternPickerView::patternIdOfDrag (const torq::var& description)
{
    const auto text = description.toString();

    if (! text.startsWith (patternDragPrefix))
        return 0;

    return (torq::uint32) text.fromFirstOccurrenceOf (patternDragPrefix, false, false).getLargeIntValue();
}

torq::var PatternPickerView::projectPatternDragDescriptionFor (const torq::File& sessionFile, int patternIndex)
{
    if (sessionFile == torq::File() || patternIndex < 0)
        return {};

    return torq::var (torq::String (projectPatternDragPrefix) + torq::String (patternIndex) + ":" + sessionFile.getFullPathName());
}

PatternPickerView::ProjectPatternRef PatternPickerView::projectPatternOfDrag (const torq::var& description)
{
    const auto text = description.toString();
    if (! text.startsWith (projectPatternDragPrefix))
        return {};

    const auto rest = text.fromFirstOccurrenceOf (projectPatternDragPrefix, false, false);
    const auto colon = rest.indexOfChar (':');
    if (colon <= 0)
        return {};

    const int idx = rest.substring (0, colon).getIntValue();
    const auto path = rest.substring (colon + 1);
    if (idx < 0 || path.isEmpty())
        return {};

    return { torq::File (path), idx };
}

//==============================================================================
class PatternPickerView::ListContent final : public torq::Component
{
public:
    explicit ListContent (PatternPickerView& o) : owner (o) {}

    std::vector<size_t> visibleIndices (const SessionState& s) const
    {
        std::vector<size_t> out;
        for (size_t i = 0; i < s.patterns.size(); ++i)
        {
            const auto& pat = s.patterns[i];
            if (textMatchesSearch (pat.name, owner.searchText))
                out.push_back (i);
        }
        return out;
    }

    int idealHeight() const
    {
        const auto s = owner.engine.session.getState();
        if (s == nullptr || s->patterns.empty())
            return 42;

        const auto shown = visibleIndices (*s);
        if (shown.empty())
            return 38;

        return 6 + (int) shown.size() * (cardHeight + cardGap) + 4;
    }

    void rebuild()
    {
        const int parentH = getParentComponent() != nullptr ? getParentComponent()->getHeight() : 120;
        const int parentW = getParentComponent() != nullptr ? getParentComponent()->getWidth() : 240;
        setSize (torq::jmax (140, parentW), torq::jmax (parentH, idealHeight()));
        repaint();
    }

    void paint (torq::Graphics& g) override
    {
        g.fillAll (Theme::base);
        const auto s = owner.engine.session.getState();

        if (s == nullptr || s->patterns.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.0f));
            g.drawText ("No linked patterns yet. Click + New or drag a pattern here (double-click adds a new track).",
                        getLocalBounds().reduced (10, 4), torq::Justification::centred, true);
            return;
        }

        const auto shown = visibleIndices (*s);
        if (shown.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.0f));
            g.drawText ("No matching patterns in this project.",
                        getLocalBounds().reduced (10, 4), torq::Justification::centred, true);
            return;
        }

        const auto map = s->tempoMap();
        int y = 5;

        for (size_t i : shown)
        {
            const auto& pat = s->patterns[i];
            const bool selected = pat.id == owner.selectedPatternId;
            const auto col = colourOf (pat, i);
            const auto card = torq::Rectangle<int> (6, y, getWidth() - 12, cardHeight);

            g.setColour (selected ? col.withAlpha (0.20f) : Theme::surface);
            g.fillRoundedRectangle (card.toFloat(), 5.0f);
            g.setColour (selected ? col : Theme::line);
            g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 5.0f, selected ? 1.5f : 1.0f);

            // Colour accent bar
            g.setColour (col);
            g.fillRoundedRectangle ((float) card.getX() + 1.0f, (float) card.getY() + 3.0f, 4.0f, (float) card.getHeight() - 6.0f, 2.0f);

            // Title + meta
            auto header = card.reduced (10, 4).removeFromTop (18);
            const auto meta = torq::String (pat.bars) + "b | " + torq::String (pat.activeChannelCount()) + " ch";
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.0f));
            g.drawText (meta, header.removeFromRight (56), torq::Justification::centredRight);

            g.setColour (selected ? Theme::textStrong : Theme::text);
            g.setFont (torq::FontOptions (12.0f, torq::Font::bold));
            g.drawText (pat.name, header, torq::Justification::centredLeft, true);

            // Live mini multi-channel note preview
            const auto previewArea = card.reduced (10, 4).withTrimmedTop (20);
            g.setColour (Theme::inset);
            g.fillRoundedRectangle (previewArea.toFloat(), 3.0f);

            const auto patLen = torq::jmax ((torq::int64) 1, pat.lengthFrames (map));
            int minP = 127, maxP = 0;

            for (auto& ch : pat.channels)
                if (! ch.muted)
                    for (auto& n : ch.notes)
                    {
                        minP = torq::jmin (minP, n.pitch);
                        maxP = torq::jmax (maxP, n.pitch);
                    }

            if (minP <= maxP)
            {
                const int span = torq::jmax (12, maxP - minP + 2);

                for (size_t ci = 0; ci < pat.channels.size(); ++ci)
                {
                    const auto& ch = pat.channels[ci];
                    if (ch.muted || ch.notes.empty())
                        continue;

                    const auto* tr = s->findTrack (ch.trackId);
                    const auto chCol = tr != nullptr && tr->colour >= 0 && tr->colour < (int) TrackColours::palette.size()
                                         ? torq::Colour (TrackColours::palette[(size_t) tr->colour].argb)
                                         : col;
                    g.setColour (chCol.withAlpha (0.9f));

                    for (auto& n : ch.notes)
                    {
                        const float nx = (float) previewArea.getX() + (float) previewArea.getWidth() * (float) ((double) n.start / (double) patLen);
                        const float nw = torq::jmax (2.5f, (float) previewArea.getWidth() * (float) ((double) n.length / (double) patLen));
                        const float ny = (float) previewArea.getY() + 2.0f + (1.0f - (float) (n.pitch - minP) / (float) span) * ((float) previewArea.getHeight() - 5.0f);
                        g.fillRect (nx, ny, nw, 2.2f);
                    }
                }
            }
            else
            {
                g.setColour (Theme::dimText.withAlpha (0.5f));
                g.setFont (torq::FontOptions (9.5f));
                g.drawText ("drag to multitrack", previewArea, torq::Justification::centred);
            }

            y += cardHeight + cardGap;
        }
    }

    void mouseDown (const torq::MouseEvent& e) override
    {
        dragStarted = false;
        const auto id = patternAtY (e.y);

        if (id == 0)
            return;

        owner.setSelectedPattern (id);

        if (e.mods.isPopupMenu())
            showPatternMenu (id);
    }

    void mouseDoubleClick (const torq::MouseEvent& e) override
    {
        const auto id = patternAtY (e.y);

        if (id != 0)
        {
            owner.setSelectedPattern (id);
            if (owner.onOpenPatternEditor != nullptr)
                owner.onOpenPatternEditor (id);
        }
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (dragStarted || e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 5)
            return;

        const auto id = patternAtY (e.getMouseDownY());

        if (id == 0)
            return;

        dragStarted = true;

        if (auto* container = torq::DragAndDropContainer::findParentDragContainerFor (this))
        {
            const auto s = owner.engine.session.getState();
            const auto* pat = s != nullptr ? s->findPattern (id) : nullptr;
            torq::Image badge (torq::Image::ARGB, 148, 28, true);
            {
                torq::Graphics g (badge);
                const auto col = pat != nullptr ? colourOf (*pat, 0) : Theme::brandOrange();
                g.setColour (col.withAlpha (0.88f));
                g.fillRoundedRectangle (0.0f, 0.0f, 148.0f, 28.0f, 5.0f);
                g.setColour (torq::Colours::white);
                g.setFont (torq::FontOptions (12.0f, torq::Font::bold));
                g.drawText (pat != nullptr ? pat->name : "Pattern", 8, 0, 132, 28, torq::Justification::centredLeft, true);
            }
            container->startDragging (PatternPickerView::dragDescriptionFor (id), this, torq::ScaledImage (badge), true);
        }
    }

private:
    torq::uint32 patternAtY (int y) const
    {
        const auto s = owner.engine.session.getState();

        if (s == nullptr)
            return 0;

        int curY = 5;

        for (size_t i : visibleIndices (*s))
        {
            if (y >= curY && y < curY + cardHeight)
                return s->patterns[i].id;

            curY += cardHeight + cardGap;
        }

        return 0;
    }

    void showPatternMenu (torq::uint32 id)
    {
        torq::PopupMenu menu;
        menu.addItem (1, "Open in Pattern Editor");
        menu.addItem (2, "Place at Cursor");

        if (owner.onSavePatternToLibraryFolder != nullptr)
        {
            torq::PopupMenu saveMenu;
            saveMenu.addItem (6, "Auto (Kits / Role)...");
            saveMenu.addSeparator();
            const auto& roles = SequenceLibrary::roles();
            for (int ri = 0; ri < (int) roles.size(); ++ri)
                saveMenu.addItem (200 + ri, roles[(size_t) ri].name);
            menu.addSubMenu ("Save to Pattern Library", saveMenu);
        }
        else
        {
            menu.addItem (6, "Save to Pattern Library...");
        }

        menu.addSeparator();
        menu.addItem (3, "Rename...");
        menu.addItem (4, "Clone Pattern");
        menu.addItem (5, "Split by Channel");
        menu.addItem (8, "Quick Render as Audio Clip", owner.onQuickRenderPattern != nullptr);
        menu.addItem (9, "Export as MIDI (.mid)...", owner.onExportPatternMidi != nullptr);

        torq::PopupMenu colours;
        for (int i = 0; i < (int) TrackColours::palette.size(); ++i)
            colours.addItem (100 + i, TrackColours::palette[(size_t) i].name);
        menu.addSubMenu ("Colour", colours);

        menu.addSeparator();
        menu.addItem (7, "Delete Pattern");

        torq::Component::SafePointer<PatternPickerView> safeOwner (&owner);
        menu.showMenuAsync (torq::PopupMenu::Options(), [this, safeOwner, id] (int choice)
        {
            if (safeOwner == nullptr)
                return;

            if (choice == 1 && owner.onOpenPatternEditor != nullptr)
                owner.onOpenPatternEditor (id);
            else if (choice == 2 && owner.onPlacePatternAtCursor != nullptr)
                owner.onPlacePatternAtCursor (id);
            else if (choice == 3)
                owner.askRenamePattern (id);
            else if (choice == 4)
            {
                torq::uint32 cloned = 0;
                editSession (owner.engine, "Clone Pattern", [&] (SessionState& s)
                {
                    cloned = SessionEdits::clonePattern (s, id);
                    return cloned != 0;
                });
                if (cloned != 0)
                    owner.setSelectedPattern (cloned);
            }
            else if (choice == 5)
            {
                std::vector<torq::uint32> created;
                editSession (owner.engine, "Split Pattern by Channel", [&] (SessionState& s)
                {
                    created = SessionEdits::splitPatternByChannel (s, id, false);
                    return ! created.empty();
                });
                if (! created.empty())
                    owner.setSelectedPattern (created.front());
            }
            else if (choice == 6 && owner.onSavePatternToLibrary != nullptr)
                owner.onSavePatternToLibrary (id);
            else if (choice >= 200 && choice < 200 + (int) SequenceLibrary::roles().size() && owner.onSavePatternToLibraryFolder != nullptr)
            {
                const auto& role = SequenceLibrary::roles()[(size_t) (choice - 200)].name;
                owner.onSavePatternToLibraryFolder (id, { role });
            }
            else if (choice == 8 && owner.onQuickRenderPattern != nullptr)
                owner.onQuickRenderPattern (id);
            else if (choice == 9 && owner.onExportPatternMidi != nullptr)
                owner.onExportPatternMidi (id);
            else if (choice == 7)
            {
                editSession (owner.engine, "Delete Pattern", [id] (SessionState& s)
                {
                    return SessionEdits::removePattern (s, id);
                });
            }
            else if (choice >= 100 && choice < 100 + (int) TrackColours::palette.size())
            {
                const int col = choice - 100;
                editSession (owner.engine, "Set Pattern Colour", [id, col] (SessionState& s)
                {
                    return SessionEdits::setPatternColour (s, id, col);
                });
            }
        });
    }

    PatternPickerView& owner;
    bool dragStarted = false;
};

//==============================================================================
// TreeView items for the organized cross-project Pattern Library tree

class PatternPickerView::EntryItem final : public torq::TreeViewItem
{
public:
    EntryItem (PatternPickerView& o, SequenceLibrary::Entry e) : owner (o), entry (std::move (e)) {}

    bool mightContainSubItems() override          { return false; }
    int getItemHeight() const override            { return 22; }
    torq::String getUniqueName() const override   { return "entry:" + entry.file.getFullPathName(); }
    torq::var getDragSourceDescription() override { return SequenceLibraryView::dragDescriptionFor (entry.file); }

    torq::String getTooltip() override
    {
        torq::StringArray lines;
        lines.add (entry.name + (entry.isKit ? " (Multi-Part Kit)" : " (Pattern)"));
        if (entry.style.isNotEmpty())
            lines.add ("Style: " + SequenceFile::styleName (entry.style));
        if (entry.description.isNotEmpty())
            lines.add (entry.description);
        lines.add ("Click to audition, double-click to open in Pattern Editor, drag onto a channel or Pattern Track, or right-click for more.");
        return lines.joinIntoString ("\n");
    }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        if (isSelected())
            g.fillAll (Theme::selection);

        auto r = torq::Rectangle<int> (0, 0, width, height).reduced (4, 0);
        const bool playing = owner.isAuditioning (entry.file);

        // Subtle type indicator dot (orange for kits, muted accent for single patterns)
        const auto dotCol = playing ? Theme::brandOrange()
                                    : (entry.isKit ? Theme::brandOrange().withAlpha (0.85f)
                                                   : Theme::dimText.withAlpha (0.55f));
        g.setColour (dotCol);
        g.fillEllipse ((float) r.getX() + 1.0f, (float) (height - 6) * 0.5f, 6.0f, 6.0f);
        r.removeFromLeft (11);

        const auto meta = entryMeta (entry);
        if (meta.isNotEmpty())
        {
            g.setFont (torq::FontOptions (10.5f));
            const int mw = torq::jmin (r.getWidth() / 2, torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), meta) + 6);
            g.setColour (Theme::dimText);
            g.drawText (meta, r.removeFromRight (mw), torq::Justification::centredRight, true);
        }

        g.setColour (playing ? Theme::brandOrange() : (isSelected() ? Theme::textStrong : Theme::text));
        g.setFont (torq::FontOptions (12.0f, playing ? torq::Font::bold : torq::Font::plain));
        const auto prefix = playing ? torq::String::fromUTF8 ("\xe2\x96\xb6 ") : torq::String();
        g.drawText (prefix + entry.name, r, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
        {
            owner.toggleAudition (entry.file);
            return;
        }

        torq::PopupMenu menu;
        const bool canOpenInEditor = owner.onOpenSequenceInPatternEditor != nullptr || owner.onImportSequenceAsPattern != nullptr;
        menu.addItem (10, "Open & Edit in Pattern Editor", canOpenInEditor);
        if (owner.onLoadSequenceIntoChannel != nullptr && ! entry.isKit)
        {
            const auto target = owner.getPatternTargetLabel != nullptr ? owner.getPatternTargetLabel() : torq::String();
            menu.addItem (11, target.isNotEmpty() ? ("Load into " + target) : torq::String ("Load into Active Pattern Channel"), target.isNotEmpty());
        }
        if (owner.onEditSequenceInSequencer != nullptr && ! entry.isKit)
            menu.addItem (12, "Edit in Sequencer");
        menu.addSeparator();
        menu.addItem (1, "Add to New Track", owner.onAddSequenceToNewTrack != nullptr || owner.onImportSequenceAsPattern != nullptr);
        menu.addItem (2, owner.isAuditioning (entry.file) ? "Stop Audition" : "Audition", owner.preview != nullptr);
        menu.addSeparator();
        const bool userOwned = ! entry.factory && ! SequenceLibrary::isFactory (entry.file);
        menu.addItem (13, "Rename...", userOwned);
        menu.addItem (14, "Move to Trash", userOwned);
        menu.addSeparator();
        menu.addItem (3, "Show in Finder");
        menu.addItem (4, "Refresh Library");

        const auto file = entry.file;
        torq::Component::SafePointer<PatternPickerView> safe (&owner);
        menu.showMenuAsync (torq::PopupMenu::Options(), [safe, file] (int choice)
        {
            if (safe == nullptr)
                return;
            if (choice == 10)
            {
                if (safe->preview != nullptr)
                    safe->preview->stop();
                if (safe->onOpenSequenceInPatternEditor != nullptr)
                    safe->onOpenSequenceInPatternEditor (file);
                else if (safe->onImportSequenceAsPattern != nullptr)
                    safe->onImportSequenceAsPattern (file);
            }
            else if (choice == 11 && safe->onLoadSequenceIntoChannel != nullptr)
            {
                if (safe->preview != nullptr)
                    safe->preview->stop();
                safe->onLoadSequenceIntoChannel (file);
            }
            else if (choice == 12 && safe->onEditSequenceInSequencer != nullptr)
            {
                if (safe->preview != nullptr)
                    safe->preview->stop();
                safe->onEditSequenceInSequencer (file);
            }
            else if (choice == 1)
            {
                if (safe->preview != nullptr)
                    safe->preview->stop();
                if (safe->onAddSequenceToNewTrack != nullptr)
                    safe->onAddSequenceToNewTrack (file);
                else if (safe->onImportSequenceAsPattern != nullptr)
                    safe->onImportSequenceAsPattern (file);
            }
            else if (choice == 2)
                safe->toggleAudition (file);
            else if (choice == 13)
                safe->askRenameLibraryEntry (file);
            else if (choice == 14)
                safe->trashLibraryEntry (file);
            else if (choice == 3)
                file.revealToUser();
            else if (choice == 4)
                safe->refreshLibrary();
        });
    }

    void itemDoubleClicked (const torq::MouseEvent&) override
    {
        if (owner.preview != nullptr)
            owner.preview->stop();
        if (owner.onOpenSequenceInPatternEditor != nullptr)
            owner.onOpenSequenceInPatternEditor (entry.file);
        else if (owner.onImportSequenceAsPattern != nullptr)
            owner.onImportSequenceAsPattern (entry.file);
        else if (owner.onAddSequenceToNewTrack != nullptr)
            owner.onAddSequenceToNewTrack (entry.file);
    }

    void itemSelectionChanged (bool) override
    {
        owner.updateLibrarySelectionButton();
    }

    const SequenceLibrary::Entry& getEntry() const noexcept { return entry; }

private:
    PatternPickerView& owner;
    SequenceLibrary::Entry entry;
};

//==============================================================================
class PatternPickerView::ProjectPatternItem final : public torq::TreeViewItem
{
public:
    ProjectPatternItem (PatternPickerView& o, torq::File f, SessionFile::PatternSummary s)
        : owner (o), sessionFile (std::move (f)), summary (std::move (s)) {}

    bool mightContainSubItems() override          { return false; }
    int getItemHeight() const override            { return 22; }
    torq::String getUniqueName() const override   { return "projpat:" + sessionFile.getFullPathName() + ":" + torq::String (summary.index); }
    torq::var getDragSourceDescription() override { return PatternPickerView::projectPatternDragDescriptionFor (sessionFile, summary.index); }

    torq::String getTooltip() override
    {
        return summary.name + " from " + sessionFile.getFileNameWithoutExtension()
             + " (" + torq::String (summary.bars) + "b, " + torq::String (summary.activeChannels) + " ch)\n"
             + "Double-click to open in Pattern Editor, or drag onto a Pattern Track.";
    }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        if (isSelected())
            g.fillAll (Theme::selection);

        auto r = torq::Rectangle<int> (0, 0, width, height).reduced (4, 0);
        const auto col = colourOf (summary.colour, (size_t) torq::jmax (0, summary.index));
        g.setColour (col);
        g.fillRoundedRectangle ((float) r.getX(), (float) (height - 10) * 0.5f, 4.0f, 10.0f, 1.5f);
        r.removeFromLeft (9);

        const auto meta = torq::String (summary.bars) + "b | " + torq::String (summary.activeChannels) + " ch";
        g.setFont (torq::FontOptions (10.5f));
        const int mw = torq::jmin (r.getWidth() / 2, torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), meta) + 6);
        g.setColour (Theme::dimText);
        g.drawText (meta, r.removeFromRight (mw), torq::Justification::centredRight, true);

        g.setColour (isSelected() ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (12.0f));
        g.drawText (summary.name, r, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            return;

        torq::PopupMenu menu;
        menu.addItem (1, "Open & Edit in Pattern Editor", owner.onImportProjectPattern != nullptr);
        menu.addItem (2, "Save to My Library", owner.onSaveProjectPatternToLibrary != nullptr);
        menu.addSeparator();
        menu.addItem (3, "Show Project in Finder");

        const auto file = sessionFile;
        const int idx = summary.index;
        torq::Component::SafePointer<PatternPickerView> safe (&owner);
        menu.showMenuAsync (torq::PopupMenu::Options(), [safe, file, idx] (int choice)
        {
            if (safe == nullptr)
                return;
            if (choice == 1 && safe->onImportProjectPattern != nullptr)
                safe->onImportProjectPattern (file, idx);
            else if (choice == 2 && safe->onSaveProjectPatternToLibrary != nullptr)
                safe->onSaveProjectPatternToLibrary (file, idx);
            else if (choice == 3)
                file.revealToUser();
        });
    }

    void itemDoubleClicked (const torq::MouseEvent&) override
    {
        if (owner.preview != nullptr)
            owner.preview->stop();
        if (owner.onImportProjectPattern != nullptr)
            owner.onImportProjectPattern (sessionFile, summary.index);
    }

    void itemSelectionChanged (bool) override
    {
        owner.updateLibrarySelectionButton();
    }

    const torq::File& getSessionFile() const noexcept { return sessionFile; }
    const SessionFile::PatternSummary& getSummary() const noexcept { return summary; }

private:
    PatternPickerView& owner;
    torq::File sessionFile;
    SessionFile::PatternSummary summary;
};

//==============================================================================
class PatternPickerView::FolderItem final : public torq::TreeViewItem
{
public:
    FolderItem (torq::String titleText, torq::String keyText, bool isTopLevel = false, torq::Colour accentCol = {})
        : title (std::move (titleText)), key (std::move (keyText)), topLevel (isTopLevel), accent (accentCol) {}

    bool mightContainSubItems() override        { return getNumSubItems() > 0; }
    int getItemHeight() const override          { return topLevel ? 24 : 22; }
    torq::String getUniqueName() const override { return key; }

    FolderItem* findOrAddFolder (const torq::String& name, const torq::String& fullKey, bool isTop = false, torq::Colour col = {})
    {
        if (const auto it = childFolders.find (name); it != childFolders.end())
            return it->second;

        auto* child = new FolderItem (name, fullKey, isTop, col);
        childFolders[name] = child;
        addSubItem (child);
        return child;
    }

    void addLeaf (torq::TreeViewItem* leaf)
    {
        ++directLeaves;
        addSubItem (leaf);
    }

    int totalLeafCount() const
    {
        int total = directLeaves;
        for (int i = 0; i < getNumSubItems(); ++i)
            if (auto* sub = dynamic_cast<const FolderItem*> (getSubItem (i)))
                total += sub->totalLeafCount();
        return total;
    }

    void setOpenRecursive (bool open)
    {
        setOpen (open);
        for (int i = 0; i < getNumSubItems(); ++i)
            if (auto* sub = dynamic_cast<FolderItem*> (getSubItem (i)))
                sub->setOpenRecursive (open);
    }

    void collectPaths (const torq::String& prefix, torq::StringArray& out) const
    {
        const auto here = prefix.isEmpty() ? title : (prefix + " > " + title);
        out.add (here);
        for (int i = 0; i < getNumSubItems(); ++i)
        {
            if (auto* sub = dynamic_cast<const FolderItem*> (getSubItem (i)))
                sub->collectPaths (here, out);
            else if (auto* e = dynamic_cast<const EntryItem*> (getSubItem (i)))
                out.add (here + " > " + e->getEntry().name);
            else if (auto* p = dynamic_cast<const ProjectPatternItem*> (getSubItem (i)))
                out.add (here + " > " + p->getSummary().name);
        }
    }

    void paintItem (torq::Graphics& g, int width, int height) override
    {
        if (isSelected())
            g.fillAll (Theme::selection);
        else if (topLevel)
        {
            g.setColour (Theme::surface.withAlpha (0.65f));
            g.fillRect (0, 1, width, height - 2);
        }

        auto r = torq::Rectangle<int> (0, 0, width, height).reduced (4, 0);

        if (accent.getAlpha() > 0)
        {
            g.setColour (accent);
            g.fillRoundedRectangle ((float) r.getX(), (float) (height - 10) * 0.5f, 3.0f, 10.0f, 1.5f);
            r.removeFromLeft (8);
        }

        const auto countText = torq::String (totalLeafCount());
        g.setFont (torq::FontOptions (10.5f));
        const int cw = torq::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), countText) + 10;
        g.setColour (Theme::dimText);
        g.drawText (countText, r.removeFromRight (cw), torq::Justification::centredRight, false);

        g.setColour (topLevel ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (topLevel ? 12.0f : 11.8f, topLevel ? torq::Font::bold : torq::Font::plain));
        g.drawText (title, r, torq::Justification::centredLeft, true);
    }

    void itemClicked (const torq::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            setOpen (! isOpen());
    }

private:
    torq::String title, key;
    bool topLevel = false;
    torq::Colour accent;
    int directLeaves = 0;
    std::map<torq::String, FolderItem*> childFolders;
};

class PatternPickerView::RootItem final : public torq::TreeViewItem
{
public:
    bool mightContainSubItems() override        { return true; }
    torq::String getUniqueName() const override { return "pattern-library-root"; }
};

//==============================================================================
PatternPickerView::PatternPickerView (AudioEngine& e) : engine (e)
{
    setOpaque (true);

    addAndMakeVisible (newButton);
    newButton.setTooltip ("Create a new pattern in this project");
    newButton.onClick = [this]
    {
        torq::uint32 created = 0;
        editSession (engine, "New Pattern", [&] (SessionState& s)
        {
            created = SessionEdits::addPattern (s);
            return created != 0;
        });

        if (created != 0)
            setSelectedPattern (created);
    };

    addAndMakeVisible (cloneButton);
    cloneButton.setTooltip ("Clone selected pattern");
    cloneButton.onClick = [this]
    {
        if (selectedPatternId == 0)
            return;

        torq::uint32 cloned = 0;
        editSession (engine, "Clone Pattern", [&] (SessionState& s)
        {
            cloned = SessionEdits::clonePattern (s, selectedPatternId);
            return cloned != 0;
        });

        if (cloned != 0)
            setSelectedPattern (cloned);
    };

    addAndMakeVisible (brushButton);
    brushButton.setTooltip ("Pattern Brush: click or drag on the Multitrack timeline to stamp linked instances of the selected pattern");
    brushButton.onClick = [this] { setBrushArmed (! brushArmed); };

    addAndMakeVisible (saveButton);
    saveButton.setTooltip ("Save selected pattern into your cross-project Pattern Library");
    saveButton.onClick = [this] { showSaveToLibraryMenu(); };

    addAndMakeVisible (searchBox);
    searchBox.setTextToShowWhenEmpty ("Search all patterns...", Theme::dimText);
    searchBox.onTextChange = [this] { setSearch (searchBox.getText()); };
    searchBox.onEscapeKey = [this]
    {
        if (searchBox.getText().isNotEmpty())
            searchBox.clear();
    };

    addAndMakeVisible (groupButton);
    groupButton.setTooltip ("Switch tree organization between Role and Style");
    groupButton.onClick = [this]
    {
        setLibraryGroup (libraryGroup == LibraryGroup::role ? LibraryGroup::style : LibraryGroup::role);
    };

    addAndMakeVisible (refreshButton);
    refreshButton.setButtonText (torq::String::fromUTF8 ("\xe2\x86\xbb"));
    refreshButton.setTooltip ("Rescan Pattern Library and recent projects");
    refreshButton.onClick = [this] { refreshLibrary(); };

    addChildComponent (openLibraryButton);
    openLibraryButton.setTooltip ("Open and edit the selected library pattern in the Pattern Editor (Enter or double-click)");
    openLibraryButton.onClick = [this] { openSelectedLibraryItem(); };

    addChildComponent (stopPreviewButton);
    stopPreviewButton.setTooltip ("Stop pattern audition");
    stopPreviewButton.onClick = [this]
    {
        if (preview != nullptr)
            preview->stop();
    };

    listContent = std::make_unique<ListContent> (*this);
    viewport.setViewedComponent (listContent.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    treeRoot = std::make_unique<RootItem>();
    libraryTree.setRootItem (treeRoot.get());
    libraryTree.setRootItemVisible (false);
    libraryTree.setDefaultOpenness (false);
    libraryTree.setIndentSize (14);
    addAndMakeVisible (libraryTree);

    applyThemeColours();
    syncFromSession();
    startTimerHz (15);
}

void PatternPickerView::applyThemeColours()
{
    libraryTree.setColour (torq::TreeView::backgroundColourId, Theme::base);
    libraryTree.setColour (torq::TreeView::linesColourId, Theme::line);

    searchBox.setColour (torq::TextEditor::backgroundColourId, Theme::inset);
    searchBox.setColour (torq::TextEditor::textColourId, Theme::text);
    searchBox.setColour (torq::TextEditor::outlineColourId, Theme::line);
    searchBox.setColour (torq::TextEditor::focusedOutlineColourId, Theme::brandOrange());
    searchBox.setTextToShowWhenEmpty ("Search all patterns...", Theme::dimText);

    auto styleButton = [] (torq::TextButton& b)
    {
        b.setColour (torq::TextButton::buttonColourId, Theme::inset);
        b.setColour (torq::TextButton::textColourOffId, Theme::text);
    };
    styleButton (newButton);
    styleButton (cloneButton);
    styleButton (saveButton);
    styleButton (groupButton);
    styleButton (refreshButton);
    styleButton (stopPreviewButton);
    openLibraryButton.setColour (torq::TextButton::buttonColourId, Theme::brandOrange());
    openLibraryButton.setColour (torq::TextButton::textColourOffId, torq::Colours::white);

    brushButton.setColour (torq::TextButton::buttonColourId, brushArmed ? Theme::brandOrange() : Theme::inset);
    brushButton.setColour (torq::TextButton::textColourOffId, brushArmed ? torq::Colours::white : Theme::text);
}

void PatternPickerView::lookAndFeelChanged()
{
    applyThemeColours();
    repaint();
    libraryTree.repaint();
    if (listContent != nullptr)
        listContent->repaint();
}

bool PatternPickerView::keyPressed (const torq::KeyPress& key)
{
    if (preview != nullptr && preview->getState() != SequencePreview::State::stopped
        && ! searchBox.hasKeyboardFocus (true)
        && ! key.getModifiers().isAnyModifierKeyDown()
        && (key.isKeyCode (torq::KeyPress::spaceKey) || key.isKeyCode (torq::KeyPress::escapeKey)))
    {
        preview->stop();
        libraryTree.repaint();
        return true;
    }

    if (! searchBox.hasKeyboardFocus (true)
        && ! key.getModifiers().isAnyModifierKeyDown()
        && key.isKeyCode (torq::KeyPress::returnKey)
        && openLibraryButton.isVisible())
    {
        openSelectedLibraryItem();
        return true;
    }

    return false;
}

PatternPickerView::~PatternPickerView()
{
    stopTimer();
    libraryTree.setRootItem (nullptr);
    treeRoot.reset();
}

void PatternPickerView::setSelectedPattern (torq::uint32 patternId, bool notify)
{
    if (selectedPatternId == patternId)
        return;

    selectedPatternId = patternId;
    cloneButton.setEnabled (selectedPatternId != 0);
    saveButton.setEnabled (selectedPatternId != 0);

    if (listContent != nullptr)
        listContent->repaint();

    if (notify)
    {
        if (onPatternSelected != nullptr)
            onPatternSelected (selectedPatternId);

        if (brushArmed && onBrushChanged != nullptr)
            onBrushChanged (true, selectedPatternId);
    }
}

void PatternPickerView::setBrushArmed (bool armed, bool notify)
{
    brushArmed = armed;
    brushButton.setColour (torq::TextButton::buttonColourId, brushArmed ? Theme::brandOrange() : Theme::inset);
    brushButton.setColour (torq::TextButton::textColourOffId, brushArmed ? torq::Colours::white : Theme::text);

    if (notify && onBrushChanged != nullptr)
        onBrushChanged (brushArmed, selectedPatternId);
}

void PatternPickerView::setLibraryGroup (LibraryGroup group)
{
    if (libraryGroup == group)
        return;

    libraryGroup = group;
    groupButton.setButtonText (libraryGroup == LibraryGroup::role ? "Role" : "Style");
    scanLibraryIfNeeded (false);
    rebuildLibraryTree();
}

void PatternPickerView::setSearch (const torq::String& text)
{
    if (searchText == text)
        return;

    searchText = text;
    if (searchBox.getText() != text)
        searchBox.setText (text, false);

    if (listContent != nullptr)
        listContent->rebuild();

    scanLibraryIfNeeded (false);
    rebuildLibraryTree();
}

void PatternPickerView::setPreview (SequencePreview* p)
{
    preview = p;
    stopPreviewButton.setVisible (preview != nullptr && preview->getState() != SequencePreview::State::stopped);
    resized();
}

void PatternPickerView::setLibraryFolder (const torq::File& folder)
{
    libraryFolder = folder;
    customLibraryFolder = true;
    refreshLibrary();
}

void PatternPickerView::setFactoryFolder (const torq::File& folder)
{
    factoryFolder = folder;
    customFactoryFolder = true;
    refreshLibrary();
}

void PatternPickerView::askRenamePattern (torq::uint32 patternId)
{
    const auto s = engine.session.getState();
    const auto* pat = s != nullptr ? s->findPattern (patternId) : nullptr;

    if (pat == nullptr)
        return;

    auto* box = new torq::AlertWindow ("Rename Pattern", "Enter a new name for this pattern:", torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("name", pat->name, "Name:");
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, patternId] (int result)
    {
        if (result == 1)
        {
            const auto name = box->getTextEditorContents ("name").trim();
            if (name.isNotEmpty())
                editSession (engine, "Rename Pattern", [patternId, name] (SessionState& st)
                {
                    return SessionEdits::renamePattern (st, patternId, name);
                });
        }
        delete box;
    }), false);
}

void PatternPickerView::askRenameLibraryEntry (const torq::File& file)
{
    if (! file.existsAsFile() || SequenceLibrary::isFactory (file))
        return;

    if (isAuditioning (file))
        preview->stop();

    const bool isKit = file.hasFileExtension (SequenceFile::kitExtension);
    auto* box = new torq::AlertWindow (isKit ? "Rename Kit" : "Rename Pattern", {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", file.getFileNameWithoutExtension(), "Name:");
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    torq::Component::SafePointer<PatternPickerView> safe (this);
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, file, box] (int chosen)
    {
        if (chosen != 1 || safe == nullptr)
            return;

        const auto name = box->getTextEditorContents ("name").trim();
        if (name.isEmpty())
            return;

        torq::String renameError;
        const auto renamed = SequenceLibrary::rename (file, name, renameError);
        if (renameError.isNotEmpty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Rename", renameError);
        }
        else if (renamed != torq::File() && safe->onLibraryFileRenamed != nullptr)
        {
            safe->onLibraryFileRenamed (file, renamed);
        }

        safe->refreshLibrary();
    }), true);
}

void PatternPickerView::trashLibraryEntry (const torq::File& file)
{
    if (! file.existsAsFile() || SequenceLibrary::isFactory (file))
        return;

    if (isAuditioning (file))
        preview->stop();

    if (file.moveToTrash())
    {
        if (onLibraryFileDeleted != nullptr)
            onLibraryFileDeleted (file);
        refreshLibrary();
    }
}

void PatternPickerView::openSelectedLibraryItem()
{
    auto* sel = libraryTree.getSelectedItem (0);
    if (auto* entryItem = dynamic_cast<EntryItem*> (sel))
    {
        if (preview != nullptr)
            preview->stop();
        const auto file = entryItem->getEntry().file;
        if (onOpenSequenceInPatternEditor != nullptr)
            onOpenSequenceInPatternEditor (file);
        else if (onImportSequenceAsPattern != nullptr)
            onImportSequenceAsPattern (file);
        else if (onAddSequenceToNewTrack != nullptr)
            onAddSequenceToNewTrack (file);
        return;
    }

    if (auto* projItem = dynamic_cast<ProjectPatternItem*> (sel))
    {
        if (preview != nullptr)
            preview->stop();
        if (onImportProjectPattern != nullptr)
            onImportProjectPattern (projItem->getSessionFile(), projItem->getSummary().index);
    }
}

void PatternPickerView::updateLibrarySelectionButton()
{
    auto* sel = libraryTree.getSelectedItem (0);
    const bool hasOpenable = dynamic_cast<EntryItem*> (sel) != nullptr
                          || dynamic_cast<ProjectPatternItem*> (sel) != nullptr;
    if (openLibraryButton.isVisible() != hasOpenable)
    {
        openLibraryButton.setVisible (hasOpenable);
        resized();
        repaint();
    }
}

void PatternPickerView::showSaveToLibraryMenu()
{
    if (selectedPatternId == 0)
        return;

    if (onSavePatternToLibraryFolder == nullptr)
    {
        if (onSavePatternToLibrary != nullptr)
            onSavePatternToLibrary (selectedPatternId);
        return;
    }

    torq::PopupMenu menu;
    menu.addItem (1, "Save to Library (Auto: Kits / Role)");
    menu.addSeparator();
    const auto& roles = SequenceLibrary::roles();
    for (int i = 0; i < (int) roles.size(); ++i)
        menu.addItem (100 + i, "Save in " + roles[(size_t) i].name);

    const auto patId = selectedPatternId;
    torq::Component::SafePointer<PatternPickerView> safe (this);
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (&saveButton), [safe, patId] (int choice)
    {
        if (safe == nullptr)
            return;
        if (choice == 1 && safe->onSavePatternToLibrary != nullptr)
            safe->onSavePatternToLibrary (patId);
        else if (choice >= 100 && choice < 100 + (int) SequenceLibrary::roles().size() && safe->onSavePatternToLibraryFolder != nullptr)
            safe->onSavePatternToLibraryFolder (patId, { SequenceLibrary::roles()[(size_t) (choice - 100)].name });
    });
}

void PatternPickerView::toggleAudition (const torq::File& file)
{
    if (preview == nullptr || ! file.existsAsFile())
        return;

    if (isAuditioning (file))
        preview->stop();
    else
        preview->play (file);

    libraryTree.repaint();
}

bool PatternPickerView::isAuditioning (const torq::File& file) const
{
    return preview != nullptr
        && preview->getState() != SequencePreview::State::stopped
        && preview->getFile() == file;
}

void PatternPickerView::refreshNow()
{
    applyThemeColours();
    syncFromSession();
    scanLibraryIfNeeded (false);
    rebuildLibraryTree();
}

void PatternPickerView::refreshLibrary()
{
    scanLibraryIfNeeded (true);
    rebuildLibraryTree();
}

torq::StringArray PatternPickerView::shownLibraryPaths() const
{
    torq::StringArray paths;
    if (treeRoot == nullptr)
        return paths;

    for (int i = 0; i < treeRoot->getNumSubItems(); ++i)
        if (auto* folder = dynamic_cast<const FolderItem*> (treeRoot->getSubItem (i)))
            folder->collectPaths ({}, paths);

    return paths;
}

void PatternPickerView::syncFromSession()
{
    const auto s = engine.session.getState();

    if (s != nullptr)
    {
        lastSessionVersion = engine.session.getVersion();

        if (selectedPatternId == 0 || s->findPattern (selectedPatternId) == nullptr)
            selectedPatternId = s->patterns.empty() ? 0u : s->patterns.front().id;
    }

    cloneButton.setEnabled (selectedPatternId != 0);
    saveButton.setEnabled (selectedPatternId != 0);
    brushButton.setColour (torq::TextButton::buttonColourId, brushArmed ? Theme::brandOrange() : Theme::inset);
    brushButton.setColour (torq::TextButton::textColourOffId, brushArmed ? torq::Colours::white : Theme::text);

    if (listContent != nullptr)
        listContent->rebuild();

    resized();
    repaint();
}

void PatternPickerView::scanLibraryIfNeeded (bool force)
{
    if (libraryScanned && ! force)
        return;

    libraryScanned = true;
    const auto userDir = customLibraryFolder ? libraryFolder : SequenceLibrary::defaultFolder();
    const auto factDir = customFactoryFolder ? factoryFolder : SequenceLibrary::factoryFolder();
    if (! customFactoryFolder && ! factDir.isDirectory())
        SequenceLibrary::unpackFactoryPresets();

    lastLibraryMtime = folderStamp (userDir);
    userEntries = userDir.isDirectory() ? SequenceLibrary (userDir).scan() : std::vector<SequenceLibrary::Entry> {};

    factoryKits.clear();
    factoryPatterns.clear();
    if (factDir.isDirectory())
    {
        auto allFactory = SequenceLibrary (factDir).scan();
        for (auto& e : allFactory)
        {
            e.factory = true;
            if (e.isKit)
                factoryKits.push_back (std::move (e));
            else
                factoryPatterns.push_back (std::move (e));
        }
    }

    otherProjects.clear();
    if (getOtherProjectFiles != nullptr)
    {
        std::set<torq::String> seenPaths;
        for (const auto& f : getOtherProjectFiles())
        {
            if (! f.existsAsFile())
                continue;
            const auto key = f.getFullPathName();
            if (! seenPaths.insert (key).second)
                continue;

            auto pats = SessionFile::listPatterns (f);
            if (! pats.empty())
                otherProjects.push_back ({ f, f.getFileNameWithoutExtension(), std::move (pats) });
        }

        std::sort (otherProjects.begin(), otherProjects.end(), [] (const ProjectCache& a, const ProjectCache& b)
        {
            return a.projectName.compareNatural (b.projectName) < 0;
        });
    }
}

void PatternPickerView::rebuildLibraryTree()
{
    if (treeRoot == nullptr)
        return;

    auto savedOpenness = libraryTree.getOpennessState (true);
    const bool searching = searchText.trim().isNotEmpty();

    treeRoot->clearSubItems();
    totalLibraryItems = 0;

    auto insertEntry = [this] (FolderItem* sectionRoot, const torq::String& rootKey,
                               const SequenceLibrary::Entry& entry, bool stripKitsRole)
    {
        const auto folders = folderPathForEntry (entry, libraryGroup, stripKitsRole);
        FolderItem* parent = sectionRoot;
        torq::String keyAcc = rootKey;
        for (int i = 0; i < folders.size(); ++i)
        {
            keyAcc << "/" << folders[i];
            parent = parent->findOrAddFolder (folders[i], keyAcc);
        }
        parent->addLeaf (new EntryItem (*this, entry));
    };

    // 1. My Library (saved cross-project user patterns, kits, and sequences)
    auto* myRoot = new FolderItem ("My Library", "root:my-library", true, Theme::brandOrange());
    int myCount = 0;
    for (const auto& e : userEntries)
    {
        if (searching && ! SequenceLibrary::matches (e, searchText))
            continue;
        insertEntry (myRoot, "my", e, false);
        ++myCount;
    }
    if (myCount > 0 || ! searching)
    {
        treeRoot->addSubItem (myRoot);
        totalLibraryItems += myCount;
    }
    else
    {
        delete myRoot;
        myRoot = nullptr;
    }

    // 2. Other Projects (patterns stored in other recent .tqsession files)
    auto* projRoot = new FolderItem ("Other Projects", "root:other-projects", true, torq::Colour (0xff4db6ac));
    int projCount = 0;
    for (const auto& proj : otherProjects)
    {
        std::vector<SessionFile::PatternSummary> matching;
        for (const auto& p : proj.patterns)
            if (! searching || textMatchesSearch (proj.projectName + " " + p.name, searchText))
                matching.push_back (p);

        if (matching.empty())
            continue;

        auto* pFolder = projRoot->findOrAddFolder (proj.projectName, "proj/" + proj.file.getFullPathName());
        for (const auto& p : matching)
        {
            pFolder->addLeaf (new ProjectPatternItem (*this, proj.file, p));
            ++projCount;
        }
    }
    if (projCount > 0)
    {
        treeRoot->addSubItem (projRoot);
        totalLibraryItems += projCount;
    }
    else
    {
        delete projRoot;
        projRoot = nullptr;
    }

    // 3. Factory Kits (multi-part full patterns organized by musical style)
    auto* kitsRoot = new FolderItem ("Factory Kits", "root:factory-kits", true, torq::Colour (0xffe09f3e));
    int kitCount = 0;
    for (const auto& e : factoryKits)
    {
        if (searching && ! SequenceLibrary::matches (e, searchText))
            continue;
        insertEntry (kitsRoot, "fkits", e, true);
        ++kitCount;
    }
    if (kitCount > 0)
    {
        treeRoot->addSubItem (kitsRoot);
        totalLibraryItems += kitCount;
    }
    else
    {
        delete kitsRoot;
        kitsRoot = nullptr;
    }

    // 4. Factory Patterns (single-part presets organized by Role or Style)
    auto* patRoot = new FolderItem ("Factory Patterns", "root:factory-patterns", true, Theme::dimText);
    int fpatCount = 0;
    for (const auto& e : factoryPatterns)
    {
        if (searching && ! SequenceLibrary::matches (e, searchText))
            continue;
        insertEntry (patRoot, "fpats", e, false);
        ++fpatCount;
    }
    if (fpatCount > 0)
    {
        treeRoot->addSubItem (patRoot);
        totalLibraryItems += fpatCount;
    }
    else
    {
        delete patRoot;
        patRoot = nullptr;
    }

    if (searching)
    {
        for (int i = 0; i < treeRoot->getNumSubItems(); ++i)
            if (auto* f = dynamic_cast<FolderItem*> (treeRoot->getSubItem (i)))
                f->setOpenRecursive (true);
    }
    else if (savedOpenness != nullptr && savedOpenness->getNumChildElements() > 0)
    {
        libraryTree.restoreOpennessState (*savedOpenness, false);
    }
    else
    {
        if (myRoot != nullptr && myCount > 0)
            myRoot->setOpenRecursive (true);
        if (projRoot != nullptr && projCount > 0)
            projRoot->setOpenRecursive (true);
    }

    libraryTree.repaint();
    updateLibrarySelectionButton();
    repaint();
}

void PatternPickerView::timerCallback()
{
    if (engine.session.getVersion() != lastSessionVersion)
        syncFromSession();

    if (! libraryScanned && isShowing())
    {
        scanLibraryIfNeeded (false);
        rebuildLibraryTree();
    }

    // Poll preview state so the play indicator and Stop button stay in sync without hijacking SequencePreview::onChange
    if (preview != nullptr)
    {
        const int st = (int) preview->getState();
        const auto f = preview->getFile();
        if (st != lastPreviewState || f != lastPreviewFile)
        {
            lastPreviewState = st;
            lastPreviewFile = f;
            const bool active = st != (int) SequencePreview::State::stopped;
            if (stopPreviewButton.isVisible() != active)
            {
                stopPreviewButton.setVisible (active);
                resized();
            }
            libraryTree.repaint();
        }
    }

    // Periodically detect newly saved user files (~every 2 seconds while visible)
    if (isShowing() && libraryScanned && ++libraryPollTicks >= 30)
    {
        libraryPollTicks = 0;
        const auto userDir = customLibraryFolder ? libraryFolder : SequenceLibrary::defaultFolder();
        const auto stamp = folderStamp (userDir);
        if (stamp != lastLibraryMtime)
        {
            scanLibraryIfNeeded (true);
            rebuildLibraryTree();
        }
    }
}

void PatternPickerView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    // Top action bar + filter bar backdrop
    auto headerArea = getLocalBounds().removeFromTop (topBarHeight + filterBarHeight);
    g.setColour (Theme::surface);
    g.fillRect (headerArea);
    g.setColour (Theme::line);
    g.fillRect (0, topBarHeight - 1, getWidth(), 1);
    g.fillRect (0, headerArea.getBottom() - 1, getWidth(), 1);

    // "THIS PROJECT" collapsible section header
    if (! projectHeaderBounds.isEmpty())
    {
        g.setColour (Theme::surface);
        g.fillRect (projectHeaderBounds);
        g.setColour (Theme::line);
        g.fillRect (projectHeaderBounds.getX(), projectHeaderBounds.getBottom() - 1, projectHeaderBounds.getWidth(), 1);

        const auto s = engine.session.getState();
        const int patCount = s != nullptr ? (int) s->patterns.size() : 0;
        auto hr = projectHeaderBounds.reduced (8, 0);

        // Crisp disclosure triangle matching the TreeView below
        torq::Path tri;
        const float cx = (float) hr.getX() + 4.0f;
        const float cy = (float) hr.getCentreY();
        if (projectExpanded)
        {
            tri.addTriangle (cx - 3.5f, cy - 2.0f, cx + 3.5f, cy - 2.0f, cx, cy + 2.5f);
        }
        else
        {
            tri.addTriangle (cx - 2.0f, cy - 3.5f, cx + 2.5f, cy, cx - 2.0f, cy + 3.5f);
        }
        g.setColour (Theme::dimText);
        g.fillPath (tri);
        hr.removeFromLeft (12);

        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
        g.drawText (torq::String (patCount), hr.removeFromRight (32), torq::Justification::centredRight);

        g.setColour (Theme::text);
        g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
        g.drawText ("THIS PROJECT", hr, torq::Justification::centredLeft);
    }

    // Draggable split divider bar
    if (! splitBarBounds.isEmpty())
    {
        g.setColour (draggingSplit ? Theme::brandOrange().withAlpha (0.35f) : Theme::surface);
        g.fillRect (splitBarBounds);
        g.setColour (Theme::line);
        g.fillRect (splitBarBounds.getX(), splitBarBounds.getY(), splitBarBounds.getWidth(), 1);
        g.fillRect (splitBarBounds.getX(), splitBarBounds.getBottom() - 1, splitBarBounds.getWidth(), 1);

        // Subtle centered grip pill
        g.setColour (draggingSplit ? Theme::brandOrange() : Theme::dimText.withAlpha (0.5f));
        const int gripW = 28;
        g.fillRoundedRectangle ((float) (splitBarBounds.getCentreX() - gripW / 2),
                                (float) splitBarBounds.getCentreY() - 1.0f, (float) gripW, 2.0f, 1.0f);
    }

    // "PATTERN LIBRARY" header bar
    if (! libraryHeaderBounds.isEmpty())
    {
        g.setColour (Theme::surface);
        g.fillRect (libraryHeaderBounds);
        g.setColour (Theme::line);
        g.fillRect (libraryHeaderBounds.getX(), libraryHeaderBounds.getBottom() - 1, libraryHeaderBounds.getWidth(), 1);

        auto hr = libraryHeaderBounds.reduced (8, 0);
        if (openLibraryButton.isVisible())
            hr.removeFromRight (44);
        if (stopPreviewButton.isVisible())
            hr.removeFromRight (44);

        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
        g.drawText (torq::String (totalLibraryItems), hr.removeFromRight (32), torq::Justification::centredRight);

        g.setColour (Theme::brandOrange());
        g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
        g.drawText ("PATTERN LIBRARY", hr, torq::Justification::centredLeft);
    }

    if (dropHover)
    {
        g.setColour (Theme::brandOrange().withAlpha (0.16f));
        g.fillRect (getLocalBounds());
        g.setColour (Theme::brandOrange());
        g.drawRect (getLocalBounds().reduced (1), 2);
    }
}

void PatternPickerView::resized()
{
    auto r = getLocalBounds();

    // Row 1: + New | Clone | Brush | Save
    auto row1 = r.removeFromTop (topBarHeight).reduced (6, 4);
    const int gap = 4;
    const int btnW = torq::jmax (38, (row1.getWidth() - gap * 3) / 4);
    newButton.setBounds (row1.removeFromLeft (btnW));
    row1.removeFromLeft (gap);
    cloneButton.setBounds (row1.removeFromLeft (btnW));
    row1.removeFromLeft (gap);
    brushButton.setBounds (row1.removeFromLeft (btnW));
    row1.removeFromLeft (gap);
    saveButton.setBounds (row1);

    // Row 2: Search | Role/Style | Refresh
    auto row2 = r.removeFromTop (filterBarHeight).reduced (6, 3);
    refreshButton.setBounds (row2.removeFromRight (24));
    row2.removeFromRight (4);
    groupButton.setBounds (row2.removeFromRight (46));
    row2.removeFromRight (4);
    searchBox.setBounds (row2);

    // Section 1: This Project
    projectHeaderBounds = r.removeFromTop (sectionHeaderHeight);
    if (projectExpanded)
    {
        const int maxProjH = torq::jmax (44, r.getHeight() - sectionHeaderHeight - splitBarHeight - 100);
        const int idealH = listContent != nullptr ? listContent->idealHeight() : 44;
        const int targetH = userSizedSplit ? projectSectionHeight : torq::jmin (idealH, torq::jmax (44, (int) (r.getHeight() * 0.42f)));
        const int actualH = torq::jlimit (38, torq::jmax (38, maxProjH), targetH);
        viewport.setVisible (true);
        viewport.setBounds (r.removeFromTop (actualH));
        splitBarBounds = r.removeFromTop (splitBarHeight);
    }
    else
    {
        viewport.setVisible (false);
        viewport.setBounds ({});
        splitBarBounds = {};
    }

    // Section 2: Pattern Library organized tree
    libraryHeaderBounds = r.removeFromTop (sectionHeaderHeight);
    {
        auto hdrBtns = libraryHeaderBounds.reduced (6, 2);
        if (openLibraryButton.isVisible())
        {
            openLibraryButton.setBounds (hdrBtns.removeFromRight (40));
            hdrBtns.removeFromRight (4);
        }
        if (stopPreviewButton.isVisible())
            stopPreviewButton.setBounds (hdrBtns.removeFromRight (40));
    }

    libraryTree.setBounds (r);

    if (listContent != nullptr && viewport.isVisible())
        listContent->rebuild();
}

void PatternPickerView::mouseDown (const torq::MouseEvent& e)
{
    if (projectHeaderBounds.contains (e.getPosition()))
    {
        projectExpanded = ! projectExpanded;
        resized();
        repaint();
        return;
    }

    if (projectExpanded && splitBarBounds.expanded (0, 2).contains (e.getPosition()))
    {
        draggingSplit = true;
        splitDragStartY = e.y;
        splitDragStartHeight = viewport.getHeight();
        repaint();
    }
}

void PatternPickerView::mouseDrag (const torq::MouseEvent& e)
{
    if (! draggingSplit)
        return;

    userSizedSplit = true;
    projectSectionHeight = torq::jmax (38, splitDragStartHeight + (e.y - splitDragStartY));
    resized();
    repaint();
}

void PatternPickerView::mouseUp (const torq::MouseEvent&)
{
    if (draggingSplit)
    {
        draggingSplit = false;
        repaint();
    }
}

void PatternPickerView::mouseMove (const torq::MouseEvent& e)
{
    if (projectExpanded && splitBarBounds.expanded (0, 2).contains (e.getPosition()))
        setMouseCursor (torq::MouseCursor::UpDownResizeCursor);
    else if (projectHeaderBounds.contains (e.getPosition()))
        setMouseCursor (torq::MouseCursor::PointingHandCursor);
    else
        setMouseCursor (torq::MouseCursor::NormalCursor);
}

void PatternPickerView::mouseExit (const torq::MouseEvent&)
{
    setMouseCursor (torq::MouseCursor::NormalCursor);
}

bool PatternPickerView::isInterestedInDragSource (const SourceDetails& details)
{
    return SequenceLibraryView::fileOfDrag (details.description) != torq::File()
        || projectPatternOfDrag (details.description).isValid();
}

void PatternPickerView::itemDragEnter (const SourceDetails&)
{
    dropHover = true;
    repaint();
}

void PatternPickerView::itemDragExit (const SourceDetails&)
{
    dropHover = false;
    repaint();
}

void PatternPickerView::itemDropped (const SourceDetails& details)
{
    dropHover = false;
    repaint();

    if (const auto ref = projectPatternOfDrag (details.description); ref.isValid() && onImportProjectPattern != nullptr)
    {
        onImportProjectPattern (ref.sessionFile, ref.patternIndex);
        return;
    }

    if (const auto file = SequenceLibraryView::fileOfDrag (details.description); file != torq::File() && onImportSequenceAsPattern != nullptr)
        onImportSequenceAsPattern (file);
}
