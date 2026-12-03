#include "TrackInspector.h"
#include "PluginMenu.h"
#include "Theme.h"

namespace
{
    const SessionTrack* findTrack (const SessionState& s, torq::uint32 id)
    {
        for (auto& t : s.tracks)
            if (t.id == id)
                return &t;

        return nullptr;
    }

    torq::String kindOf (const SessionTrack& t)
    {
        return t.isPattern ? "Pattern track" : t.isFolder ? "Folder" : t.isVca ? "VCA fader" : t.isMaster ? "Master" : t.isBus ? "Bus" : t.isInstrument ? "Instrument track" : "Audio track";
    }
}

//==============================================================================
struct TrackInspector::ContentArea final : public torq::Component
{
    explicit ContentArea (TrackInspector& o) : owner (o) {}

    void paintOverChildren (torq::Graphics& g) override;

    TrackInspector& owner;
};

struct TrackInspector::InsertRow final : public torq::Component
{
    InsertRow (TrackInspector& owner, torq::uint32 fxOwnerId, int slotIndex, int rIndex, int firstEffectSlot, int totalSlots,
               const torq::String& pluginName, const torq::String& formatName, bool bypassed)
        : inspector (owner), fxId (fxOwnerId), slot (slotIndex), rowIndex (rIndex),
          firstSlot (firstEffectSlot), numSlots (totalSlots), name (pluginName), isBypassed (bypassed)
    {
        const torq::Component::SafePointer<TrackInspector> safe (&inspector);
        const auto fid = fxId;
        const auto idx = slot;

        bypass.setToggleState (! bypassed, torq::dontSendNotification);
        bypass.setTooltip (bypassed ? "Bypassed: click to enable" : "Active: click to bypass");
        bypass.onClick = [safe, fid, idx, b = &bypass]
        {
            if (safe != nullptr)
                safe->engine.setTrackPluginBypassed (fid, idx, ! b->getToggleState());
        };

        openButton.setButtonText (pluginName);
        openButton.setConnectedEdges (torq::Button::ConnectedOnRight);
        openButton.setTooltip ("Click to open " + pluginName + " (" + formatName + "); drag up/down to reorder");
        if (bypassed)
            openButton.setAlpha (0.52f);
        openButton.onClick = [this, safe, fid, idx]
        {
            if (dragConsumed)
            {
                dragConsumed = false;
                return;
            }
            if (safe != nullptr && safe->showEditor != nullptr)
                if (auto* p = safe->engine.getTrackEffects().getPlugin (fid, idx))
                    safe->showEditor (*p);
        };
        openButton.addMouseListener (this, false);

        swapButton.setConnectedEdges (torq::Button::ConnectedOnLeft);
        swapButton.setTooltip ("Swap, reorder, or remove " + pluginName);
        swapButton.onClick = [safe, fid, idx, cur = pluginName, btn = &swapButton]
        {
            if (safe != nullptr)
                safe->showSwapEffectMenu (fid, idx, cur, *btn);
        };

        removeButton.setTooltip ("Remove " + pluginName);
        removeButton.onClick = [safe, fid, idx]
        {
            if (safe != nullptr)
                safe->engine.removeTrackPlugin (fid, idx);
        };

        for (auto* c : std::initializer_list<torq::Component*> { &bypass, &openButton, &swapButton, &removeButton })
            addAndMakeVisible (c);

        setMouseCursor (torq::MouseCursor::DraggingHandCursor);
    }

    ~InsertRow() override
    {
        openButton.removeMouseListener (this);
    }

    void paint (torq::Graphics& g) override
    {
        const bool draggingMe = inspector.dragFromRow == rowIndex;
        if (draggingMe)
        {
            g.setColour (Theme::accentDeep.withAlpha (0.45f));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
        }

        // Compact 2x3 drag grip on left edge
        const float gx = 2.0f;
        const float cy = (float) getHeight() * 0.5f;
        g.setColour (draggingMe ? Theme::brandOrange() : (hovered ? Theme::text : Theme::dimText.withAlpha (0.75f)));
        for (int r = -1; r <= 1; ++r)
        {
            g.fillEllipse (gx, cy + (float) r * 4.5f - 1.1f, 2.2f, 2.2f);
            g.fillEllipse (gx + 4.5f, cy + (float) r * 4.5f - 1.1f, 2.2f, 2.2f);
        }
    }

