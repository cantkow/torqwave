#include "RackView.h"
#include "Platform.h"
#include "Theme.h"
#include "PluginMenu.h"

//==============================================================================
struct RackView::RowsContent final : public torq::Component
{
    explicit RowsContent (RackView& o) : owner (o) {}

    void paintOverChildren (torq::Graphics& g) override;

    RackView& owner;
};

//==============================================================================
class RackView::SlotRow final : public torq::Component
{
public:
    struct SlotBody final : public torq::Component,
                            public torq::SettableTooltipClient
    {
        SlotBody (SlotRow& ownerRow, torq::String titleText, torq::String fmtText, bool isBypassed)
            : row (ownerRow), title (std::move (titleText)), format (std::move (fmtText)), bypassed (isBypassed)
        {
            setTooltip ("Click to open editor, drag up/down to reorder, right-click for menu");
            setMouseCursor (torq::MouseCursor::PointingHandCursor);
        }

        void paint (torq::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat().reduced (0.5f);
            const bool draggingMe = row.owner.dragFromRow == row.index;
            g.setColour (draggingMe ? Theme::accentDeep.withAlpha (0.55f)
                                    : hovered ? Theme::surface.brighter (0.14f)
                                              : Theme::surface.brighter (0.04f));
            g.fillRoundedRectangle (b, 4.0f);
            g.setColour (draggingMe ? Theme::brandOrange()
                                    : hovered ? Theme::accent.withAlpha (0.7f)
                                              : Theme::line.withAlpha (0.85f));
            g.drawRoundedRectangle (b, 4.0f, 1.0f);

            auto tr = getLocalBounds().reduced (8, 0);
            const float alpha = bypassed ? 0.48f : 1.0f;
            if (format.isNotEmpty() && tr.getWidth() > 140)
            {
                g.setFont (torq::FontOptions (11.0f));
                g.setColour (Theme::dimText.withAlpha (alpha));
                g.drawText (format, tr.removeFromRight (56), torq::Justification::centredRight, true);
                tr.removeFromRight (4);
            }
            g.setFont (torq::FontOptions (12.5f, bypassed ? torq::Font::plain : torq::Font::bold));
            g.setColour (Theme::text.withAlpha (alpha));
            g.drawText (title, tr, torq::Justification::centredLeft, true);
        }

        void mouseEnter (const torq::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const torq::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const torq::MouseEvent& e) override
        {
            dragging = false;
            if (e.mods.isPopupMenu())
            {
                row.showContextMenu (*this);
                return;
            }
            downY = e.getEventRelativeTo (row.owner.rowsContent.get()).y;
        }

        void mouseDrag (const torq::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            const int cy = e.getEventRelativeTo (row.owner.rowsContent.get()).y;
            if (! dragging && std::abs (cy - downY) >= 6)
            {
                dragging = true;
                setMouseCursor (torq::MouseCursor::DraggingHandCursor);
            }
            if (dragging)
                row.owner.updateDrag (row.index, cy);
        }

        void mouseUp (const torq::MouseEvent& e) override
        {
            setMouseCursor (torq::MouseCursor::PointingHandCursor);
            if (e.mods.isPopupMenu())
                return;
            if (dragging)
            {
                dragging = false;
                row.owner.finishDrag();
                return;
            }
            if (getLocalBounds().contains (e.getPosition()))
                row.owner.edit (row.index);
        }

        SlotRow& row;
        torq::String title, format;
        bool bypassed = false;
        bool hovered = false;
        bool dragging = false;
        int downY = 0;
    };

