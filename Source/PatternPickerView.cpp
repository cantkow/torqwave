#include "PatternPickerView.h"
#include "AudioEngine.h"
#include "SequenceLibraryView.h"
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
    constexpr int cardHeight = 50;
    constexpr int cardGap = 5;

    torq::Colour colourOf (const SessionPattern& pat, size_t index)
    {
        if (pat.colour >= 0 && pat.colour < (int) TrackColours::palette.size())
            return torq::Colour (TrackColours::palette[(size_t) pat.colour].argb);

        return torq::Colour (TrackColours::palette[index % TrackColours::palette.size()].argb);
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

//==============================================================================
class PatternPickerView::ListContent final : public torq::Component
{
public:
    explicit ListContent (PatternPickerView& o) : owner (o) {}

    void rebuild()
    {
        const auto s = owner.engine.session.getState();
        const int count = s != nullptr ? (int) s->patterns.size() : 0;
        const int h = torq::jmax ((getParentComponent() != nullptr ? getParentComponent()->getHeight() : 200), 8 + count * (cardHeight + cardGap) + 12);
        setSize (torq::jmax (160, (getParentComponent() != nullptr ? getParentComponent()->getWidth() : 600)), h);
        repaint();
    }

    void paint (torq::Graphics& g) override
    {
        g.fillAll (Theme::base);
        const auto s = owner.engine.session.getState();

        if (s == nullptr || s->patterns.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.5f));
            g.drawText ("No patterns yet.\n\nClick \"+ New\" or drag a sequence from the Sequence Library here, then drag patterns onto the Multitrack timeline.",
                        getLocalBounds().reduced (14), torq::Justification::centred, true);
            return;
        }

        const auto map = s->tempoMap();
        int y = 6;

        for (size_t i = 0; i < s->patterns.size(); ++i)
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
            const auto meta = torq::String (pat.bars) + (pat.bars == 1 ? "b" : "b") + " | " + torq::String (pat.activeChannelCount()) + " ch";
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.0f));
            g.drawText (meta, header.removeFromRight (56), torq::Justification::centredRight);

            g.setColour (selected ? Theme::textStrong : Theme::text);
            g.setFont (torq::FontOptions (12.0f, torq::Font::bold));
            g.drawText (pat.name, header, torq::Justification::centredLeft, true);

            // Live mini multi-channel note preview
            const auto preview = card.reduced (10, 4).withTrimmedTop (20);
            g.setColour (Theme::inset);
            g.fillRoundedRectangle (preview.toFloat(), 3.0f);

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
                        const float nx = (float) preview.getX() + (float) preview.getWidth() * (float) ((double) n.start / (double) patLen);
                        const float nw = torq::jmax (2.5f, (float) preview.getWidth() * (float) ((double) n.length / (double) patLen));
                        const float ny = (float) preview.getY() + 2.0f + (1.0f - (float) (n.pitch - minP) / (float) span) * ((float) preview.getHeight() - 5.0f);
                        g.fillRect (nx, ny, nw, 2.2f);
                    }
                }
            }
            else
            {
                g.setColour (Theme::dimText.withAlpha (0.5f));
                g.setFont (torq::FontOptions (9.5f));
                g.drawText ("drag to multitrack", preview, torq::Justification::centred);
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

        int curY = 6;

        for (auto& pat : s->patterns)
        {
            if (y >= curY && y < curY + cardHeight)
                return pat.id;

            curY += cardHeight + cardGap;
        }

        return 0;
    }

    void showPatternMenu (torq::uint32 id)
    {
        torq::PopupMenu menu;
        menu.addItem (1, "Open in Pattern Editor");
        menu.addItem (2, "Place at Cursor");
        menu.addSeparator();
        menu.addItem (3, "Rename...");
        menu.addItem (4, "Clone Pattern");
        menu.addItem (5, "Split by Channel");
        menu.addItem (8, "Quick Render as Audio Clip", owner.onQuickRenderPattern != nullptr);
        menu.addItem (9, "Export as MIDI (.mid)...", owner.onExportPatternMidi != nullptr);
        menu.addItem (6, "Save to Sequence Library...");

        torq::PopupMenu colours;
        for (int i = 0; i < (int) TrackColours::palette.size(); ++i)
            colours.addItem (100 + i, TrackColours::palette[(size_t) i].name);
        menu.addSubMenu ("Colour", colours);

        menu.addSeparator();
        menu.addItem (7, "Delete Pattern");

        menu.showMenuAsync (torq::PopupMenu::Options(), [this, id] (int choice)
        {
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
PatternPickerView::PatternPickerView (AudioEngine& e) : engine (e)
{
    setOpaque (true);

    addAndMakeVisible (newButton);
    newButton.setTooltip ("Create a new pattern");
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

    listContent = std::make_unique<ListContent> (*this);
    viewport.setViewedComponent (listContent.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    syncFromSession();
    startTimerHz (15);
}

PatternPickerView::~PatternPickerView()
{
    stopTimer();
}

void PatternPickerView::setSelectedPattern (torq::uint32 patternId, bool notify)
{
    if (selectedPatternId == patternId)
        return;

    selectedPatternId = patternId;
    cloneButton.setEnabled (selectedPatternId != 0);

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

void PatternPickerView::refreshNow()
{
    syncFromSession();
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
    brushButton.setColour (torq::TextButton::buttonColourId, brushArmed ? Theme::brandOrange() : Theme::inset);
    brushButton.setColour (torq::TextButton::textColourOffId, brushArmed ? torq::Colours::white : Theme::text);

    if (listContent != nullptr)
        listContent->rebuild();
}

void PatternPickerView::timerCallback()
{
    if (engine.session.getVersion() != lastSessionVersion)
        syncFromSession();
}

void PatternPickerView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    auto top = getLocalBounds().removeFromTop (34);
    g.setColour (Theme::surface);
    g.fillRect (top);
    g.setColour (Theme::line);
    g.fillRect (0, top.getBottom() - 1, getWidth(), 1);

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
    auto top = r.removeFromTop (34).reduced (6, 5);
    newButton.setBounds (top.removeFromLeft (52));
    top.removeFromLeft (4);
    cloneButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (4);
    brushButton.setBounds (top.removeFromLeft (52));

    viewport.setBounds (r);
    if (listContent != nullptr)
        listContent->rebuild();
}

bool PatternPickerView::isInterestedInDragSource (const SourceDetails& details)
{
    return SequenceLibraryView::fileOfDrag (details.description) != torq::File();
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

    if (const auto file = SequenceLibraryView::fileOfDrag (details.description); file != torq::File() && onImportSequenceAsPattern != nullptr)
        onImportSequenceAsPattern (file);
}