    void mouseEnter (const torq::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const torq::MouseEvent&) override { hovered = false; repaint(); }

    void mouseDown (const torq::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            inspector.showSwapEffectMenu (fxId, slot, name, *this);
            return;
        }
        dragging = false;
        dragConsumed = false;
        downContentY = e.getEventRelativeTo (inspector.content.get()).y;
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        const int cy = e.getEventRelativeTo (inspector.content.get()).y;
        const int thresh = (e.originalComponent == &openButton) ? 6 : 4;
        if (! dragging && std::abs (cy - downContentY) >= thresh)
        {
            dragging = true;
            dragConsumed = true;
        }
        if (dragging)
            inspector.updateInsertDrag (rowIndex, cy);
    }

    void mouseUp (const torq::MouseEvent& e) override
    {
        if (dragging)
        {
            dragging = false;
            inspector.finishInsertDrag (fxId);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds();
        r.removeFromLeft (12); // drag grip
        bypass.setBounds (r.removeFromLeft (22));
        r.removeFromLeft (2);
        removeButton.setBounds (r.removeFromRight (20));
        r.removeFromRight (2);
        swapButton.setBounds (r.removeFromRight (20));
        openButton.setBounds (r);
    }

    TrackInspector& inspector;
    torq::uint32 fxId = 0;
    int slot = 0;
    int rowIndex = 0;
    int firstSlot = 0;
    int numSlots = 0;
    torq::String name;
    bool isBypassed = false;
    bool hovered = false;
    bool dragging = false;
    bool dragConsumed = false;
    int downContentY = 0;
    torq::ToggleButton bypass;
    torq::TextButton openButton;
    torq::TextButton swapButton { torq::String::fromUTF8 ("\xe2\x96\xbc") };
    torq::TextButton removeButton { "x" };
};

void TrackInspector::ContentArea::paintOverChildren (torq::Graphics& g)
{
    if (owner.dragFromRow < 0 || owner.dropGap < 0 || owner.inserts.empty())
        return;
    if (owner.dropGap == owner.dragFromRow || owner.dropGap == owner.dragFromRow + 1)
        return;

    float lineY = 0.0f;
    if (owner.dropGap == 0)
        lineY = (float) owner.inserts.front()->getY() - 2.0f;
    else if (owner.dropGap >= (int) owner.inserts.size())
        lineY = (float) owner.inserts.back()->getBottom() + 2.0f;
    else
        lineY = 0.5f * (float) (owner.inserts[(size_t) owner.dropGap - 1]->getBottom()
                                + owner.inserts[(size_t) owner.dropGap]->getY());

    const float x1 = 8.0f;
    const float x2 = (float) getWidth() - 8.0f;
    g.setColour (Theme::brandOrange());
    g.fillRoundedRectangle (x1 + 3.0f, lineY - 1.5f, x2 - x1 - 6.0f, 3.0f, 1.5f);
    g.fillEllipse (x1, lineY - 3.5f, 7.0f, 7.0f);
    g.fillEllipse (x2 - 7.0f, lineY - 3.5f, 7.0f, 7.0f);
}

//==============================================================================
torq::TextButton& TrackInspector::getInsert (int i)
{
    return inserts[(size_t) i]->openButton;
}

