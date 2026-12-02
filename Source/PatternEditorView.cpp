#include "PatternEditorView.h"
#include "AudioEngine.h"
#include "Theme.h"
#include "TrackColours.h"
#include "BuiltInEffects.h"

namespace
{
    template <typename Fn>
    void editSession (AudioEngine& engine, const torq::String& desc, Fn&& fn)
    {
        auto next = *engine.session.getState();
        if (fn (next))
            engine.session.apply (std::move (next), desc);
    }

    constexpr int headerWidth = 228;
    constexpr int rowHeight = 42;
    constexpr int velDrawerHeight = 56;
    constexpr int padGap = 3;
    constexpr int groupGap = 7;

    torq::Colour patternColour (int index)
    {
        if (index >= 0 && index < (int) TrackColours::palette.size())
            return torq::Colour (TrackColours::palette[(size_t) index].argb);

        return Theme::brandOrange();
    }

    bool channelHasMelodicNotes (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map)
    {
        if (ch == nullptr || ch->notes.empty())
            return false;

        int firstPitch = ch->notes.front().pitch;
        const auto stepDur = pat.stepDuration (map);
        const auto tol = torq::jmax ((torq::int64) 1, stepDur / 3);

        for (auto& n : ch->notes)
        {
            if (n.pitch != firstPitch)
                return true;

            // Check if note lands off the step grid.
            bool onGrid = false;
            for (int s = 0; s < pat.totalSteps(); ++s)
            {
                if (std::abs (n.start - pat.stepFrame (s, map)) <= tol)
                {
                    onGrid = true;
                    break;
                }
            }

            if (! onGrid)
                return true;
        }

        return false;
    }

    std::optional<float> stepVelocityAt (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map, int step)
    {
        if (ch == nullptr)
            return std::nullopt;

        const auto frame = pat.stepFrame (step, map);
        const auto tol = torq::jmax ((torq::int64) 1, pat.stepDuration (map) / 3);

        for (auto& n : ch->notes)
            if (std::abs (n.start - frame) <= tol)
                return n.velocity;

        return std::nullopt;
    }
}

//==============================================================================
class PatternEditorView::RackContent final : public torq::Component
{
public:
    explicit RackContent (PatternEditorView& o) : owner (o) {}

    void setPlayheadStep (int step)
    {
        if (playheadStep != step)
        {
            playheadStep = step;
            repaint();
        }
    }

    void rebuildLayout()
    {
        const auto state = owner.engine.session.getState();
        rows.clear();

        if (state != nullptr)
        {
            for (auto& t : state->tracks)
                if (t.isInstrument && ! t.isBus && ! t.isControl())
                    rows.push_back (t.id);
        }

        int totalH = 8;

        for (auto id : rows)
            totalH += rowHeight + (expandedVelocity.count (id) ? velDrawerHeight : 0) + 4;

        totalH = torq::jmax (totalH + 44, (getParentComponent() != nullptr ? getParentComponent()->getHeight() : 200));
        const auto pat = currentPattern();
        const int steps = pat != nullptr ? pat->totalSteps() : 16;
        const int minW = headerWidth + 16 + steps * 26 + (steps / 4) * groupGap;
        setSize (torq::jmax (minW, (getParentComponent() != nullptr ? getParentComponent()->getWidth() : 600)), totalH);
        repaint();
    }

    void paint (torq::Graphics& g) override
    {
        g.fillAll (Theme::base);
        const auto state = owner.engine.session.getState();

        if (state == nullptr)
            return;

        const auto* pat = state->findPattern (owner.activePatternId);
        const auto map = state->tempoMap();
        const int totalSteps = pat != nullptr ? pat->totalSteps() : 16;

        if (rows.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (13.0f));
            g.drawText ("No instrument tracks yet. Click \"+ Add Instrument\" below to add Drum Machine, Torqwave Synth, StringSwarm, or Sampler.",
                        getLocalBounds().reduced (24), torq::Justification::centred, true);
            return;
        }

        int y = 6;