    SlotRow (RackView& o, int slotIndex) : owner (o), index (slotIndex)
    {
        auto* plugin = owner.pluginAt (index);
        const auto description = plugin != nullptr ? plugin->getPluginDescription() : torq::PluginDescription();
        const bool bypassed = owner.isBypassed (index);
        pluginName = description.name;

        body = std::make_unique<SlotBody> (*this, torq::String (index + 1) + ". " + description.name, description.pluginFormatName, bypassed);
        addAndMakeVisible (body.get());

        bypass.setToggleState (! bypassed, torq::dontSendNotification);
        bypass.setTooltip (bypassed ? "Bypassed: click to enable" : "Active: click to bypass");
        bypass.onClick = [this] { owner.setBypassed (index, ! bypass.getToggleState()); };

        swapBtn.setTooltip ("Swap plug-in in slot " + torq::String (index + 1));
        swapBtn.onClick = [this] { owner.showSwapMenu (index, pluginName, swapBtn); };

        remove.setTooltip ("Remove effect");
        remove.onClick = [this] { owner.remove (index); };

        for (auto* c : std::initializer_list<torq::Component*> { &bypass, &swapBtn, &remove })
            addAndMakeVisible (c);

        setMouseCursor (torq::MouseCursor::DraggingHandCursor);
    }

    void showContextMenu (torq::Component& anchor)
    {
        const torq::Component::SafePointer<RackView> safe (&owner);
        const int idx = index;
        const bool bypassed = owner.isBypassed (idx);
        const int total = owner.numSlots();

        torq::Array<torq::PluginDescription> types;
        for (auto& t : owner.engine.knownPlugins.getTypes())
            if (! t.isInstrument)
                types.add (t);

        torq::PopupMenu menu;
        menu.addItem ("Open Editor", true, false, [safe, idx]
        {
            if (safe != nullptr) safe->edit (idx);
        });
        if (! types.isEmpty())
        {
            torq::PopupMenu swapSub;
            PluginMenu::add (swapSub, types, 100);
            menu.addSubMenu ("Swap Plug-in", swapSub);
        }
        menu.addSeparator();
        menu.addItem (bypassed ? "Enable Effect" : "Bypass Effect", true, false, [safe, idx, bypassed]
        {
            if (safe != nullptr) safe->setBypassed (idx, ! bypassed);
        });
        menu.addItem ("Move Up", idx > 0, false, [safe, idx]
        {
            if (safe != nullptr) safe->move (idx, idx - 1);
        });
        menu.addItem ("Move Down", idx + 1 < total, false, [safe, idx]
        {
            if (safe != nullptr) safe->move (idx, idx + 1);
        });
        menu.addSeparator();
        menu.addItem ("Remove Effect", true, false, [safe, idx]
        {
            if (safe != nullptr) safe->remove (idx);
        });

        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor), [safe, idx, types] (int choice)
        {
            const int ti = PluginMenu::chosen (types, choice - 99);
            if (safe != nullptr && ti >= 0)
                safe->replaceEffect (idx, types[ti]);
        });
    }

    void paint (torq::Graphics& g) override
    {
        const bool draggingMe = owner.dragFromRow == index;
        g.setColour (draggingMe ? Theme::raised.brighter (0.12f) : Theme::raised);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 5.0f);

        // Tactile 2x3 drag grip on left edge
        const float gx = 7.0f;
        const float cy = (float) getHeight() * 0.5f;
        g.setColour (draggingMe ? Theme::brandOrange() : (gripHovered ? Theme::text : Theme::dimText.withAlpha (0.75f)));
        for (int r = -1; r <= 1; ++r)
        {
            g.fillEllipse (gx, cy + (float) r * 5.0f - 1.2f, 2.4f, 2.4f);
            g.fillEllipse (gx + 5.0f, cy + (float) r * 5.0f - 1.2f, 2.4f, 2.4f);
        }
    }

    void mouseEnter (const torq::MouseEvent&) override { gripHovered = true; repaint(); }
    void mouseExit (const torq::MouseEvent&) override { gripHovered = false; repaint(); }

    void mouseDown (const torq::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            showContextMenu (*this);
            return;
        }
        gripDragging = false;
        gripDownY = e.getEventRelativeTo (owner.rowsContent.get()).y;
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        const int cy = e.getEventRelativeTo (owner.rowsContent.get()).y;
        if (! gripDragging && std::abs (cy - gripDownY) >= 4)
            gripDragging = true;
        if (gripDragging)
            owner.updateDrag (index, cy);
    }

    void mouseUp (const torq::MouseEvent&) override
    {
        if (gripDragging)
        {
            gripDragging = false;
            owner.finishDrag();
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (5, 4);
        r.removeFromLeft (15); // drag grip
        bypass.setBounds (r.removeFromLeft (24));
        r.removeFromLeft (4);
        remove.setBounds (r.removeFromRight (24));
        r.removeFromRight (4);
        swapBtn.setBounds (r.removeFromRight (24));
        r.removeFromRight (2);
        body->setBounds (r);
    }

private:
    RackView& owner;
    const int index;
    torq::String pluginName;
    bool gripHovered = false;
    bool gripDragging = false;
    int gripDownY = 0;
    torq::ToggleButton bypass;
    std::unique_ptr<SlotBody> body;
    torq::TextButton swapBtn { torq::String::fromUTF8 ("\xe2\x96\xbc") },
                     remove { "x" };
};