TrackInspector::TrackInspector (AudioEngine& e, std::function<torq::uint32()> toShow)
    : engine (e), trackToShow (std::move (toShow)), content (std::make_unique<ContentArea> (*this))
{
    empty.setJustificationType (torq::Justification::centred);
    Theme::follow (empty, torq::Label::textColourId, Theme::dimText);
    Theme::follow (kind, torq::Label::textColourId, Theme::dimText);
    Theme::follow (noSends, torq::Label::textColourId, Theme::dimText);
    addAndMakeVisible (empty);

    name.setTooltip ("The track's name; type a new one and press Return");
    name.onReturnKey = [this]
    {
        if (const auto typed = name.getText().trim(); typed.isNotEmpty())
            edit ("Rename Track", false, [typed] (SessionTrack& t) { t.name = typed; });

        refresh();
    };
    name.onEscapeKey = [this] { name.giveAwayKeyboardFocus(); refresh(); };
    name.onFocusLost = [this] { name.onReturnKey(); };

    volume.setSliderStyle (torq::Slider::LinearBar);
    volume.setScrollWheelEnabled (true);
    volume.setRange (-60.0, 12.0, 0.1);
    volume.setSkewFactorFromMidPoint (-12.0);
    volume.setDoubleClickReturnValue (true, 0.0);
    volume.setTextValueSuffix (" dB");
    volume.onValueChange = [this]
    {
        auto next = *engine.session.getState();
        torq::uint32 targetId = shownTrack;
        if (const auto* t = findTrack (next, shownTrack); t != nullptr && t->isPattern)
            targetId = SessionEdits::ensurePatternTrackBus (next, shownTrack);
        const auto db = (float) volume.getValue();
        for (auto& t : next.tracks)
            if (t.id == targetId)
            {
                if (torq::exactlyEqual (t.gainDb, db))
                    return;
                const auto before = t;
                t.gainDb = db;
                SessionEdits::followGroup (next, before);
                engine.session.apply (std::move (next), "Track Volume", true);
                return;
            }
    };

    pan.setSliderStyle (torq::Slider::LinearBar);
    pan.setScrollWheelEnabled (true);
    pan.setRange (-100.0, 100.0, 1.0);
    pan.setDoubleClickReturnValue (true, 0.0);
    pan.onValueChange = [this]
    {
        auto next = *engine.session.getState();
        torq::uint32 targetId = shownTrack;
        if (const auto* t = findTrack (next, shownTrack); t != nullptr && t->isPattern)
            targetId = SessionEdits::ensurePatternTrackBus (next, shownTrack);
        const auto p = (float) pan.getValue() / 100.0f;
        for (auto& t : next.tracks)
            if (t.id == targetId)
            {
                if (torq::exactlyEqual (t.pan, p))
                    return;
                const auto before = t;
                t.pan = p;
                SessionEdits::followGroup (next, before);
                engine.session.apply (std::move (next), "Track Pan", true);
                return;
            }
    };

    for (auto* s : { &volume, &pan })
        Theme::follow (*s, torq::Slider::trackColourId, Theme::lineStrong);

    mute.onClick = [this]
    {
        const auto on = mute.getToggleState();
        auto next = *engine.session.getState();
        if (SessionEdits::setTrackMute (next, shownTrack, on))
            engine.session.apply (std::move (next), on ? "Mute Track" : "Unmute Track", false);
    };
    solo.onClick = [this]
    {
        const auto on = solo.getToggleState();
        const auto mods = torq::ModifierKeys::getCurrentModifiers();
        auto next = *engine.session.getState();
        if (SessionEdits::setTrackSolo (next, shownTrack, on, mods.isAltDown()))
            engine.session.apply (std::move (next), on ? "Solo" : "Unsolo", false);
    };

    output.setTooltip ("Where the track plays: the master, or a bus");
    output.onChange = [this]
    {
        const auto index = output.getSelectedItemIndex();

        if (! torq::isPositiveAndBelow (index, (int) outputIds.size()))
            return;

        auto next = *engine.session.getState();
        torq::uint32 targetId = shownTrack;
        if (const auto* t = findTrack (next, shownTrack); t != nullptr && t->isPattern)
            targetId = SessionEdits::ensurePatternTrackBus (next, shownTrack);

        if (SessionEdits::setTrackOutput (next, targetId, outputIds[(size_t) index]))
            engine.session.apply (std::move (next), "Track Output");

        refresh();
    };

    instrument.setTooltip ("Click to open the instrument window (or choose one if empty)");
    instrument.setConnectedEdges (torq::Button::ConnectedOnRight);
    Theme::follow (instrument, torq::TextButton::buttonOnColourId, Theme::accentDeep);
    instrument.onClick = [this]
    {
        if (auto* plugin = engine.getTrackEffects().getInstrument (shownTrack); plugin != nullptr && showEditor)
            showEditor (*plugin);
        else if (showInstrumentMenu != nullptr && shownTrack != 0)
            showInstrumentMenu (shownTrack, instrument);
    };

    instrumentMenu.setTooltip ("Choose, swap, or remove this track's instrument");
    instrumentMenu.setConnectedEdges (torq::Button::ConnectedOnLeft);
    Theme::follow (instrumentMenu, torq::TextButton::buttonOnColourId, Theme::accentDeep);
    instrumentMenu.onClick = [this]
    {
        if (showInstrumentMenu != nullptr && shownTrack != 0)
            showInstrumentMenu (shownTrack, instrumentMenu);
    };

    addFxButton.setTooltip ("Add a built-in or third-party effect to this track");
    addFxButton.onClick = [this] { showAddEffectMenu (addFxButton); };

    emptyAddFxButton.setTooltip ("Add a built-in or third-party effect to this track");
    emptyAddFxButton.onClick = [this] { showAddEffectMenu (emptyAddFxButton); };

    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    for (auto* c : std::initializer_list<torq::Component*> { &kind, &name, &volumeLabel, &volume, &panLabel, &pan, &mute, &solo, &outputLabel, &output,
                                                             &instrumentLabel, &instrument, &instrumentMenu,
                                                             &insertsLabel, &addFxButton, &emptyAddFxButton, &sendsLabel, &noSends })
        content->addChildComponent (c);

    engine.addChangeListener (this);
    engine.session.addChangeListener (this);
    refresh();
    startTimerHz (6);
}