        for (size_t ri = 0; ri < rows.size(); ++ri)
        {
            const auto trackId = rows[ri];
            const auto* track = state->findTrack (trackId);

            if (track == nullptr)
                continue;

            const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
            const auto chMuted = ch != nullptr && ch->muted;
            const auto trackCol = track->colour >= 0 && track->colour < (int) TrackColours::palette.size()
                                    ? torq::Colour (TrackColours::palette[(size_t) track->colour].argb)
                                    : torq::Colour (TrackColours::palette[ri % TrackColours::palette.size()].argb);

            const auto rowRect = torq::Rectangle<int> (6, y, getWidth() - 12, rowHeight);
            g.setColour (Theme::surface);
            g.fillRoundedRectangle (rowRect.toFloat(), 5.0f);
            g.setColour (Theme::line);
            g.drawRoundedRectangle (rowRect.toFloat().reduced (0.5f), 5.0f, 1.0f);

            // Track colour bar on left
            g.setColour (chMuted ? trackCol.withAlpha (0.3f) : trackCol);
            g.fillRoundedRectangle ((float) rowRect.getX() + 1.0f, (float) rowRect.getY() + 3.0f, 4.0f, (float) rowRect.getHeight() - 6.0f, 2.0f);

            // Mute LED
            const auto led = muteLedRect (y);
            g.setColour (chMuted ? Theme::inset : torq::Colour (0xff38d96c));
            g.fillEllipse (led.toFloat());
            g.setColour (Theme::lineStrong);
            g.drawEllipse (led.toFloat(), 1.0f);

            // Track name + instrument label
            const auto nameRect = nameButtonRect (y);
            g.setColour (chMuted ? Theme::dimText : Theme::textStrong);
            g.setFont (torq::FontOptions (12.5f, torq::Font::bold));
            g.drawText (track->name, nameRect.withHeight (20).translated (0, 2), torq::Justification::centredLeft, true);

            torq::String instName = "No instrument";
            if (auto* inst = owner.engine.getTrackEffects().getInstrument (trackId))
                instName = inst->getName();

            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.5f));
            g.drawText (instName, nameRect.withTrimmedTop (19), torq::Justification::centredLeft, true);

            // PR / Vel / Clear mini buttons
            drawMiniButton (g, prButtonRect (y), "PR", false, Theme::accent);
            drawMiniButton (g, velButtonRect (y), "Vel", expandedVelocity.count (trackId) > 0, Theme::brandOrange());
            drawMiniButton (g, clearButtonRect (y), "x", false, Theme::dimText);

            // Step pads or Melodic Piano Roll preview
            const auto grid = stepGridRect (y);
            const auto melodic = pat != nullptr && channelHasMelodicNotes (ch, *pat, map);

            if (melodic && pat != nullptr && ch != nullptr)
            {
                // Sleek FL-style mini piano roll preview strip
                g.setColour (Theme::inset);
                g.fillRoundedRectangle (grid.toFloat(), 4.0f);
                g.setColour (Theme::line);
                g.drawRoundedRectangle (grid.toFloat(), 4.0f, 1.0f);

                const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (map));
                int minP = 127, maxP = 0;
                for (auto& n : ch->notes)
                {
                    minP = torq::jmin (minP, n.pitch);
                    maxP = torq::jmax (maxP, n.pitch);
                }
                const int span = torq::jmax (12, maxP - minP + 2);

                // Beat grid dividers
                for (int s = 4; s < totalSteps; s += 4)
                {
                    const float gx = grid.getX() + (float) grid.getWidth() * ((float) s / (float) totalSteps);
                    g.setColour (Theme::line.withAlpha (0.55f));
                    g.drawVerticalLine ((int) gx, (float) grid.getY() + 2.0f, (float) grid.getBottom() - 2.0f);
                }

                // Playhead line
                if (playheadStep >= 0 && playheadStep < totalSteps)
                {
                    const float px = grid.getX() + (float) grid.getWidth() * ((float) playheadStep / (float) totalSteps);
                    g.setColour (Theme::brandOrange().withAlpha (0.75f));
                    g.fillRect (px, (float) grid.getY() + 1.0f, 2.5f, (float) grid.getHeight() - 2.0f);
                }

                g.setColour (chMuted ? trackCol.withAlpha (0.35f) : trackCol.brighter (0.15f));
                for (auto& n : ch->notes)
                {
                    const float nx = grid.getX() + (float) grid.getWidth() * (float) ((double) n.start / (double) patLen);
                    const float nw = torq::jmax (4.0f, (float) grid.getWidth() * (float) ((double) n.length / (double) patLen));
                    const float normY = 1.0f - (float) (n.pitch - minP) / (float) span;
                    const float ny = grid.getY() + 4.0f + normY * ((float) grid.getHeight() - 10.0f);
                    g.fillRoundedRectangle (nx, ny, nw, 4.0f, 1.5f);
                }
            }
            else
            {
                for (int s = 0; s < totalSteps; ++s)
                {
                    const auto pad = stepPadRect (y, s, totalSteps);
                    const auto vel = pat != nullptr ? stepVelocityAt (ch, *pat, map, s) : std::nullopt;
                    const bool active = vel.has_value();
                    const bool altGroup = ((s / 4) & 1) == 1;
                    const bool isNow = s == playheadStep;

                    torq::Colour fill;
                    if (active)
                    {
                        const float v = torq::jlimit (0.35f, 1.0f, *vel);
                        fill = chMuted ? trackCol.withAlpha (0.28f) : trackCol.withMultipliedBrightness (0.55f + 0.55f * v);
                    }
                    else
                    {
                        fill = altGroup ? Theme::inset.interpolatedWith (Theme::brandOrange(), 0.08f)
                                        : Theme::inset.brighter (0.04f);
                    }

                    g.setColour (fill);
                    g.fillRoundedRectangle (pad.toFloat(), 3.5f);

                    if (isNow)
                    {
                        g.setColour (Theme::brandOrange());
                        g.drawRoundedRectangle (pad.toFloat().reduced (0.5f), 3.5f, 2.0f);
                    }
                    else
                    {
                        g.setColour (active ? trackCol.brighter (0.3f) : Theme::line);
                        g.drawRoundedRectangle (pad.toFloat().reduced (0.5f), 3.5f, 1.0f);
                    }
                }
            }

            y += rowHeight + 4;

            // Expandable per-step Velocity Graph drawer
            if (expandedVelocity.count (trackId) > 0)
            {
                const auto drawer = torq::Rectangle<int> (grid.getX(), y - 2, grid.getWidth(), velDrawerHeight - 2);
                g.setColour (Theme::inset);
                g.fillRoundedRectangle (drawer.toFloat(), 4.0f);
                g.setColour (Theme::line);
                g.drawRoundedRectangle (drawer.toFloat(), 4.0f, 1.0f);

                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (10.0f));
                g.drawText ("Velocity", torq::Rectangle<int> (16, y + 14, headerWidth - 24, 18), torq::Justification::centredRight);

                for (int s = 0; s < totalSteps; ++s)
                {
                    const auto barCol = stepPadRect (y, s, totalSteps).withY (drawer.getY() + 4).withHeight (drawer.getHeight() - 8);
                    const auto vel = pat != nullptr ? stepVelocityAt (ch, *pat, map, s) : std::nullopt;

                    if (vel.has_value())
                    {
                        const int bh = torq::jmax (4, (int) std::round ((float) barCol.getHeight() * torq::jlimit (0.05f, 1.0f, *vel)));
                        auto fillBar = barCol.withY (barCol.getBottom() - bh).withHeight (bh);
                        g.setColour (trackCol.withAlpha (0.85f));
                        g.fillRoundedRectangle (fillBar.toFloat(), 2.0f);
                    }
                    else
                    {
                        g.setColour (Theme::line.withAlpha (0.35f));
                        g.fillRect (barCol.getX(), barCol.getBottom() - 2, barCol.getWidth(), 2);
                    }
                }

                y += velDrawerHeight;
            }
        }
    }

    void mouseDown (const torq::MouseEvent& e) override
    {
        dragMode = DragMode::none;
        const auto pos = e.getPosition();
        const auto state = owner.engine.session.getState();

        if (state == nullptr)
            return;

        const auto* pat = state->findPattern (owner.activePatternId);
        const int totalSteps = pat != nullptr ? pat->totalSteps() : 16;
        int y = 6;

        for (auto trackId : rows)
        {
            const auto* track = state->findTrack (trackId);

            if (track == nullptr)
                continue;

            const auto rowRect = torq::Rectangle<int> (6, y, getWidth() - 12, rowHeight);

            if (rowRect.contains (pos))
            {
                if (muteLedRect (y).expanded (4).contains (pos))
                {
                    owner.ensureActivePatternExists();
                    const auto sNow = owner.engine.session.getState();
                    const auto* pNow = sNow->findPattern (owner.activePatternId);
                    const auto* ch = pNow != nullptr ? pNow->findChannel (trackId) : nullptr;
                    const bool nextMuted = !(ch != nullptr && ch->muted);
                    editSession (owner.engine, "Mute Pattern Channel", [&] (SessionState& s)
                    {
                        return SessionEdits::setPatternChannelMute (s, owner.activePatternId, trackId, nextMuted);
                    });
                    return;
                }

                if (prButtonRect (y).contains (pos))
                {
                    owner.ensureActivePatternExists();
                    owner.openPianoRoll (trackId);
                    return;
                }

                if (velButtonRect (y).contains (pos))
                {
                    if (expandedVelocity.count (trackId) > 0)
                        expandedVelocity.erase (trackId);
                    else
                        expandedVelocity.insert (trackId);

                    rebuildLayout();
                    return;
                }

                if (clearButtonRect (y).contains (pos))
                {
                    if (owner.activePatternId != 0)
                    {
                        editSession (owner.engine, "Clear Pattern Channel", [&] (SessionState& s)
                        {
                            return SessionEdits::clearPatternChannel (s, owner.activePatternId, trackId);
                        });
                    }
                    return;
                }

                if (nameButtonRect (y).contains (pos))
                {
                    if (e.mods.isPopupMenu())
                    {
                        torq::PopupMenu menu;
                        menu.addItem (1, "Open Piano Roll");
                        menu.addItem (2, "Open Instrument Editor");
                        menu.addSeparator();
                        menu.addItem (3, "Fill Each 2 Steps");
                        menu.addItem (4, "Fill Each 4 Steps");
                        menu.addItem (5, "Fill Each 8 Steps");
                        menu.addSeparator();
                        menu.addItem (6, "Clear Channel");
                        menu.showMenuAsync (torq::PopupMenu::Options(), [this, trackId] (int id)
                        {
                            if (id == 1) { owner.ensureActivePatternExists(); owner.openPianoRoll (trackId); }
                            else if (id == 2 && owner.onOpenTrackInstrument != nullptr) owner.onOpenTrackInstrument (trackId);
                            else if (id == 3) owner.fillSteps (trackId, 2);
                            else if (id == 4) owner.fillSteps (trackId, 4);
                            else if (id == 5) owner.fillSteps (trackId, 8);
                            else if (id == 6 && owner.activePatternId != 0)
                                editSession (owner.engine, "Clear Pattern Channel", [this, trackId] (SessionState& s)
                                {
                                    return SessionEdits::clearPatternChannel (s, owner.activePatternId, trackId);
                                });
                        });
                    }
                    else if (owner.onOpenTrackInstrument != nullptr)
                    {
                        owner.onOpenTrackInstrument (trackId);
                    }
                    return;
                }

                const auto grid = stepGridRect (y);
                if (grid.contains (pos))
                {
                    const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                    const auto defaultPitch = owner.defaultPitchForTrack (*track);
                    const auto melodic = pat != nullptr && channelHasMelodicNotes (ch, *pat, state->tempoMap());

                    if (melodic && ! e.mods.isPopupMenu())
                    {
                        owner.openPianoRoll (trackId);
                        return;
                    }

                    const int step = stepAtX (pos.x, totalSteps);
                    if (step >= 0)
                    {
                        owner.ensureActivePatternExists();
                        const auto sNow = owner.engine.session.getState();
                        const auto* pNow = sNow->findPattern (owner.activePatternId);
                        const auto* chNow = pNow != nullptr ? pNow->findChannel (trackId) : nullptr;
                        const bool currentlyOn = pNow != nullptr && stepVelocityAt (chNow, *pNow, sNow->tempoMap(), step).has_value();
                        const bool paintOn = e.mods.isRightButtonDown() ? false : ! currentlyOn;

                        dragMode = DragMode::steps;
                        dragTrackId = trackId;
                        dragPaintOn = paintOn;
                        dragLastStep = step;

                        editSession (owner.engine, paintOn ? "Add Pattern Step" : "Remove Pattern Step", [&] (SessionState& s)
                        {
                            return SessionEdits::setPatternStep (s, owner.activePatternId, trackId, step, paintOn, defaultPitch, 0.85f);
                        });

                        if (paintOn && owner.onAuditionNote != nullptr)
                            owner.onAuditionNote (trackId, defaultPitch, 0.85f);
                    }
                    return;
                }
            }

            y += rowHeight + 4;

            if (expandedVelocity.count (trackId) > 0)
            {
                const auto grid = stepGridRect (y);
                const auto drawer = torq::Rectangle<int> (grid.getX(), y - 2, grid.getWidth(), velDrawerHeight - 2);

                if (drawer.contains (pos))
                {
                    dragMode = DragMode::velocity;
                    dragTrackId = trackId;
                    dragDrawerRect = drawer;
                    applyVelocityDrag (pos, totalSteps);
                    return;
                }

                y += velDrawerHeight;
            }
        }
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (dragMode == DragMode::none || owner.activePatternId == 0)
            return;

        const auto state = owner.engine.session.getState();

        if (state == nullptr)
            return;

        const auto* pat = state->findPattern (owner.activePatternId);
        const int totalSteps = pat != nullptr ? pat->totalSteps() : 16;

        if (dragMode == DragMode::steps)
        {
            const int step = stepAtX (e.x, totalSteps);

            if (step >= 0 && step != dragLastStep)
            {
                dragLastStep = step;
                const auto* track = state->findTrack (dragTrackId);
                const int pitch = track != nullptr ? owner.defaultPitchForTrack (*track) : 60;
                editSession (owner.engine, dragPaintOn ? "Paint Pattern Step" : "Erase Pattern Step", [&] (SessionState& s)
                {
                    return SessionEdits::setPatternStep (s, owner.activePatternId, dragTrackId, step, dragPaintOn, pitch, 0.85f);
                });
            }
        }
        else if (dragMode == DragMode::velocity)
        {
            applyVelocityDrag (e.getPosition(), totalSteps);
        }
    }

    void mouseUp (const torq::MouseEvent&) override
    {
        dragMode = DragMode::none;
        dragLastStep = -1;
    }

