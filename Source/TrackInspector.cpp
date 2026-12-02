#include "TrackInspector.h"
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

TrackInspector::TrackInspector (AudioEngine& e, std::function<torq::uint32()> toShow)
    : engine (e), trackToShow (std::move (toShow))
{
    empty.setJustificationType (torq::Justification::centred);
    Theme::follow (empty, torq::Label::textColourId, Theme::dimText);
    Theme::follow (kind, torq::Label::textColourId, Theme::dimText);
    Theme::follow (noInserts, torq::Label::textColourId, Theme::dimText);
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
    volume.setScrollWheelEnabled (false);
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
    pan.setScrollWheelEnabled (false);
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

    mute.onClick = [this] { edit ("Mute Track", false, [on = mute.getToggleState()] (SessionTrack& t) { t.mute = on; }); };
    solo.onClick = [this] { edit ("Solo Track", false, [on = solo.getToggleState()] (SessionTrack& t) { t.solo = on; }); };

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

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    for (auto* c : std::initializer_list<torq::Component*> { &kind, &name, &volumeLabel, &volume, &panLabel, &pan, &mute, &solo, &outputLabel, &output,
                                                             &instrumentLabel, &instrument, &instrumentMenu, &insertsLabel, &noInserts, &sendsLabel, &noSends })
        content.addChildComponent (c);

    engine.session.addChangeListener (this);
    refresh();
    startTimerHz (6);
}

TrackInspector::~TrackInspector()
{
    viewport.setViewedComponent (nullptr, false);
    engine.session.removeChangeListener (this);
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
            key << p->getName() << (effects.isBypassed (fxId, i) ? "~" : "") << "|";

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
        noInserts.setVisible (false);
        noSends.setVisible (false);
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
    // A Pattern Track mirrors its linked Pattern Bus so Volume, Pan, Output, Inserts, and Sends match every other track.
    for (auto* c : std::initializer_list<torq::Component*> { &volumeLabel, &volume })
        c->setVisible (! track->isFolder);

    for (auto* c : std::initializer_list<torq::Component*> { &panLabel, &pan, &outputLabel, &output, &insertsLabel, &sendsLabel })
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

        // The inserts: every slot but the instrument, a click opening its window.
        inserts.clear();

        for (int i = 0; i < effects.getNumSlots (fxTrackId); ++i)
        {
            auto* plugin = effects.getPlugin (fxTrackId, i);

            if (plugin == nullptr || plugin == plays)
                continue;

            auto* b = inserts.add (new torq::TextButton (plugin->getName() + (effects.isBypassed (fxTrackId, i) ? "  (bypassed)" : "")));
            b->setTooltip ("Open " + plugin->getName() + "'s window");
            b->onClick = [this, fxTrackId, slot = effects.getSlotId (fxTrackId, i)]
            {
                if (auto* p = engine.getTrackEffects().findSlot (fxTrackId, slot); p != nullptr && showEditor)
                    showEditor (*p);
            };
            content.addAndMakeVisible (b);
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
            row->level.setScrollWheelEnabled (false);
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
                content.addAndMakeVisible (c);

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

    noInserts.setVisible (! track->isControl() && inserts.isEmpty());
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
        content.setSize (torq::jmax (1, bounds.getWidth()), torq::jmax (1, bounds.getHeight()));
        return;
    }

    auto layoutIn = [this] (int contentWidth) -> int
    {
        constexpr int row = 24, gap = 4, labelWidth = 62, pad = 8;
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

        heading (insertsLabel);

        for (auto* b : inserts)
            b->setBounds (take (row));

        if (noInserts.isVisible())
            noInserts.setBounds (take (row));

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

    content.setSize (contentW, torq::jmax (bounds.getHeight(), totalH));
}