TrackInspector::~TrackInspector()
{
    viewport.setViewedComponent (nullptr, false);
    engine.session.removeChangeListener (this);
    engine.removeChangeListener (this);
}

torq::uint32 TrackInspector::resolveFxTrackId (bool createPatternBusIfNeeded)
{
    const auto state = engine.session.getState();
    const auto* track = findTrack (*state, shownTrack);
    if (track == nullptr)
        return 0;
    if (! track->isPattern)
        return track->id;
    if (track->patternBusId != 0 && findTrack (*state, track->patternBusId) != nullptr)
        return track->patternBusId;
    if (! createPatternBusIfNeeded)
        return 0;

    auto next = *state;
    const auto busId = SessionEdits::ensurePatternTrackBus (next, track->id);
    if (busId != 0)
        engine.session.apply (std::move (next), "Pattern Track Bus");
    return busId;
}

void TrackInspector::showAddEffectMenu (torq::Component& anchor)
{
    torq::Array<torq::PluginDescription> types;
    for (auto& type : engine.knownPlugins.getTypes())
        if (! type.isInstrument)
            types.add (type);

    torq::PopupMenu menu;
    if (types.isEmpty())
        menu.addItem ("No effects found (scan in Plug-ins...)", false, false, nullptr);
    else
        PluginMenu::add (menu, types, 1);

    const torq::Component::SafePointer<TrackInspector> safe (this);
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor), [safe, types] (int choice)
    {
        if (safe == nullptr)
            return;
        const int ti = PluginMenu::chosen (types, choice);
        if (ti < 0)
            return;

        const auto fxId = safe->resolveFxTrackId (true);
        if (fxId == 0)
            return;

        const auto desc = types[ti];
        const auto name = desc.name;
        safe->engine.addTrackPlugin (fxId, desc, [safe, fxId, name] (const torq::String& error)
        {
            if (error.isNotEmpty())
            {
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
                return;
            }
            if (safe == nullptr)
                return;
            const auto& effects = safe->engine.getTrackEffects();
            const int n = effects.getNumSlots (fxId);
            if (safe->showEditor != nullptr && n > 0)
                if (auto* p = effects.getPlugin (fxId, n - 1))
                    safe->showEditor (*p);
        });
    });
}