private:
    enum class DragMode { none, steps, velocity };

    const SessionPattern* currentPattern() const
    {
        const auto s = owner.engine.session.getState();
        return s != nullptr ? s->findPattern (owner.activePatternId) : nullptr;
    }

    torq::Rectangle<int> muteLedRect (int y) const       { return { 16, y + rowHeight / 2 - 5, 10, 10 }; }
    torq::Rectangle<int> nameButtonRect (int y) const    { return { 32, y + 3, 106, rowHeight - 6 }; }
    torq::Rectangle<int> prButtonRect (int y) const      { return { 140, y + 10, 28, 22 }; }
    torq::Rectangle<int> velButtonRect (int y) const     { return { 171, y + 10, 28, 22 }; }
    torq::Rectangle<int> clearButtonRect (int y) const   { return { 202, y + 10, 20, 22 }; }
    torq::Rectangle<int> stepGridRect (int y) const      { return { headerWidth + 6, y + 5, torq::jmax (100, getWidth() - headerWidth - 18), rowHeight - 10 }; }

    torq::Rectangle<int> stepPadRect (int y, int step, int totalSteps) const
    {
        const auto grid = stepGridRect (y);
        const int numGroups = torq::jmax (1, (totalSteps + 3) / 4);
        const int totalGaps = (totalSteps - 1) * padGap + (numGroups - 1) * (groupGap - padGap);
        const float padW = torq::jmax (10.0f, (float) (grid.getWidth() - totalGaps) / (float) totalSteps);
        const int group = step / 4;
        const float x = (float) grid.getX() + (float) step * (padW + (float) padGap) + (float) group * (float) (groupGap - padGap);
        return { (int) std::round (x), grid.getY(), torq::jmax (8, (int) std::round (padW)), grid.getHeight() };
    }

    int stepAtX (int x, int totalSteps) const
    {
        for (int s = 0; s < totalSteps; ++s)
            if (stepPadRect (0, s, totalSteps).withY (0).withHeight (10).contains (x, 5))
                return s;

        return -1;
    }

    void applyVelocityDrag (torq::Point<int> pos, int totalSteps)
    {
        const int step = stepAtX (pos.x, totalSteps);

        if (step < 0 || dragDrawerRect.getHeight() <= 8)
            return;

        const float norm = 1.0f - (float) (pos.y - (dragDrawerRect.getY() + 4)) / (float) (dragDrawerRect.getHeight() - 8);
        const float vel = torq::jlimit (0.05f, 1.0f, norm);
        editSession (owner.engine, "Set Step Velocity", [&] (SessionState& s)
        {
            return SessionEdits::setPatternStepVelocity (s, owner.activePatternId, dragTrackId, step, vel);
        });
    }

    static void drawMiniButton (torq::Graphics& g, torq::Rectangle<int> r, const torq::String& text, bool on, torq::Colour tint)
    {
        g.setColour (on ? tint.withAlpha (0.28f) : Theme::inset);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        g.setColour (on ? tint : Theme::line);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);
        g.setColour (on ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (10.0f, torq::Font::bold));
        g.drawText (text, r, torq::Justification::centred);
    }

    PatternEditorView& owner;
    std::vector<torq::uint32> rows;
    std::set<torq::uint32> expandedVelocity;
    int playheadStep = -1;
    DragMode dragMode = DragMode::none;
    torq::uint32 dragTrackId = 0;
    bool dragPaintOn = true;
    int dragLastStep = -1;
    torq::Rectangle<int> dragDrawerRect;
};