void RackView::RowsContent::paintOverChildren (torq::Graphics& g)
{
    if (owner.dragFromRow < 0 || owner.dropGap < 0 || owner.rows.isEmpty())
        return;
    if (owner.dropGap == owner.dragFromRow || owner.dropGap == owner.dragFromRow + 1)
        return;

    float lineY = 0.0f;
    if (owner.dropGap == 0)
        lineY = (float) owner.rows[0]->getY() - 2.0f;
    else if (owner.dropGap >= owner.rows.size())
        lineY = (float) owner.rows.getLast()->getBottom() + 2.0f;
    else
        lineY = 0.5f * (float) (owner.rows[owner.dropGap - 1]->getBottom() + owner.rows[owner.dropGap]->getY());

    const float x1 = 4.0f;
    const float x2 = (float) getWidth() - 4.0f;
    g.setColour (Theme::brandOrange());
    g.fillRoundedRectangle (x1 + 3.0f, lineY - 1.5f, x2 - x1 - 6.0f, 3.0f, 1.5f);
    g.fillEllipse (x1, lineY - 3.5f, 7.0f, 7.0f);
    g.fillEllipse (x2 - 7.0f, lineY - 3.5f, 7.0f, 7.0f);
}

//==============================================================================
RackView::RackView (AudioEngine& e) : engine (e), rowsContent (std::make_unique<RowsContent> (*this))
{
    title.setFont (torq::FontOptions (16.0f, torq::Font::bold));
    addAndMakeVisible (title);
    addAndMakeVisible (addButton);
    addButton.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (applyButton);
    applyButton.setTooltip ("Render the rack's effects into the selection, or the whole file (Cmd-R)");
    applyButton.onClick = [this] { if (onApply != nullptr) onApply(); };
    rowsViewport.setViewedComponent (rowsContent.get(), false);
    rowsViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (rowsViewport);

    engine.addChangeListener (this);
    engine.session.addChangeListener (this);
    rebuildRows();
}

//==============================================================================
torq::uint32 RackView::masterId() const
{
    const auto state = engine.session.getState();
    const auto* master = masterBus ? state->findMaster() : nullptr;
    return master != nullptr ? master->id : 0u;
}

int RackView::numSlots() const
{
    const auto id = masterId();
    return id != 0 ? engine.getTrackEffects().getNumSlots (id) : engine.getNumRackSlots();
}

torq::AudioPluginInstance* RackView::pluginAt (int i) const
{
    const auto id = masterId();
    return id != 0 ? engine.getTrackEffects().getPlugin (id, i) : engine.getRackPlugin (i);
}

bool RackView::isBypassed (int i) const
{
    const auto id = masterId();
    return id != 0 ? engine.getTrackEffects().isBypassed (id, i) : engine.isRackSlotBypassed (i);
}

void RackView::setBypassed (int i, bool bypassed)
{
    if (const auto id = masterId(); id != 0)
        engine.setTrackPluginBypassed (id, i, bypassed);
    else
        engine.setRackSlotBypassed (i, bypassed);
}

void RackView::move (int from, int to)
{
    if (const auto id = masterId(); id != 0)
        engine.moveTrackPlugin (id, from, to);
    else
        engine.moveRackSlot (from, to);
}

void RackView::remove (int i)
{
    if (const auto id = masterId(); id != 0)
        engine.removeTrackPlugin (id, i);
    else
        engine.removeRackSlot (i);
}