void TrackInspector::showSwapEffectMenu (torq::uint32 fxOwnerId, int slotIdx, const torq::String& currentName, torq::Component& anchor)
{
    auto& effects = engine.getTrackEffects();
    const bool bypassed = effects.isBypassed (fxOwnerId, slotIdx);
    const auto* inst = effects.getInstrument (fxOwnerId);
    const int totalSlots = effects.getNumSlots (fxOwnerId);
    const int firstEffectSlot = (inst != nullptr && totalSlots > 0 && effects.getPlugin (fxOwnerId, 0) == inst) ? 1 : 0;

    torq::Array<torq::PluginDescription> types;
    for (auto& type : engine.knownPlugins.getTypes())
        if (! type.isInstrument)
            types.add (type);

    torq::PopupMenu menu;
    const torq::Component::SafePointer<TrackInspector> safe (this);

    menu.addItem ("Open Editor", true, false, [safe, fxOwnerId, slotIdx]
    {
        if (safe != nullptr && safe->showEditor != nullptr)
            if (auto* p = safe->engine.getTrackEffects().getPlugin (fxOwnerId, slotIdx))
                safe->showEditor (*p);
    });

    if (! types.isEmpty())
    {
        torq::PopupMenu swapSub;
        PluginMenu::add (swapSub, types, 100);
        menu.addSubMenu ("Swap " + currentName + " with", swapSub);
    }

    const auto st = engine.session.getState();
    const auto* fxTrack = st->findTrack (fxOwnerId);
    if (fxTrack != nullptr && effects.hasSidechain (fxOwnerId, slotIdx))
    {
        const auto slotId = effects.getSlotId (fxOwnerId, slotIdx);
        const auto chosen = fxTrack->sidechainKey (slotId);
        torq::PopupMenu scSub;
        scSub.addItem ("None", true, chosen == 0, [safe, fxOwnerId, slotId]
        {
            if (safe == nullptr) return;
            auto next = *safe->engine.session.getState();
            if (SessionEdits::setSidechain (next, fxOwnerId, slotId, 0u))
                safe->engine.session.apply (std::move (next), "Sidechain");
        });
        for (const auto& t : st->tracks)
        {
            if (! t.isBus && ! t.isControl() && ! t.isPattern && t.id != fxOwnerId)
            {
                const auto kid = t.id;
                scSub.addItem (t.name, ! st->listensTo (t, fxOwnerId), chosen == kid, [safe, fxOwnerId, slotId, kid]
                {
                    if (safe == nullptr) return;
                    auto next = *safe->engine.session.getState();
                    if (SessionEdits::setSidechain (next, fxOwnerId, slotId, kid))
                        safe->engine.session.apply (std::move (next), "Sidechain");
                });
            }
        }
        menu.addSubMenu ("Sidechain Key", scSub);
    }

    menu.addSeparator();
    menu.addItem (bypassed ? "Enable Effect" : "Bypass Effect", true, false, [safe, fxOwnerId, slotIdx, bypassed]
    {
        if (safe != nullptr)
            safe->engine.setTrackPluginBypassed (fxOwnerId, slotIdx, ! bypassed);
    });
    menu.addItem ("Move Up", slotIdx > firstEffectSlot, false, [safe, fxOwnerId, slotIdx]
    {
        if (safe != nullptr)
            safe->engine.moveTrackPlugin (fxOwnerId, slotIdx, slotIdx - 1);
    });
    menu.addItem ("Move Down", slotIdx + 1 < totalSlots, false, [safe, fxOwnerId, slotIdx]
    {
        if (safe != nullptr)
            safe->engine.moveTrackPlugin (fxOwnerId, slotIdx, slotIdx + 1);
    });
    menu.addSeparator();
    menu.addItem ("Remove Effect", true, false, [safe, fxOwnerId, slotIdx]
    {
        if (safe != nullptr)
            safe->engine.removeTrackPlugin (fxOwnerId, slotIdx);
    });

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor), [safe, fxOwnerId, slotIdx, types] (int choice)
    {
        if (safe == nullptr)
            return;
        const int ti = PluginMenu::chosen (types, choice - 99);
        if (ti < 0)
            return;

        const auto desc = types[ti];
        const auto name = desc.name;
        safe->engine.replaceTrackPlugin (fxOwnerId, slotIdx, desc, [safe, fxOwnerId, slotIdx, name] (const torq::String& error)
        {
            if (error.isNotEmpty())
            {
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
                return;
            }
            if (safe != nullptr && safe->showEditor != nullptr)
                if (auto* p = safe->engine.getTrackEffects().getPlugin (fxOwnerId, slotIdx))
                    safe->showEditor (*p);
        });
    });
}

int TrackInspector::computeInsertDropGap (int contentY) const
{
    int gap = 0;
    for (int i = 0; i < (int) inserts.size(); ++i)
        if (contentY > inserts[(size_t) i]->getBounds().getCentreY())
            gap = i + 1;
    return gap;
}

void TrackInspector::updateInsertDrag (int rowIdx, int contentY)
{
    dragFromRow = rowIdx;
    dropGap = computeInsertDropGap (contentY);
    content->repaint();
}