//==============================================================================
PatternEditorView::PatternEditorView (AudioEngine& e) : engine (e)
{
    setOpaque (true);

    addAndMakeVisible (patternBox);
    patternBox.setTextWhenNoChoicesAvailable ("No patterns");
    patternBox.onChange = [this]
    {
        if (updatingControls)
            return;

        const auto id = (torq::uint32) patternBox.getSelectedId();

        if (id != 0)
            setActivePattern (id);
    };

    addAndMakeVisible (newButton);
    newButton.setTooltip ("Create a new multi-channel pattern in this session");
    newButton.onClick = [this]
    {
        torq::uint32 created = 0;
        editSession (engine, "New Pattern", [&] (SessionState& s)
        {
            created = SessionEdits::addPattern (s);
            return created != 0;
        });

        if (created != 0)
            setActivePattern (created);
    };

    addAndMakeVisible (cloneButton);
    cloneButton.setTooltip ("Clone the active pattern into a new independent pattern");
    cloneButton.onClick = [this]
    {
        if (activePatternId == 0)
            return;

        torq::uint32 cloned = 0;
        editSession (engine, "Clone Pattern", [&] (SessionState& s)
        {
            cloned = SessionEdits::clonePattern (s, activePatternId);
            return cloned != 0;
        });

        if (cloned != 0)
            setActivePattern (cloned);
    };

    addAndMakeVisible (splitButton);
    splitButton.setTooltip ("Split this multi-channel pattern into one pattern per channel");
    splitButton.onClick = [this] { showSplitMenu(); };

    addAndMakeVisible (placeButton);
    placeButton.setTooltip ("Place the active pattern onto the Multitrack timeline at the cursor");
    placeButton.onClick = [this]
    {
        ensureActivePatternExists();
        if (activePatternId != 0 && onPlacePatternAtCursor != nullptr)
            onPlacePatternAtCursor (activePatternId);
    };

    addAndMakeVisible (saveSeqButton);
    saveSeqButton.setTooltip ("Export the active pattern to your Sequence Library");
    saveSeqButton.onClick = [this]
    {
        if (activePatternId != 0 && onSavePatternToLibrary != nullptr)
            onSavePatternToLibrary (activePatternId);
    };

    for (int b : { 1, 2, 4, 8 })
        barsBox.addItem (torq::String (b) + (b == 1 ? " bar" : " bars"), b);
    barsBox.setSelectedId (1, torq::dontSendNotification);
    barsBox.setTooltip ("Pattern length in bars");
    barsBox.onChange = [this]
    {
        if (updatingControls || activePatternId == 0)
            return;

        const int bars = torq::jlimit (1, 16, barsBox.getSelectedId());
        const auto sNow = engine.session.getState();
        const auto* pat = sNow != nullptr ? sNow->findPattern (activePatternId) : nullptr;
        const int spb = pat != nullptr ? pat->stepsPerBar : 16;
        const double sw = pat != nullptr ? pat->swing : 0.5;
        editSession (engine, "Resize Pattern", [&] (SessionState& s)
        {
            return SessionEdits::setPatternGrid (s, activePatternId, bars, spb, sw);
        });
    };
    addAndMakeVisible (barsBox);

    for (int spb : { 8, 12, 16, 32 })
        stepsBox.addItem (torq::String (spb) + " /bar", spb);
    stepsBox.setSelectedId (16, torq::dontSendNotification);
    stepsBox.setTooltip ("Step sequencer resolution per bar");
    stepsBox.onChange = [this]
    {
        if (updatingControls || activePatternId == 0)
            return;

        const int spb = stepsBox.getSelectedId();
        const auto sNow = engine.session.getState();
        const auto* pat = sNow != nullptr ? sNow->findPattern (activePatternId) : nullptr;
        const int bars = pat != nullptr ? pat->bars : 1;
        const double sw = pat != nullptr ? pat->swing : 0.5;
        editSession (engine, "Set Pattern Steps", [&] (SessionState& s)
        {
            return SessionEdits::setPatternGrid (s, activePatternId, bars, spb, sw);
        });
    };
    addAndMakeVisible (stepsBox);

    addAndMakeVisible (swingLabel);
    swingLabel.setJustificationType (torq::Justification::centredRight);
    swingSlider.setRange (0.0, 100.0, 1.0);
    swingSlider.setTextValueSuffix ("%");
    swingSlider.setTextBoxStyle (torq::Slider::TextBoxRight, false, 40, 22);
    swingSlider.setTooltip ("Step sequencer swing (0% straight to 100% triplet swing)");
    swingSlider.onValueChange = [this]
    {
        if (updatingControls || activePatternId == 0)
            return;

        const double sw = 0.5 + (swingSlider.getValue() / 100.0) * (NoteQuantize::maxSwing - 0.5);
        const auto sNow = engine.session.getState();
        const auto* pat = sNow != nullptr ? sNow->findPattern (activePatternId) : nullptr;
        const int bars = pat != nullptr ? pat->bars : 1;
        const int spb = pat != nullptr ? pat->stepsPerBar : 16;
        editSession (engine, "Set Pattern Swing", [&] (SessionState& s)
        {
            return SessionEdits::setPatternGrid (s, activePatternId, bars, spb, sw);
        });
    };
    addAndMakeVisible (swingSlider);

    addAndMakeVisible (patModeButton);
    patModeButton.setTooltip ("PAT mode: Play loops the active pattern through the session's real instruments");
    patModeButton.onClick = [this] { setPatternPlayMode (true); };

    addAndMakeVisible (songModeButton);
    songModeButton.setTooltip ("SONG mode: Play runs the full Multitrack arrangement");
    songModeButton.onClick = [this] { setPatternPlayMode (false); };

    addAndMakeVisible (playButton);
    playButton.setTooltip ("Play or stop in the selected PAT or SONG mode");
    playButton.onClick = [this]
    {
        if (isPatternPlayMode())
            ensureActivePatternExists();

        if (onTogglePlay != nullptr)
            onTogglePlay();
    };

    backToRackButton.onClick = [this] { closePianoRoll(); };
    addChildComponent (backToRackButton);
    pianoRollTitle.setFont (torq::FontOptions (13.0f, torq::Font::bold));
    addChildComponent (pianoRollTitle);

    rackContent = std::make_unique<RackContent> (*this);
    rackViewport.setViewedComponent (rackContent.get(), false);
    rackViewport.setScrollBarsShown (true, true);
    addAndMakeVisible (rackViewport);

    addInstrumentButton.setTooltip ("Add a new instrument track to the session and Channel Rack");
    addInstrumentButton.onClick = [this] { showAddInstrumentMenu(); };
    addAndMakeVisible (addInstrumentButton);

    configureNoteEditor();
    addChildComponent (noteEditor);

    syncFromSession();
    startTimerHz (30);
}