void RackView::edit (int i)
{
    if (masterId() != 0)
    {
        if (auto* plugin = pluginAt (i); plugin != nullptr && onEditPlugin != nullptr)
            onEditPlugin (*plugin);
    }
    else if (onEditSlot != nullptr)
    {
        onEditSlot (i);
    }
}

int RackView::computeDropGap (int contentY) const
{
    int gap = 0;
    for (int i = 0; i < rows.size(); ++i)
        if (contentY > rows[i]->getBounds().getCentreY())
            gap = i + 1;
    return gap;
}

void RackView::updateDrag (int rowIdx, int contentY)
{
    dragFromRow = rowIdx;
    dropGap = computeDropGap (contentY);
    rowsContent->repaint();
}

void RackView::finishDrag()
{
    const int fromRow = dragFromRow;
    const int gap = dropGap;
    dragFromRow = -1;
    dropGap = -1;
    rowsContent->repaint();

    if (fromRow < 0 || fromRow >= rows.size() || gap < 0)
        return;
    if (gap == fromRow || gap == fromRow + 1)
        return;

    const int targetRow = (gap > fromRow) ? (gap - 1) : gap;
    if (targetRow >= 0 && targetRow < rows.size() && targetRow != fromRow)
        move (fromRow, targetRow);
}

void RackView::setMasterBus (bool on)
{
    masterBus = on;
    title.setText (on ? "Master Bus Effects" : "Effects Rack", torq::dontSendNotification);
    title.setTooltip (on ? "The Master track's effects: the session's whole mix goes through them, after the tracks and buses and before the "
                           "master volume, and Mix Down writes through them. They are saved with the session and their parameters can be "
                           "automated on the Master track. Each track's own effects are on its FX button."
                         : torq::String());
    applyButton.setVisible (! on);
    rebuildRows();
}

RackView::~RackView()
{
    rowsViewport.setViewedComponent (nullptr, false);
    engine.session.removeChangeListener (this);
    engine.removeChangeListener (this);
}

void RackView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);

    if (rows.isEmpty())
    {
        g.setColour (Theme::dimText);
        g.drawFittedText (masterBus ? torq::String ("No effects on the master bus.\nWhat you add here plays on the whole mix, after the tracks and buses, and is saved with the session.")
                                    : "No effects.\nScan your plug-ins, then add " + Platform::pluginFormats() + " effects here.",
                          getLocalBounds().reduced (16).withTrimmedTop (80), torq::Justification::centredTop, 4);
    }
}

void RackView::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto header = r.removeFromTop (28);
    addButton.setBounds (header.removeFromRight (110));
    header.removeFromRight (6);
    if (applyButton.isVisible())
        applyButton.setBounds (header.removeFromRight (64));

    title.setBounds (header);
    r.removeFromTop (8);

    rowsViewport.setVisible (! rows.isEmpty());
    rowsViewport.setBounds (r);
    const int totalH = (int) rows.size() * 42;
    const bool needV = totalH > r.getHeight();
    const int contentW = torq::jmax (1, r.getWidth() - (needV ? rowsViewport.getScrollBarThickness() : 0));
    rowsContent->setSize (contentW, torq::jmax (r.getHeight(), totalH));

    int y = 0;
    for (auto* row : rows)
    {
        row->setBounds (0, y, contentW, 38);
        y += 42;
    }
}

void RackView::changeListenerCallback (torq::ChangeBroadcaster*)
{
    // The engine also speaks for device changes. Rows are rebuilt only when the rack itself changed,
    // since a row replaced between a button's press and release loses the click.
    std::vector<std::pair<const void*, bool>> now;

    for (int i = 0; i < numSlots(); ++i)
        now.emplace_back (pluginAt (i), isBypassed (i));

    if (now != shown)
        rebuildRows();
}

void RackView::rebuildRows()
{
    dragFromRow = -1;
    dropGap = -1;
    rows.clear();
    shown.clear();

    for (int i = 0; i < numSlots(); ++i)
        shown.emplace_back (pluginAt (i), isBypassed (i));

    for (int i = 0; i < numSlots(); ++i)
        rowsContent->addAndMakeVisible (rows.add (new SlotRow (*this, i)));

    applyButton.setEnabled (! rows.isEmpty());
    resized();
    repaint();
}