void TrackInspector::finishInsertDrag (torq::uint32 fxOwnerId)
{
    const int fromRow = dragFromRow;
    const int gap = dropGap;
    dragFromRow = -1;
    dropGap = -1;
    content->repaint();

    if (fromRow < 0 || fromRow >= (int) inserts.size() || gap < 0)
        return;
    if (gap == fromRow || gap == fromRow + 1)
        return;

    const int targetRow = (gap > fromRow) ? (gap - 1) : gap;
    if (targetRow < 0 || targetRow >= (int) inserts.size() || targetRow == fromRow)
        return;

    const int fromSlot = inserts[(size_t) fromRow]->slot;
    const int toSlot = inserts[(size_t) targetRow]->slot;
    if (fromSlot != toSlot)
        engine.moveTrackPlugin (fxOwnerId, fromSlot, toSlot);
}

void TrackInspector::edit (const torq::String& description, bool merge, const std::function<void (SessionTrack&)>& change)
{
    auto next = *engine.session.getState();

    for (auto& t : next.tracks)
    {
        if (t.id == shownTrack)
        {
            const auto before = t;
            change (t);

            // Only a real change: a control set to what the session holds makes no step.
            if (t.name == before.name && torq::exactlyEqual (t.gainDb, before.gainDb) && torq::exactlyEqual (t.pan, before.pan)
                && t.mute == before.mute && t.solo == before.solo)
                return;

            SessionEdits::followGroup (next, before);
            engine.session.apply (std::move (next), description, merge);
            return;
        }
    }
}

torq::String TrackInspector::layoutKey (const SessionState& s) const
{
    torq::String key;
    auto& effects = engine.getTrackEffects();
    const auto* shown = findTrack (s, shownTrack);
    const auto fxId = (shown != nullptr && shown->isPattern && shown->patternBusId != 0 && findTrack (s, shown->patternBusId) != nullptr)
                          ? shown->patternBusId
                          : shownTrack;

    for (int i = 0; i < effects.getNumSlots (fxId); ++i)
        if (auto* p = effects.getPlugin (fxId, i))
            key << (int) effects.getSlotId (fxId, i) << ":" << p->getName() << (effects.isBypassed (fxId, i) ? "~" : "") << "|";

    key << "#" << (int) fxId << "#";

    for (auto& t : s.tracks)
        if (t.isBus || t.id == shownTrack)
            key << (int) t.id << ":" << t.name << ";";

    if (const auto* t = findTrack (s, shownTrack))
        for (auto& send : t->sends)
            key << "s" << (int) send.busId << ";";

    return key;
}