PatternEditorView::~PatternEditorView()
{
    stopTimer();
}

void PatternEditorView::configureNoteEditor()
{
    noteEditor.readClip = [this] () -> std::optional<NoteEditor::Shown>
    {
        if (pianoRollTrackId == 0 || activePatternId == 0)
            return std::nullopt;

        const auto s = engine.session.getState();

        if (s == nullptr)
            return std::nullopt;

        const auto* pat = s->findPattern (activePatternId);
        const auto* track = s->findTrack (pianoRollTrackId);

        if (pat == nullptr || track == nullptr)
            return std::nullopt;

        const auto map = s->tempoMap();
        const auto patLen = pat->lengthFrames (map);
        const auto* ch = pat->findChannel (pianoRollTrackId);

        NoteClip synthetic;
        synthetic.id = pat->id;
        synthetic.name = pat->name + " - " + track->name;
        synthetic.position = 0;
        synthetic.offset = 0;
        synthetic.length = patLen;
        synthetic.loopLength = patLen;
        synthetic.colour = pat->colour;

        if (ch != nullptr)
        {
            synthetic.notes = ch->notes;
            synthetic.lanes = ch->lanes;
            synthetic.channel = ch->channel;
        }

        NoteEditor::Shown shown;
        shown.clip = std::move (synthetic);
        shown.sampleRate = s->sampleRate;
        shown.beatSeconds = 60.0 / torq::jmax (20.0, s->tempo);
        shown.trackName = pat->name + " : " + track->name;
        shown.hasInstrument = engine.getTrackEffects().getInstrument (pianoRollTrackId) != nullptr;
        shown.drums = track->drumGrid;
        shown.drumMap = track->drumSounds();
        shown.beatsPerBar = s->beatsPerBar;
        shown.key = s->musicalKey;

        // FL-style Ghost Channels: show notes from all other channels in the same pattern!
        for (auto& other : pat->channels)
            if (other.trackId != pianoRollTrackId && ! other.muted)
                for (auto& n : other.notes)
                    shown.ghostNotes.push_back (n);

        return shown;
    };

    noteEditor.apply = [this] (const NoteClip& edited, const torq::String& desc)
    {
        if (pianoRollTrackId == 0 || activePatternId == 0)
            return;

        editSession (engine, desc.isNotEmpty() ? desc : "Edit Pattern Notes", [&] (SessionState& s)
        {
            return SessionEdits::setPatternChannelNotes (s, activePatternId, pianoRollTrackId, edited.notes, edited.lanes);
        });
    };

    noteEditor.audition = [this] (int pitch, float velocity)
    {
        if (pianoRollTrackId != 0 && onAuditionNote != nullptr)
            onAuditionNote (pianoRollTrackId, pitch, velocity);
    };

    noteEditor.showDrums = [this] (bool drums)
    {
        if (pianoRollTrackId == 0)
            return;

        editSession (engine, drums ? "Show Drum Grid" : "Show Piano Roll", [&] (SessionState& s)
        {
            for (auto& t : s.tracks)
                if (t.id == pianoRollTrackId && t.drumGrid != drums)
                {
                    t.drumGrid = drums;
                    return true;
                }
            return false;
        });
    };

    noteEditor.readPlayhead = [this] () -> std::optional<torq::int64>
    {
        if (! engine.getPlayer().isPlaying())
            return std::nullopt;

        if (engine.getPlayer().getSoloPattern() == activePatternId && activePatternId != 0)
            return engine.getPlayer().getPatternPlayheadFrame();

        return std::nullopt;
    };
}