void RackView::showAddMenu()
{
    // Effects only: instruments need MIDI and belong on tracks.
    torq::Array<torq::PluginDescription> effects;

    for (auto& type : engine.knownPlugins.getTypes())
        if (! type.isInstrument)
            effects.add (type);

    if (effects.isEmpty())
    {
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::InfoIcon, "No effects found",
                                                "Use Plug-ins... to scan for " + Platform::pluginFormats() + " effects first.");
        return;
    }

    torq::PopupMenu menu;
    PluginMenu::add (menu, effects);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (addButton),
        [this, effects] (int result)
        {
            const auto chosen = PluginMenu::chosen (effects, result);

            if (! torq::isPositiveAndBelow (chosen, effects.size()))
                return;

            addEffect (effects[chosen]);
        });
}

void RackView::showSwapMenu (int slotIndex, const torq::String& currentName, torq::Component& anchor)
{
    torq::Array<torq::PluginDescription> effects;
    for (auto& type : engine.knownPlugins.getTypes())
        if (! type.isInstrument)
            effects.add (type);

    torq::PopupMenu menu;
    if (currentName.isNotEmpty())
        menu.addSectionHeader ("Swap " + currentName + " with...");

    if (effects.isEmpty())
        menu.addItem ("No effects found (scan in Plug-ins...)", false, false, nullptr);
    else
        PluginMenu::add (menu, effects, 1);

    menu.addSeparator();
    const int removeId = 900001;
    menu.addItem (removeId, "Remove Effect");

    const torq::Component::SafePointer<RackView> safe (this);
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor),
        [safe, slotIndex, effects, removeId] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            if (result == removeId)
            {
                safe->remove (slotIndex);
                return;
            }
            const auto chosen = PluginMenu::chosen (effects, result);
            if (torq::isPositiveAndBelow (chosen, effects.size()))
                safe->replaceEffect (slotIndex, effects[chosen]);
        });
}

void RackView::addEffect (const torq::PluginDescription& description)
{
    const auto name = description.name;

    if (const auto id = masterId(); id != 0)
    {
        engine.addTrackPlugin (id, description, [this, name, id, safe = torq::Component::SafePointer<RackView> (this)] (const torq::String& error)
        {
            if (error.isNotEmpty())
            {
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
                return;
            }

            const auto slots = engine.getTrackEffects().getNumSlots (id);

            if (safe != nullptr && onEditPlugin != nullptr && slots > 0)
                if (auto* plugin = engine.getTrackEffects().getPlugin (id, slots - 1))
                    onEditPlugin (*plugin);
        });
        return;
    }

    engine.addPlugin (description, [this, name, safe = torq::Component::SafePointer<RackView> (this)] (const torq::String& error)
    {
        if (error.isNotEmpty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
            return;
        }

        if (safe != nullptr && onEditSlot != nullptr && engine.getNumRackSlots() > 0)
            onEditSlot (engine.getNumRackSlots() - 1);
    });
}

void RackView::replaceEffect (int slotIndex, const torq::PluginDescription& description)
{
    const auto name = description.name;

    if (const auto id = masterId(); id != 0)
    {
        engine.replaceTrackPlugin (id, slotIndex, description, [this, name, id, slotIndex, safe = torq::Component::SafePointer<RackView> (this)] (const torq::String& error)
        {
            if (error.isNotEmpty())
            {
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
                return;
            }

            if (safe != nullptr && onEditPlugin != nullptr)
                if (auto* plugin = engine.getTrackEffects().getPlugin (id, slotIndex))
                    onEditPlugin (*plugin);
        });
        return;
    }

    engine.replaceRackPlugin (slotIndex, description, [this, name, slotIndex, safe = torq::Component::SafePointer<RackView> (this)] (const torq::String& error)
    {
        if (error.isNotEmpty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
            return;
        }

        if (safe != nullptr && onEditSlot != nullptr && slotIndex < engine.getNumRackSlots())
            onEditSlot (slotIndex);
    });
}