void TrackInspector::refresh()
{
    const auto state = engine.session.getState();
    const auto wanted = trackToShow ? trackToShow() : 0;
    const auto* track = findTrack (*state, wanted);
    shownTrack = track != nullptr ? track->id : 0;

    for (auto* c : std::initializer_list<torq::Component*> { &kind, &name, &volumeLabel, &volume, &panLabel, &pan, &mute, &solo, &outputLabel, &output,
                                                             &insertsLabel, &sendsLabel })
        c->setVisible (track != nullptr);

    empty.setVisible (track == nullptr);

    if (track == nullptr)
    {
        instrumentLabel.setVisible (false);
        instrument.setVisible (false);
        instrumentMenu.setVisible (false);
        addFxButton.setVisible (false);
        emptyAddFxButton.setVisible (false);
        noSends.setVisible (false);
        dragFromRow = -1;
        dropGap = -1;
        inserts.clear();
        sends.clear();
        shownLayout.clear();
        resized();
        return;
    }

    kind.setText (kindOf (*track), torq::dontSendNotification);

    if (! name.hasKeyboardFocus (true) && name.getText() != track->name)
        name.setText (track->name, false);

    const auto* patBus = (track->isPattern && track->patternBusId != 0) ? findTrack (*state, track->patternBusId) : nullptr;
    const auto& mixTrack = patBus != nullptr ? *patBus : *track;

    if (! volume.isMouseButtonDown())
        volume.setValue (mixTrack.gainDb, torq::dontSendNotification);

    if (! pan.isMouseButtonDown())
        pan.setValue (std::round (mixTrack.pan * 100.0f), torq::dontSendNotification);

    mute.setToggleState (track->mute, torq::dontSendNotification);
    solo.setToggleState (track->solo, torq::dontSendNotification);

    // A folder has no mix of its own to show; a VCA fader only its volume.
    // A Pattern Track mirrors its linked Pattern Bus so Volume, Pan, Output, Effects, and Sends match every other track.
    for (auto* c : std::initializer_list<torq::Component*> { &volumeLabel, &volume })
        c->setVisible (! track->isFolder);

    for (auto* c : std::initializer_list<torq::Component*> { &panLabel, &pan, &outputLabel, &output, &insertsLabel, &addFxButton, &sendsLabel })
        c->setVisible (! track->isControl());

    const auto fxTrackId = patBus != nullptr ? patBus->id : track->id;

    auto& effects = engine.getTrackEffects();
    auto* plays = effects.getInstrument (track->id);
    const auto showInstrument = track->isInstrument && ! track->isFolder && ! track->isPattern;
    instrumentLabel.setVisible (showInstrument);
    instrument.setVisible (showInstrument);
    instrumentMenu.setVisible (showInstrument && showInstrumentMenu != nullptr);
    instrument.setEnabled (plays != nullptr || showInstrumentMenu != nullptr);
    instrument.setToggleState (plays != nullptr, torq::dontSendNotification);
    instrumentMenu.setToggleState (plays != nullptr, torq::dontSendNotification);
    instrument.setButtonText (plays != nullptr ? plays->getName() : torq::String ("+ Choose Instrument..."));

    if (const auto key = layoutKey (*state); key != shownLayout)
    {
        shownLayout = key;
        dragFromRow = -1;
        dropGap = -1;

        // The output's choices: the master, then each bus but this one.
        output.clear (torq::dontSendNotification);
        outputIds.clear();
        output.addItem ("Master", 1);
        outputIds.push_back (0);

        for (auto& t : state->tracks)
        {
            if (t.takesBusInput() && t.id != track->id)
            {
                outputIds.push_back (t.id);
                output.addItem (t.name, (int) outputIds.size());
            }
        }

        // Effects: every slot except the instrument, with bypass, click-to-edit, swap dropdown, drag-reorder, and remove.
        inserts.clear();
        const int totalSlots = effects.getNumSlots (fxTrackId);
        const auto* fxInst = effects.getInstrument (fxTrackId);
        const int firstEffectSlot = (fxInst != nullptr && totalSlots > 0 && effects.getPlugin (fxTrackId, 0) == fxInst) ? 1 : 0;

        for (int i = 0; i < totalSlots; ++i)
        {
            auto* plugin = effects.getPlugin (fxTrackId, i);

            if (plugin == nullptr || plugin == plays || plugin == fxInst)
                continue;

            const auto desc = plugin->getPluginDescription();
            const int rIdx = (int) inserts.size();
            auto row = std::make_unique<InsertRow> (*this, fxTrackId, i, rIdx, firstEffectSlot, totalSlots,
                                                    desc.name.isNotEmpty() ? desc.name : plugin->getName(),
                                                    desc.pluginFormatName,
                                                    effects.isBypassed (fxTrackId, i));
            content->addAndMakeVisible (row.get());
            inserts.push_back (std::move (row));
        }

        // The sends: the bus, its level and whether it is taken before the volume.
        sends.clear();

        for (auto& send : mixTrack.sends)
        {
            auto row = std::make_unique<Send>();
            row->busId = send.busId;
            const auto* bus = findTrack (*state, send.busId);
            row->name.setText (bus != nullptr ? bus->name : torq::String ("Bus"), torq::dontSendNotification);
            row->level.setSliderStyle (torq::Slider::LinearBar);
            row->level.setScrollWheelEnabled (true);
            row->level.setRange (-60.0, 12.0, 0.1);
            row->level.setSkewFactorFromMidPoint (-12.0);
            row->level.setDoubleClickReturnValue (true, 0.0);
            row->level.setTextValueSuffix (" dB");
            Theme::follow (row->level, torq::Slider::trackColourId, Theme::lineStrong);
            row->pre.setTooltip ("Take the send before the track's volume (pre-fader)");
            auto* r = row.get();
            const auto sendOwnerId = fxTrackId;
            const auto change = [this, r, sendOwnerId] (bool merge)
            {
                auto next = *engine.session.getState();
                const auto* from = findTrack (next, sendOwnerId);
                const auto level = (float) r->level.getValue();
                const auto pre = r->pre.getToggleState();

                // Only a real change: a control set to what the session holds makes no step.
                if (from == nullptr || std::none_of (from->sends.begin(), from->sends.end(), [&] (const SessionSend& s)
                                                     { return s.busId == r->busId && (! torq::exactlyEqual (s.gainDb, level) || s.preFader != pre); }))
                    return;

                if (SessionEdits::setSend (next, sendOwnerId, { r->busId, level, pre }))
                    engine.session.apply (std::move (next), "Send Level", merge);
            };
            row->level.onValueChange = [change] { change (true); };
            row->pre.onClick = [change] { change (false); };

            for (auto* c : std::initializer_list<torq::Component*> { &row->name, &row->level, &row->pre })
                content->addAndMakeVisible (c);

            sends.push_back (std::move (row));
        }
    }

    for (size_t i = 0; i < outputIds.size(); ++i)
        if (outputIds[i] == mixTrack.outputBusId)
            output.setSelectedItemIndex ((int) i, torq::dontSendNotification);

    for (auto& row : sends)
    {
        for (auto& send : mixTrack.sends)
        {
            if (send.busId == row->busId)
            {
                if (! row->level.isMouseButtonDown())
                    row->level.setValue (send.gainDb, torq::dontSendNotification);

                row->pre.setToggleState (send.preFader, torq::dontSendNotification);
            }
        }
    }

    emptyAddFxButton.setVisible (! track->isControl() && inserts.empty());
    noSends.setVisible (! track->isControl() && sends.empty());
    resized();
}