void PatternEditorView::setActivePattern (torq::uint32 patternId)
{
    if (activePatternId == patternId)
        return;

    activePatternId = patternId;

    if (engine.getPlayer().getSoloPattern() != 0 && activePatternId != 0)
        engine.getPlayer().setSoloPattern (activePatternId);

    syncFromSession();

    if (onActivePatternChanged != nullptr)
        onActivePatternChanged (activePatternId);
}

void PatternEditorView::openPianoRoll (torq::uint32 trackId)
{
    pianoRollTrackId = trackId;
    const auto s = engine.session.getState();
    const auto* pat = s != nullptr ? s->findPattern (activePatternId) : nullptr;
    const auto* tr = s != nullptr ? s->findTrack (trackId) : nullptr;
    pianoRollTitle.setText ((pat != nullptr ? pat->name : "Pattern") + " : " + (tr != nullptr ? tr->name : "Track"), torq::dontSendNotification);
    rackViewport.setVisible (false);
    addInstrumentButton.setVisible (false);
    backToRackButton.setVisible (true);
    pianoRollTitle.setVisible (true);
    noteEditor.setVisible (true);
    noteEditor.refresh();
    resized();
    repaint();
}

void PatternEditorView::closePianoRoll()
{
    if (pianoRollTrackId == 0)
        return;

    pianoRollTrackId = 0;
    backToRackButton.setVisible (false);
    pianoRollTitle.setVisible (false);
    noteEditor.setVisible (false);
    rackViewport.setVisible (true);
    addInstrumentButton.setVisible (true);
    rackContent->rebuildLayout();
    resized();
    repaint();
}

void PatternEditorView::setPatternPlayMode (bool patMode)
{
    if (patMode)
    {
        ensureActivePatternExists();
        engine.getPlayer().setSoloPattern (activePatternId);
    }
    else
    {
        engine.getPlayer().setSoloPattern (0);
    }

    syncFromSession();

    if (onPlayModeChanged != nullptr)
        onPlayModeChanged (patMode);
}

bool PatternEditorView::isPatternPlayMode() const noexcept
{
    return engine.getPlayer().getSoloPattern() != 0;
}

void PatternEditorView::ensureActivePatternExists()
{
    const auto s = engine.session.getState();

    if (s != nullptr && s->findPattern (activePatternId) != nullptr)
        return;

    if (s != nullptr && ! s->patterns.empty())
    {
        setActivePattern (s->patterns.front().id);
        return;
    }

    torq::uint32 created = 0;
    editSession (engine, "New Pattern", [&] (SessionState& st)
    {
        created = SessionEdits::addPattern (st);
        return created != 0;
    });

    if (created != 0)
        setActivePattern (created);
}

int PatternEditorView::defaultPitchForTrack (const SessionTrack& track) const noexcept
{
    if (track.drumGrid)
    {
        const auto& sounds = track.drumSounds();
        if (! sounds.empty())
            return sounds.front().pitch;

        return 36;   // C1 Kick
    }

    return 60;       // Middle C
}

void PatternEditorView::fillSteps (torq::uint32 trackId, int everyN)
{
    ensureActivePatternExists();
    const auto sNow = engine.session.getState();
    const auto* pat = sNow != nullptr ? sNow->findPattern (activePatternId) : nullptr;
    const auto* track = sNow != nullptr ? sNow->findTrack (trackId) : nullptr;

    if (pat == nullptr || track == nullptr || everyN <= 0)
        return;

    const int pitch = defaultPitchForTrack (*track);
    const int total = pat->totalSteps();
    editSession (engine, "Fill Pattern Steps", [&] (SessionState& s)
    {
        SessionEdits::clearPatternChannel (s, activePatternId, trackId);
        auto changed = false;

        for (int step = 0; step < total; step += everyN)
            changed = SessionEdits::setPatternStep (s, activePatternId, trackId, step, true, pitch, 0.85f) || changed;

        return changed;
    });
}

void PatternEditorView::showSplitMenu()
{
    if (activePatternId == 0)
        return;

    torq::PopupMenu menu;
    menu.addItem (1, "Split by Channel (Keep Placed Clips)");
    menu.addItem (2, "Split by Channel & Replace Placed Clips on Timeline");
    menu.showMenuAsync (torq::PopupMenu::Options(), [this] (int id)
    {
        if (id != 1 && id != 2)
            return;

        std::vector<torq::uint32> created;
        editSession (engine, "Split Pattern by Channel", [&] (SessionState& s)
        {
            created = SessionEdits::splitPatternByChannel (s, activePatternId, id == 2);
            return ! created.empty();
        });

        if (! created.empty())
            setActivePattern (created.front());
    });
}

void PatternEditorView::showAddInstrumentMenu()
{
    if (onAddInstrumentTrack == nullptr)
        return;

    torq::Array<torq::PluginDescription> instruments;

    if (getInstruments != nullptr)
        instruments = getInstruments();

    if (instruments.isEmpty())
    {
        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.isInstrument)
                instruments.add (d);
    }

    torq::PopupMenu menu;
    torq::PopupMenu thirdParty;

    for (int i = 0; i < instruments.size(); ++i)
    {
        const auto& d = instruments[i];

        if (d.pluginFormatName == "Built-in" || d.manufacturerName == "Torqwave")
            menu.addItem (i + 1, d.name);
        else
            thirdParty.addItem (i + 1, d.name + " (" + d.pluginFormatName + ")");
    }

    if (thirdParty.getNumItems() > 0)
    {
        menu.addSeparator();
        menu.addSubMenu ("Plug-in Instruments", thirdParty);
    }

    menu.showMenuAsync (torq::PopupMenu::Options(), [this, instruments] (int chosen)
    {
        if (chosen > 0 && chosen <= instruments.size() && onAddInstrumentTrack != nullptr)
            onAddInstrumentTrack (instruments[chosen - 1]);
    });
}

void PatternEditorView::refreshNow()
{
    syncFromSession();
}