void TrackInspector::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);
}

void TrackInspector::resized()
{
    const auto bounds = getLocalBounds();
    empty.setBounds (bounds.reduced (8));
    viewport.setVisible (shownTrack != 0);
    viewport.setBounds (bounds);

    if (shownTrack == 0)
    {
        content->setSize (torq::jmax (1, bounds.getWidth()), torq::jmax (1, bounds.getHeight()));
        return;
    }

    auto layoutIn = [this] (int contentWidth) -> int
    {
        constexpr int row = 24, fxRow = 28, gap = 4, labelWidth = 62, pad = 8;
        int y = pad;
        const int x = pad;
        const int w = torq::jmax (1, contentWidth - pad * 2);

        const auto take = [&] (int height)
        {
            const torq::Rectangle<int> line (x, y, w, height);
            y += height + gap;
            return line;
        };
        const auto labelled = [&] (torq::Label& label, torq::Component& control)
        {
            if (! control.isVisible())
                return;

            auto line = take (row);
            label.setBounds (line.removeFromLeft (labelWidth));
            control.setBounds (line);
        };
        const auto heading = [&] (torq::Label& label)
        {
            if (! label.isVisible())
                return;

            y += gap;
            label.setBounds (take (18));
        };

        name.setBounds (take (row));
        kind.setBounds (take (16));

        labelled (volumeLabel, volume);
        labelled (panLabel, pan);
        auto switches = take (row);
        mute.setBounds (switches.removeFromLeft (switches.getWidth() / 2));
        solo.setBounds (switches);
        labelled (outputLabel, output);

        if (instrument.isVisible())
        {
            heading (instrumentLabel);
            auto line = take (row);
            if (instrumentMenu.isVisible())
                instrumentMenu.setBounds (line.removeFromRight (22));
            instrument.setBounds (line);
        }

        if (insertsLabel.isVisible())
        {
            y += gap;
            auto fxHdr = take (22);
            if (addFxButton.isVisible())
                addFxButton.setBounds (fxHdr.removeFromRight (56));
            insertsLabel.setBounds (fxHdr);
        }

        for (auto& r : inserts)
            r->setBounds (take (fxRow));

        if (emptyAddFxButton.isVisible())
            emptyAddFxButton.setBounds (take (row));

        heading (sendsLabel);

        for (auto& s : sends)
        {
            auto line = take (row);
            s->name.setBounds (line.removeFromLeft (labelWidth));
            s->pre.setBounds (line.removeFromRight (48));
            s->level.setBounds (line.withTrimmedRight (4));
        }

        if (noSends.isVisible())
            noSends.setBounds (take (row));

        return y + pad;
    };

    int totalH = layoutIn (bounds.getWidth());
    const bool needV = totalH > bounds.getHeight();
    const int contentW = torq::jmax (1, bounds.getWidth() - (needV ? viewport.getScrollBarThickness() : 0));
    if (needV)
        totalH = layoutIn (contentW);

    content->setSize (contentW, torq::jmax (bounds.getHeight(), totalH));
}