void PatternEditorView::syncFromSession()
{
    updatingControls = true;
    const auto s = engine.session.getState();

    if (s != nullptr)
    {
        lastSessionVersion = engine.session.getVersion();

        if (activePatternId == 0 || s->findPattern (activePatternId) == nullptr)
            activePatternId = s->patterns.empty() ? 0u : s->patterns.front().id;

        if (pianoRollTrackId != 0 && s->findTrack (pianoRollTrackId) == nullptr)
            closePianoRoll();

        patternBox.clear (torq::dontSendNotification);

        for (auto& p : s->patterns)
            patternBox.addItem (p.name, (int) p.id);

        if (activePatternId != 0)
            patternBox.setSelectedId ((int) activePatternId, torq::dontSendNotification);

        if (const auto* pat = s->findPattern (activePatternId))
        {
            barsBox.setSelectedId (pat->bars, torq::dontSendNotification);
            stepsBox.setSelectedId (pat->stepsPerBar, torq::dontSendNotification);
            const double pct = std::round ((pat->swing - 0.5) / (NoteQuantize::maxSwing - 0.5) * 100.0);
            swingSlider.setValue (torq::jlimit (0.0, 100.0, pct), torq::dontSendNotification);
        }
    }

    const bool patMode = isPatternPlayMode();
    patModeButton.setColour (torq::TextButton::buttonColourId, patMode ? Theme::brandOrange() : Theme::inset);
    patModeButton.setColour (torq::TextButton::textColourOffId, patMode ? torq::Colours::white : Theme::text);
    songModeButton.setColour (torq::TextButton::buttonColourId, ! patMode ? Theme::accent : Theme::inset);
    songModeButton.setColour (torq::TextButton::textColourOffId, ! patMode ? torq::Colours::white : Theme::text);
    swingLabel.setColour (torq::Label::textColourId, Theme::text);
    swingSlider.setColour (torq::Slider::textBoxTextColourId, Theme::text);
    swingSlider.setColour (torq::Slider::textBoxBackgroundColourId, Theme::inset);
    swingSlider.setColour (torq::Slider::textBoxOutlineColourId, Theme::line);
    playButton.setButtonText (engine.getPlayer().isPlaying() ? "Stop" : "Play");

    const bool hasPat = activePatternId != 0;
    cloneButton.setEnabled (hasPat);
    splitButton.setEnabled (hasPat);
    saveSeqButton.setEnabled (hasPat);
    barsBox.setEnabled (hasPat);
    stepsBox.setEnabled (hasPat);
    swingSlider.setEnabled (hasPat);

    updatingControls = false;

    if (rackContent != nullptr)
        rackContent->rebuildLayout();

    if (isPianoRollOpen())
        noteEditor.refresh();

    repaint();
}

void PatternEditorView::timerCallback()
{
    if (engine.session.getVersion() != lastSessionVersion)
        syncFromSession();

    const bool playing = engine.getPlayer().isPlaying();
    const torq::String playText = playing ? "Stop" : "Play";
    if (playButton.getButtonText() != playText)
        playButton.setButtonText (playText);

    const bool patMode = isPatternPlayMode();
    patModeButton.setColour (torq::TextButton::buttonColourId, patMode ? Theme::brandOrange() : Theme::inset);
    songModeButton.setColour (torq::TextButton::buttonColourId, ! patMode ? Theme::accent : Theme::inset);

    int stepNow = -1;

    if (playing && patMode && activePatternId != 0)
    {
        if (const auto s = engine.session.getState())
            if (const auto* pat = s->findPattern (activePatternId))
            {
                const auto map = s->tempoMap();
                const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (map));
                const auto frame = engine.getPlayer().getPatternPlayheadFrame() % patLen;
                stepNow = (int) ((frame * (torq::int64) pat->totalSteps()) / patLen);
            }
    }

    if (stepNow != lastStepHighlight)
    {
        lastStepHighlight = stepNow;
        if (rackContent != nullptr)
            rackContent->setPlayheadStep (stepNow);
    }
}

void PatternEditorView::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    // Top bar background
    auto top = getLocalBounds().removeFromTop (36);
    g.setColour (Theme::surface);
    g.fillRect (top);
    g.setColour (Theme::line);
    g.fillRect (0, top.getBottom() - 1, getWidth(), 1);
}

void PatternEditorView::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (36).reduced (6, 5);

    patModeButton.setBounds (top.removeFromLeft (42));
    top.removeFromLeft (2);
    songModeButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (6);
    playButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (10);

    patternBox.setBounds (top.removeFromLeft (150));
    top.removeFromLeft (4);
    newButton.setBounds (top.removeFromLeft (52));
    top.removeFromLeft (4);
    cloneButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (4);
    splitButton.setBounds (top.removeFromLeft (44));
    top.removeFromLeft (4);
    placeButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (4);
    saveSeqButton.setBounds (top.removeFromLeft (66));
    top.removeFromLeft (10);

    barsBox.setBounds (top.removeFromLeft (72));
    top.removeFromLeft (4);
    stepsBox.setBounds (top.removeFromLeft (96));
    top.removeFromLeft (6);

    if (top.getWidth() >= 110)
    {
        swingLabel.setVisible (true);
        swingSlider.setVisible (true);
        swingLabel.setBounds (top.removeFromLeft (42));
        swingSlider.setBounds (top.removeFromLeft (torq::jmin (120, top.getWidth())));
    }
    else
    {
        swingLabel.setVisible (false);
        swingSlider.setVisible (false);
    }

    if (isPianoRollOpen())
    {
        auto sub = r.removeFromTop (28).reduced (6, 3);
        backToRackButton.setBounds (sub.removeFromLeft (120));
        sub.removeFromLeft (8);
        pianoRollTitle.setBounds (sub);
        noteEditor.setBounds (r);
    }
    else
    {
        auto bottom = r.removeFromBottom (34).reduced (8, 4);
        addInstrumentButton.setBounds (bottom.removeFromLeft (150));
        rackViewport.setBounds (r);
        if (rackContent != nullptr)
            rackContent->rebuildLayout();
    }
}
