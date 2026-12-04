#include "PatternEditorView.h"
#include "SequenceLibraryView.h"
#include "SequenceLibrary.h"
#include "NoteTools.h"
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

    constexpr int headerWidth = 378;
    constexpr int rulerHeight = 20;
    constexpr int foldHeaderHeight = 26;
    constexpr int unusedFoldHeight = 22;
    constexpr int rowHeight = 42;
    constexpr int velDrawerHeight = 62;
    constexpr int padGap = 3;
    constexpr int groupGap = 7;

    torq::String midiNoteLabel (int pitch)
    {
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int p = torq::jlimit (0, 127, pitch);
        return torq::String (names[p % 12]) + torq::String ((p / 12) - 1);
    }

    std::optional<int> stepPitchAt (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map, int step)
    {
        if (ch == nullptr)
            return std::nullopt;

        const auto frame = pat.stepFrame (step, map);
        const auto tol = torq::jmax ((torq::int64) 1, pat.stepDuration (map) / 3);

        for (auto& n : ch->notes)
            if (std::abs (n.start - frame) <= tol)
                return n.pitch;

        return std::nullopt;
    }

    std::optional<float> stepPanAt (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map, int step)
    {
        if (ch == nullptr)
            return std::nullopt;

        const auto frame = pat.stepFrame (step, map);
        const auto tol = torq::jmax ((torq::int64) 1, pat.stepDuration (map) / 3);

        for (const auto& lane : ch->lanes)
        {
            if (lane.controller != 10)
                continue;
            for (const auto& pt : lane.envelope.points)
                if (std::abs (pt.frame - frame) <= tol)
                    return pt.value;
        }

        return std::nullopt;
    }

    void drawMiniKnob (torq::Graphics& g, torq::Rectangle<int> r, float norm, bool bipolar, torq::Colour accent, const torq::String& tag)
    {
        const auto area = r.toFloat().reduced (1.5f);
        const auto cx = area.getCentreX();
        const auto cy = area.getCentreY();
        const auto rad = torq::jmin (area.getWidth(), area.getHeight()) * 0.5f;
        const float startAng = torq::MathConstants<float>::pi * 1.25f;
        const float endAng = torq::MathConstants<float>::pi * 2.75f;
        const float curAng = startAng + torq::jlimit (0.0f, 1.0f, norm) * (endAng - startAng);

        g.setColour (Theme::inset);
        g.fillEllipse (area);
        g.setColour (Theme::lineStrong);
        g.drawEllipse (area, 1.0f);

        torq::Path trackArc;
        trackArc.addCentredArc (cx, cy, rad - 1.5f, rad - 1.5f, 0.0f, startAng, endAng, true);
        g.setColour (Theme::line);
        g.strokePath (trackArc, torq::PathStrokeType (1.8f));

        torq::Path valArc;
        if (bipolar)
        {
            const float midAng = 0.5f * (startAng + endAng);
            valArc.addCentredArc (cx, cy, rad - 1.5f, rad - 1.5f, 0.0f, torq::jmin (midAng, curAng), torq::jmax (midAng, curAng), true);
        }
        else
        {
            valArc.addCentredArc (cx, cy, rad - 1.5f, rad - 1.5f, 0.0f, startAng, curAng, true);
        }
        g.setColour (accent);
        g.strokePath (valArc, torq::PathStrokeType (2.0f));

        const float px = cx + std::sin (curAng) * (rad - 3.0f);
        const float py = cy - std::cos (curAng) * (rad - 3.0f);
        g.setColour (Theme::textStrong);
        g.drawLine (cx, cy, px, py, 1.4f);

        if (tag.isNotEmpty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (7.5f, torq::Font::bold));
            g.drawText (tag, r.getX(), r.getBottom() - 1, r.getWidth(), 9, torq::Justification::centred, false);
        }
    }

    bool patternUsesTrack (const SessionPattern& pat, torq::uint32 trackId) noexcept
    {
        if (const auto* ch = pat.findChannel (trackId))
            return ! ch->notes.empty() || ! ch->lanes.empty();

        return false;
    }

    torq::Colour patternColour (int index)
    {
        if (index >= 0 && index < (int) TrackColours::palette.size())
            return torq::Colour (TrackColours::palette[(size_t) index].argb);

        return Theme::brandOrange();
    }

    bool channelHasMelodicNotes (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map, bool drumGrid)
    {
        if (ch == nullptr || ch->notes.empty())
            return false;

        int firstPitch = ch->notes.front().pitch;
        const int totalSteps = pat.totalSteps();
        const auto stepDur = pat.stepDuration (map);
        const auto tol = torq::jmax ((torq::int64) 1, stepDur / 3);

        for (auto& n : ch->notes)
        {
            // Drum kits naturally trigger multiple drum pitches (kick/snare/hat) on step pads;
            // keep them in Step Pads mode unless they contain off-grid timings!
            if (! drumGrid && n.pitch != firstPitch)
                return true;

            // Binary-search the monotonic step grid so long patterns (up to 256 bars) stay O(log N) per note.
            int lo = 0;
            int hi = totalSteps - 1;
            while (lo < hi)
            {
                const int mid = lo + (hi - lo) / 2;
                if (pat.stepFrame (mid, map) < n.start)
                    lo = mid + 1;
                else
                    hi = mid;
            }

            bool onGrid = std::abs (n.start - pat.stepFrame (lo, map)) <= tol;
            if (! onGrid && lo > 0)
                onGrid = std::abs (n.start - pat.stepFrame (lo - 1, map)) <= tol;

            if (! onGrid)
                return true;
        }

        return false;
    }

    std::optional<float> stepVelocityAt (const PatternChannel* ch, const SessionPattern& pat, const Metronome::TempoMap& map, int step)
    {
        if (ch == nullptr || ch->notes.empty())
            return std::nullopt;

        const auto frame = pat.stepFrame (step, map);
        const auto tol = torq::jmax ((torq::int64) 1, pat.stepDuration (map) / 3);
        const auto lowBound = frame - tol;

        auto it = std::lower_bound (ch->notes.begin(), ch->notes.end(), lowBound,
                                    [] (const ClipNote& n, torq::int64 target) { return n.start < target; });

        for (; it != ch->notes.end() && it->start <= frame + tol; ++it)
            if (std::abs (it->start - frame) <= tol)
                return it->velocity;

        return std::nullopt;
    }
}

//==============================================================================
class PatternEditorView::RackContent final : public torq::Component,
                                             public torq::SettableTooltipClient
{
public:
    struct Item
    {
        enum class Kind { patternFold, unusedFold, channelRow };
        Kind kind = Kind::channelRow;
        torq::uint32 patternId = 0;
        torq::uint32 trackId = 0;
        int y = 0;
        int h = rowHeight;
        int count = 0;       // active track count (patternFold) or unused count (unusedFold)
        bool expanded = true;
        bool unused = false; // channelRow from the unused fold
    };

    explicit RackContent (PatternEditorView& o) : owner (o) {}

    void setPlayheadStep (int step)
    {
        if (playheadStep != step)
        {
            playheadStep = step;
            repaint();
        }
    }

    void setDropHighlight (torq::uint32 patId, torq::uint32 trkId)
    {
        if (dropPatternId != patId || dropTrackId != trkId)
        {
            dropPatternId = patId;
            dropTrackId = trkId;
            repaint();
        }
    }

    std::pair<torq::uint32, torq::uint32> channelAtY (int yPos) const
    {
        for (auto& it : items)
            if (it.kind == Item::Kind::channelRow && yPos >= it.y && yPos < it.y + it.h)
                return { it.patternId, it.trackId };

        return { owner.activePatternId, 0u };
    }

    void setPatternCollapsed (torq::uint32 patternId, bool collapsed)
    {
        if (collapsed)
            collapsedPatterns.insert (patternId);
        else
            collapsedPatterns.erase (patternId);
        rebuildLayout();
    }

    bool isPatternCollapsed (torq::uint32 patternId) const
    {
        return collapsedPatterns.count (patternId) > 0;
    }

    void setUnusedExpanded (torq::uint32 patternId, bool expanded)
    {
        if (expanded)
            expandedUnused.insert (patternId);
        else
            expandedUnused.erase (patternId);
        rebuildLayout();
    }

    bool isUnusedExpanded (torq::uint32 patternId) const
    {
        return expandedUnused.count (patternId) > 0;
    }

    int visibleChannelRows() const
    {
        int n = 0;
        for (auto& it : items)
            if (it.kind == Item::Kind::channelRow)
                ++n;
        return n;
    }

    enum class ChannelViewMode { autoMode, forcePads, forceMini };

    void setChannelViewMode (torq::uint32 patId, torq::uint32 trackId, ChannelViewMode mode)
    {
        channelViewModes[{ patId, trackId }] = mode;
        repaint();
    }

    bool shouldShowMiniRoll (torq::uint32 patId, torq::uint32 trackId, const PatternChannel* ch,
                             const SessionPattern* pat, const Metronome::TempoMap& map, bool drumGrid) const
    {
        if (auto it = channelViewModes.find ({ patId, trackId }); it != channelViewModes.end())
        {
            if (it->second == ChannelViewMode::forcePads) return false;
            if (it->second == ChannelViewMode::forceMini) return pat != nullptr && ch != nullptr && ! ch->notes.empty();
        }
        return pat != nullptr && channelHasMelodicNotes (ch, *pat, map, drumGrid);
    }

    void rebuildLayout()
    {
        const auto state = owner.engine.session.getState();
        allInstrumentTracks.clear();
        items.clear();

        if (state != nullptr)
        {
            for (auto& t : state->tracks)
                if (t.isInstrument && ! t.isBus && ! t.isControl())
                    allInstrumentTracks.push_back (t.id);
        }

        int y = rulerHeight + 6;
        int maxSteps = 16;

        auto appendPatternSection = [&] (const SessionPattern* pat, bool drawPatternFold)
        {
            const torq::uint32 patId = pat != nullptr ? pat->id : 0u;
            if (pat != nullptr)
                maxSteps = torq::jmax (maxSteps, pat->totalSteps());

            std::vector<torq::uint32> activeTracks, unusedTracks;
            for (auto tid : allInstrumentTracks)
            {
                if (pat != nullptr && patternUsesTrack (*pat, tid))
                    activeTracks.push_back (tid);
                else
                    unusedTracks.push_back (tid);
            }

            const bool patExpanded = patId == 0 || collapsedPatterns.count (patId) == 0;

            if (drawPatternFold && pat != nullptr)
            {
                items.push_back ({ Item::Kind::patternFold, patId, 0u, y, foldHeaderHeight, (int) activeTracks.size(), patExpanded, false });
                y += foldHeaderHeight + 4;
            }

            if (! patExpanded)
                return;

            // If a pattern has no notes yet, show all instrument tracks directly so the user can
            // start clicking steps immediately; once >= 1 track has notes, fold unused tracks!
            const bool foldUnused = pat != nullptr && ! activeTracks.empty() && ! unusedTracks.empty();
            const auto& shownActive = foldUnused ? activeTracks : allInstrumentTracks;

            for (auto tid : shownActive)
            {
                const auto velKey = std::pair<torq::uint32, torq::uint32> { patId, tid };
                const bool velOpen = expandedVelocity.count (velKey) > 0;
                items.push_back ({ Item::Kind::channelRow, patId, tid, y, rowHeight, 0, velOpen, false });
                y += rowHeight + 4 + (velOpen ? velDrawerHeight : 0);
            }

            if (foldUnused)
            {
                const bool unExpanded = expandedUnused.count (patId) > 0;
                items.push_back ({ Item::Kind::unusedFold, patId, 0u, y, unusedFoldHeight, (int) unusedTracks.size(), unExpanded, true });
                y += unusedFoldHeight + 4;

                if (unExpanded)
                {
                    for (auto tid : unusedTracks)
                    {
                        const auto velKey = std::pair<torq::uint32, torq::uint32> { patId, tid };
                        const bool velOpen = expandedVelocity.count (velKey) > 0;
                        items.push_back ({ Item::Kind::channelRow, patId, tid, y, rowHeight, 0, velOpen, true });
                        y += rowHeight + 4 + (velOpen ? velDrawerHeight : 0);
                    }
                }
            }
        };

        if (state != nullptr && ! allInstrumentTracks.empty())
        {
            if (owner.showAllPatterns && ! state->patterns.empty())
            {
                for (auto& p : state->patterns)
                    appendPatternSection (&p, true);
            }
            else
            {
                const auto* pat = state->findPattern (owner.activePatternId);
                // Show collapsible pattern header whenever the session has patterns, so the user can
                // fold/unfold even the active pattern cleanly.
                appendPatternSection (pat, pat != nullptr);
            }
        }

        const int totalH = torq::jmax (y + 44, (getParentComponent() != nullptr ? getParentComponent()->getHeight() : 200));
        const int minW = headerWidth + 16 + maxSteps * 26 + (maxSteps / 4) * groupGap;
        setSize (torq::jmax (minW, (getParentComponent() != nullptr ? getParentComponent()->getWidth() : 600)), totalH);
        repaint();
    }

    void paint (torq::Graphics& g) override
    {
        g.fillAll (Theme::base);
        const auto state = owner.engine.session.getState();

        if (state == nullptr)
            return;

        const auto* activePat = state->findPattern (owner.activePatternId);
        const auto map = state->tempoMap();
        const int rulerSteps = activePat != nullptr ? activePat->totalSteps() : 16;
        const auto clip = g.getClipBounds();
        const int visLeft = clip.getX() - 40;
        const int visRight = clip.getRight() + 40;

        if (allInstrumentTracks.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (13.0f));
            g.drawText ("No instrument tracks yet. Click \"+ Add Instrument\" below to add Drum Machine, Torqwave Synth, StringSwarm, or Sampler.",
                        getLocalBounds().reduced (24), torq::Justification::centred, true);
            return;
        }

        // Beat & bar ruler aligned directly over the step pads
        {
            const int beatsPerBar = torq::jmax (1, state->beatsPerBar);
            const int spb = activePat != nullptr ? activePat->stepsPerBar : 16;
            const int stepsPerBeat = torq::jmax (1, spb / beatsPerBar);
            g.setColour (Theme::surface.withAlpha (0.65f));
            g.fillRect (0, 0, getWidth(), rulerHeight);
            g.setColour (Theme::line);
            g.fillRect (0, rulerHeight - 1, getWidth(), 1);

            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
            g.drawText (owner.showAllPatterns ? "PATTERNS & CHANNELS" : "CHANNELS", 14, 0, headerWidth - 20, rulerHeight, torq::Justification::centredLeft);

            for (int s = 0; s < rulerSteps; ++s)
            {
                const auto pad = stepPadRect (0, s, rulerSteps);
                if (pad.getRight() < visLeft)
                    continue;
                if (pad.getX() > visRight)
                    break;
                const bool isBeat = (s % stepsPerBeat) == 0;
                const bool isBar = (s % spb) == 0;
                const bool isNow = s == playheadStep;

                if (isBeat)
                {
                    const int barNum = (s / spb) + 1;
                    const int beatNum = ((s % spb) / stepsPerBeat) + 1;
                    const torq::String lbl = (activePat != nullptr && activePat->bars > 1)
                                               ? (beatNum == 1 ? torq::String (barNum) : (torq::String (barNum) + "." + torq::String (beatNum)))
                                               : torq::String (beatNum);
                    g.setColour (isNow ? Theme::brandOrange() : (isBar ? Theme::textStrong : Theme::dimText));
                    g.setFont (torq::FontOptions (isBar ? 11.0f : 10.5f, isBar ? torq::Font::bold : torq::Font::plain));
                    g.drawText (lbl, pad.getX(), 0, torq::jmax (pad.getWidth() + 8, 22), rulerHeight, torq::Justification::centredLeft, false);
                }
                else if (isNow)
                {
                    g.setColour (Theme::brandOrange());
                    g.fillEllipse ((float) pad.getCentreX() - 2.5f, (float) rulerHeight * 0.5f - 2.5f, 5.0f, 5.0f);
                }
            }
        }

        for (const auto& item : items)
        {
            if (item.kind == Item::Kind::patternFold)
            {
                const auto* pat = state->findPattern (item.patternId);
                if (pat == nullptr)
                    continue;

                const bool isActive = pat->id == owner.activePatternId;
                const auto col = patternColour (pat->colour);
                const auto bar = torq::Rectangle<int> (6, item.y, getWidth() - 12, item.h);
                g.setColour (isActive ? Theme::surface.interpolatedWith (col, 0.14f) : Theme::surface.withAlpha (0.85f));
                g.fillRoundedRectangle (bar.toFloat(), 4.5f);
                g.setColour (isActive ? col.withAlpha (0.75f) : Theme::line);
                g.drawRoundedRectangle (bar.toFloat().reduced (0.5f), 4.5f, isActive ? 1.2f : 1.0f);

                g.setColour (col);
                g.fillRoundedRectangle ((float) bar.getX() + 1.0f, (float) bar.getY() + 3.0f, 4.0f, (float) bar.getHeight() - 6.0f, 2.0f);

                // Disclosure triangle
                const auto tri = torq::Rectangle<float> ((float) bar.getX() + 12.0f, (float) bar.getCentreY() - 4.0f, 8.0f, 8.0f);
                torq::Path p;
                if (item.expanded)
                    p.addTriangle (tri.getTopLeft(), tri.getTopRight(), { tri.getCentreX(), tri.getBottom() });
                else
                    p.addTriangle (tri.getTopLeft(), tri.getBottomLeft(), { tri.getRight(), tri.getCentreY() });
                g.setColour (Theme::textStrong);
                g.fillPath (p);

                g.setColour (Theme::textStrong);
                g.setFont (torq::FontOptions (12.0f, torq::Font::bold));
                g.drawText (pat->name, bar.getX() + 26, bar.getY(), 190, bar.getHeight(), torq::Justification::centredLeft, true);

                const torq::String meta = torq::String (pat->bars) + (pat->bars == 1 ? " bar  |  " : " bars  |  ")
                                        + torq::String (item.count) + (item.count == 1 ? " active track" : " active tracks");
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (11.0f));
                g.drawText (meta, bar.getX() + 220, bar.getY(), torq::jmax (80, bar.getWidth() - 240), bar.getHeight(), torq::Justification::centredLeft, true);
                continue;
            }

            if (item.kind == Item::Kind::unusedFold)
            {
                const auto bar = torq::Rectangle<int> (16, item.y, getWidth() - 28, item.h);
                g.setColour (Theme::inset.withAlpha (0.75f));
                g.fillRoundedRectangle (bar.toFloat(), 4.0f);
                g.setColour (Theme::line.withAlpha (0.75f));
                g.drawRoundedRectangle (bar.toFloat().reduced (0.5f), 4.0f, 1.0f);

                const auto tri = torq::Rectangle<float> ((float) bar.getX() + 8.0f, (float) bar.getCentreY() - 3.5f, 7.0f, 7.0f);
                torq::Path p;
                if (item.expanded)
                    p.addTriangle (tri.getTopLeft(), tri.getTopRight(), { tri.getCentreX(), tri.getBottom() });
                else
                    p.addTriangle (tri.getTopLeft(), tri.getBottomLeft(), { tri.getRight(), tri.getCentreY() });
                g.setColour (Theme::dimText);
                g.fillPath (p);

                g.setFont (torq::FontOptions (11.0f));
                const torq::String lbl = (item.expanded ? "Hide unused tracks (" : "Unused tracks (")
                                       + torq::String (item.count) + ") - click to " + (item.expanded ? "collapse" : "expand & add steps");
                g.drawText (lbl, bar.getX() + 22, bar.getY(), bar.getWidth() - 30, bar.getHeight(), torq::Justification::centredLeft, true);
                continue;
            }

            // Channel row
            const auto trackId = item.trackId;
            const auto* track = state->findTrack (trackId);
            if (track == nullptr)
                continue;

            const auto* pat = state->findPattern (item.patternId);
            const int totalSteps = pat != nullptr ? pat->totalSteps() : 16;
            const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
            const auto chMuted = ch != nullptr && ch->muted;
            const auto trackCol = track->colour >= 0 && track->colour < (int) TrackColours::palette.size()
                                    ? torq::Colour (TrackColours::palette[(size_t) track->colour].argb)
                                    : torq::Colour (TrackColours::palette[trackId % TrackColours::palette.size()].argb);
            const int y = item.y;
            const bool isDropTarget = (item.patternId == dropPatternId && trackId == dropTrackId);
            const bool isSelected = (trackId != 0 && trackId == owner.selectedTrackId
                                     && (item.patternId == owner.activePatternId || owner.activePatternId == 0));

            const auto rowRect = torq::Rectangle<int> (6, y, getWidth() - 12, rowHeight);
            auto rowFill = item.unused ? Theme::surface.withAlpha (0.62f) : Theme::surface;
            if (isSelected)
                rowFill = rowFill.interpolatedWith (Theme::accent, 0.14f);
            g.setColour (rowFill);
            g.fillRoundedRectangle (rowRect.toFloat(), 5.0f);
            g.setColour (isDropTarget ? Theme::brandOrange() : (isSelected ? Theme::accent : Theme::line));
            g.drawRoundedRectangle (rowRect.toFloat().reduced (0.5f), 5.0f, (isDropTarget || isSelected) ? 1.8f : 1.0f);

            // Track colour bar on left
            g.setColour ((chMuted || item.unused) ? trackCol.withAlpha (0.35f) : trackCol);
            g.fillRoundedRectangle ((float) rowRect.getX() + 1.0f, (float) rowRect.getY() + 3.0f, 4.0f, (float) rowRect.getHeight() - 6.0f, 2.0f);

            // Mute LED
            const auto led = muteLedRect (y);
            g.setColour (chMuted ? Theme::inset : (item.unused ? torq::Colour (0xff38d96c).withAlpha (0.45f) : torq::Colour (0xff38d96c)));
            g.fillEllipse (led.toFloat());
            g.setColour (Theme::lineStrong);
            g.drawEllipse (led.toFloat(), 1.0f);

            // Inline Channel Pan & Volume mini knobs (FL Channel Rack style)
            const float panNorm = torq::jlimit (0.0f, 1.0f, (track->pan + 1.0f) * 0.5f);
            const float volNorm = torq::jlimit (0.0f, 1.0f, (track->gainDb + 48.0f) / 60.0f);
            drawMiniKnob (g, panKnobRect (y), panNorm, true, Theme::accent, "P");
            drawMiniKnob (g, volKnobRect (y), volNorm, false, Theme::brandOrange(), "V");

            // Track name + instrument label
            const auto nameRect = nameButtonRect (y);
            g.setColour ((chMuted || item.unused) ? Theme::dimText : Theme::textStrong);
            g.setFont (torq::FontOptions (12.5f, torq::Font::bold));
            g.drawText (track->name, nameRect.withHeight (20).translated (0, 2), torq::Justification::centredLeft, true);

            torq::String instName = "No instrument";
            if (auto* inst = owner.engine.getTrackEffects().getInstrument (trackId))
                instName = inst->getName();

            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.5f));
            g.drawText (instName, nameRect.withTrimmedTop (19), torq::Justification::centredLeft, true);

            // FX + Steps/Mini toggle + Roll / Drums + Graph (Vel/Pitch/Pan) + Clear mini buttons
            const auto& trackFx = owner.engine.getTrackEffects();
            const int instOffset = trackFx.getInstrument (trackId) != nullptr ? 1 : 0;
            const int fxCount = torq::jmax (0, trackFx.getNumSlots (trackId) - instOffset);
            bool anyFxOn = false;
            for (int fi = 0; fi < fxCount; ++fi)
                anyFxOn = anyFxOn || ! trackFx.isBypassed (trackId, fi + instOffset);
            const bool rowHovered = (hoverPatternId == item.patternId && hoverTrackId == trackId);
            drawMiniButton (g, fxButtonRect (y), fxCount > 0 ? ("FX " + torq::String (fxCount)) : torq::String ("FX"), anyFxOn, Theme::accent,
                            rowHovered && hoverKind == HoverKind::fxButton);

            const auto grid = stepGridRect (y);
            const auto showMini = shouldShowMiniRoll (item.patternId, trackId, ch, pat, map, track->drumGrid);
            drawMiniButton (g, padsButtonRect (y), showMini ? "Mini" : "Steps", ! showMini, Theme::brandOrange(),
                            rowHovered && hoverKind == HoverKind::padsButton);
            drawMiniButton (g, prButtonRect (y), track->drumGrid ? "Drums" : "Roll", false, Theme::accent,
                            rowHovered && hoverKind == HoverKind::rollButton);
            drawMiniButton (g, velButtonRect (y), "Graph", item.expanded, Theme::brandOrange(),
                            rowHovered && hoverKind == HoverKind::graphButton);
            drawMiniButton (g, clearButtonRect (y), "x", false, Theme::dimText,
                            rowHovered && hoverKind == HoverKind::clearButton);

            // Step pads or Melodic Piano Roll preview
            const bool showPlayhead = (item.patternId == owner.activePatternId);

            if (showMini && pat != nullptr && ch != nullptr)
            {
                const bool miniHovered = rowHovered && hoverKind == HoverKind::miniRoll;
                g.setColour (miniHovered ? Theme::inset.brighter (0.08f) : Theme::inset);
                g.fillRoundedRectangle (grid.toFloat(), 4.0f);
                g.setColour (miniHovered ? Theme::accent : Theme::line);
                g.drawRoundedRectangle (grid.toFloat(), 4.0f, miniHovered ? 1.4f : 1.0f);

                const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (map));
                int minP = 127, maxP = 0;
                for (auto& n : ch->notes)
                {
                    minP = torq::jmin (minP, n.pitch);
                    maxP = torq::jmax (maxP, n.pitch);
                }
                const int span = torq::jmax (12, maxP - minP + 2);

                for (int s = 4; s < totalSteps; s += 4)
                {
                    const float gx = grid.getX() + (float) grid.getWidth() * ((float) s / (float) totalSteps);
                    if (gx < (float) visLeft)
                        continue;
                    if (gx > (float) visRight)
                        break;
                    g.setColour (Theme::line.withAlpha (0.55f));
                    g.drawVerticalLine ((int) gx, (float) grid.getY() + 2.0f, (float) grid.getBottom() - 2.0f);
                }

                if (showPlayhead && playheadStep >= 0 && playheadStep < totalSteps)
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
                    if (nx + nw < (float) visLeft || nx > (float) visRight)
                        continue;
                    const float normY = 1.0f - (float) (n.pitch - minP) / (float) span;
                    const float ny = grid.getY() + 4.0f + normY * ((float) grid.getHeight() - 10.0f);
                    g.fillRoundedRectangle (nx, ny, nw, 4.0f, 1.5f);
                }

                if (miniHovered && grid.getWidth() >= 140)
                {
                    g.setColour (Theme::textStrong.withAlpha (0.85f));
                    g.setFont (torq::FontOptions (10.0f, torq::Font::bold));
                    g.drawText ("Click to edit in Piano Roll", grid.reduced (6, 2), torq::Justification::bottomRight, true);
                }
            }
            else
            {
                for (int s = 0; s < totalSteps; ++s)
                {
                    const auto pad = stepPadRect (y, s, totalSteps);
                    if (pad.getRight() < visLeft)
                        continue;
                    if (pad.getX() > visRight)
                        break;
                    const auto vel = pat != nullptr ? stepVelocityAt (ch, *pat, map, s) : std::nullopt;
                    const auto pOpt = vel.has_value() && pat != nullptr ? stepPitchAt (ch, *pat, map, s) : std::nullopt;
                    const bool active = vel.has_value();
                    const bool altGroup = ((s / 4) & 1) == 1;
                    const bool isNow = showPlayhead && s == playheadStep;
                    const bool isHovered = (rowHovered && hoverKind == HoverKind::stepPad && hoverStep == s);

                    torq::Colour fill;
                    if (active)
                    {
                        const float v = torq::jlimit (0.35f, 1.0f, *vel);
                        fill = chMuted ? trackCol.withAlpha (0.28f) : trackCol.withMultipliedBrightness (0.55f + 0.55f * v);
                        if (isHovered)
                            fill = fill.brighter (0.18f);
                    }
                    else
                    {
                        fill = altGroup ? Theme::inset.interpolatedWith (Theme::brandOrange(), 0.08f)
                                        : Theme::inset.brighter (0.04f);
                        if (isHovered)
                            fill = fill.interpolatedWith (trackCol, 0.25f);
                    }

                    g.setColour (fill);
                    g.fillRoundedRectangle (pad.toFloat(), 3.5f);

                    if (isNow)
                    {
                        g.setColour (Theme::brandOrange());
                        g.drawRoundedRectangle (pad.toFloat().reduced (0.5f), 3.5f, 2.0f);
                    }
                    else if (isHovered)
                    {
                        g.setColour (active ? torq::Colours::white.withAlpha (0.85f) : trackCol.withAlpha (0.75f));
                        g.drawRoundedRectangle (pad.toFloat().reduced (0.5f), 3.5f, 1.4f);
                    }
                    else
                    {
                        g.setColour (active ? trackCol.brighter (0.3f) : Theme::line);
                        g.drawRoundedRectangle (pad.toFloat().reduced (0.5f), 3.5f, 1.0f);
                    }

                    // Show note pitch right on active pads (or subtle beat marker on hovered empty pads)
                    if (active && pOpt.has_value() && pad.getWidth() >= 22)
                    {
                        const float luma = 0.299f * (float) fill.getRed() + 0.587f * (float) fill.getGreen() + 0.114f * (float) fill.getBlue();
                        const auto ink = luma > 148.0f
                            ? torq::Colour (0xff14161a)
                            : torq::Colours::white.withAlpha (chMuted ? 0.55f : 0.94f);
                        g.setColour (ink);
                        g.setFont (torq::FontOptions (pad.getWidth() >= 30 ? 10.0f : 8.5f, torq::Font::bold));
                        g.drawText (midiNoteLabel (*pOpt), pad.reduced (1, 0), torq::Justification::centred, false);
                    }
                    else if (! active && isHovered && pad.getWidth() >= 18)
                    {
                        g.setColour (Theme::textStrong.withAlpha (0.65f));
                        g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
                        g.drawText ("+", pad, torq::Justification::centred, false);
                    }
                    else if (! active && (s % 4) == 0 && pad.getWidth() >= 22)
                    {
                        g.setColour (Theme::dimText.withAlpha (0.28f));
                        g.setFont (torq::FontOptions (8.5f));
                        g.drawText (torq::String (s + 1), pad.reduced (2, 1), torq::Justification::topLeft, false);
                    }
                }
            }

            if (isDropTarget)
            {
                g.setColour (Theme::brandOrange().withAlpha (0.16f));
                g.fillRoundedRectangle (grid.toFloat(), 4.0f);
                g.setColour (torq::Colours::white);
                g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
                g.drawText ("Drop sequence onto " + track->name, grid, torq::Justification::centred);
            }

            // Expandable per-step Graph drawer (Velocity / Pitch / Pan)
            if (item.expanded)
            {
                const int dy = y + rowHeight + 4;
                const auto drawer = torq::Rectangle<int> (grid.getX(), dy - 2, grid.getWidth(), velDrawerHeight - 2);
                g.setColour (Theme::inset);
                g.fillRoundedRectangle (drawer.toFloat(), 4.0f);
                g.setColour (Theme::line);
                g.drawRoundedRectangle (drawer.toFloat(), 4.0f, 1.0f);

                const auto mode = graphModeFor (item.patternId, trackId);
                drawMiniButton (g, graphTabRect (dy, 0), "Vel", mode == GraphMode::velocity, Theme::brandOrange(),
                                rowHovered && hoverKind == HoverKind::graphTab0);
                drawMiniButton (g, graphTabRect (dy, 1), "Pitch", mode == GraphMode::pitch, Theme::accent,
                                rowHovered && hoverKind == HoverKind::graphTab1);
                drawMiniButton (g, graphTabRect (dy, 2), "Pan", mode == GraphMode::pan, torq::Colour (0xff38d96c),
                                rowHovered && hoverKind == HoverKind::graphTab2);

                // Subtle axis scale guide right next to the drawer tabs
                {
                    g.setColour (Theme::dimText.withAlpha (0.78f));
                    g.setFont (torq::FontOptions (9.0f));
                    const torq::String guide = mode == GraphMode::velocity ? "100% / 50% / 0%"
                                             : mode == GraphMode::pitch    ? "+12 / " + midiNoteLabel (owner.defaultPitchForTrack (*track)) + " / -12"
                                                                           : "Right / Center / Left";
                    g.drawText (guide, 16, dy + 40, headerWidth - 26, 14, torq::Justification::centredLeft, true);
                }

                const int rootPitch = owner.defaultPitchForTrack (*track);
                const int midY = drawer.getCentreY();
                if (mode != GraphMode::velocity)
                {
                    g.setColour (Theme::line.withAlpha (0.7f));
                    g.drawHorizontalLine (midY, (float) drawer.getX() + 2.0f, (float) drawer.getRight() - 2.0f);
                }

                for (int s = 0; s < totalSteps; ++s)
                {
                    const auto barCol = stepPadRect (dy, s, totalSteps).withY (drawer.getY() + 4).withHeight (drawer.getHeight() - 8);
                    if (barCol.getRight() < visLeft)
                        continue;
                    if (barCol.getX() > visRight)
                        break;
                    const auto vel = pat != nullptr ? stepVelocityAt (ch, *pat, map, s) : std::nullopt;

                    if (mode == GraphMode::velocity)
                    {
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
                    else if (mode == GraphMode::pitch)
                    {
                        const auto pOpt = pat != nullptr ? stepPitchAt (ch, *pat, map, s) : std::nullopt;
                        if (pOpt.has_value())
                        {
                            const int semi = torq::jlimit (-12, 12, *pOpt - rootPitch);
                            const float frac = (float) semi / 12.0f;
                            const int halfH = barCol.getHeight() / 2;
                            const int bh = torq::jmax (3, (int) std::round (std::abs (frac) * (float) halfH));
                            const int by = frac >= 0.0f ? (midY - bh) : midY;
                            g.setColour (Theme::accent.withAlpha (0.85f));
                            g.fillRoundedRectangle ((float) barCol.getX(), (float) by, (float) barCol.getWidth(), (float) bh, 2.0f);
                            if (barCol.getWidth() >= 18)
                            {
                                g.setColour (Theme::textStrong);
                                g.setFont (torq::FontOptions (8.5f, torq::Font::bold));
                                g.drawText (midiNoteLabel (*pOpt), barCol.withHeight (12).withY (drawer.getY() + 2), torq::Justification::centred, false);
                            }
                        }
                        else
                        {
                            g.setColour (Theme::line.withAlpha (0.35f));
                            g.fillRect (barCol.getX(), midY - 1, barCol.getWidth(), 2);
                        }
                    }
                    else // GraphMode::pan
                    {
                        const auto panOpt = pat != nullptr ? stepPanAt (ch, *pat, map, s) : std::nullopt;
                        if (vel.has_value() || panOpt.has_value())
                        {
                            const float panNorm = panOpt.value_or (0.5f);
                            const float bipolar = torq::jlimit (-1.0f, 1.0f, (panNorm - 0.5f) * 2.0f);
                            const int halfH = barCol.getHeight() / 2;
                            const int bh = torq::jmax (3, (int) std::round (std::abs (bipolar) * (float) halfH));
                            const int by = bipolar >= 0.0f ? (midY - bh) : midY;
                            g.setColour (torq::Colour (0xff38d96c).withAlpha (0.85f));
                            g.fillRoundedRectangle ((float) barCol.getX(), (float) by, (float) barCol.getWidth(), (float) bh, 2.0f);
                        }
                        else
                        {
                            g.setColour (Theme::line.withAlpha (0.35f));
                            g.fillRect (barCol.getX(), midY - 1, barCol.getWidth(), 2);
                        }
                    }
                }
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

        for (const auto& item : items)
        {
            if (item.kind == Item::Kind::patternFold)
            {
                const auto bar = torq::Rectangle<int> (6, item.y, getWidth() - 12, item.h);
                if (bar.contains (pos))
                {
                    owner.setActivePattern (item.patternId);
                    setPatternCollapsed (item.patternId, ! isPatternCollapsed (item.patternId));
                    return;
                }
                continue;
            }

            if (item.kind == Item::Kind::unusedFold)
            {
                const auto bar = torq::Rectangle<int> (16, item.y, getWidth() - 28, item.h);
                if (bar.contains (pos))
                {
                    setUnusedExpanded (item.patternId, ! isUnusedExpanded (item.patternId));
                    return;
                }
                continue;
            }

            const auto patId = item.patternId;
            const auto trackId = item.trackId;
            const auto* track = state->findTrack (trackId);
            if (track == nullptr)
                continue;

            const auto* pat = state->findPattern (patId);
            const int totalSteps = pat != nullptr ? pat->totalSteps() : 16;
            const int y = item.y;
            const auto rowRect = torq::Rectangle<int> (6, y, getWidth() - 12, rowHeight);

            if (rowRect.contains (pos))
            {
                if (patId != 0 && patId != owner.activePatternId)
                    owner.setActivePattern (patId);
                owner.setSelectedChannel (trackId);

                if (muteLedRect (y).expanded (4).contains (pos))
                {
                    owner.ensureActivePatternExists();
                    const auto usePatId = patId != 0 ? patId : owner.activePatternId;
                    if (e.mods.isAltDown())
                    {
                        editSession (owner.engine, "Solo Pattern Channel", [&] (SessionState& s)
                        {
                            return SessionEdits::soloPatternChannel (s, usePatId, trackId);
                        });
                        return;
                    }
                    const auto sNow = owner.engine.session.getState();
                    const auto* pNow = sNow->findPattern (usePatId);
                    const auto* ch = pNow != nullptr ? pNow->findChannel (trackId) : nullptr;
                    const bool nextMuted = !(ch != nullptr && ch->muted);
                    editSession (owner.engine, "Mute Pattern Channel", [&] (SessionState& s)
                    {
                        return SessionEdits::setPatternChannelMute (s, usePatId, trackId, nextMuted);
                    });
                    return;
                }

                if (panKnobRect (y).contains (pos))
                {
                    dragMode = DragMode::channelPan;
                    dragPatternId = patId != 0 ? patId : owner.activePatternId;
                    dragTrackId = trackId;
                    dragStartY = pos.y;
                    dragStartValue = track->pan;
                    return;
                }

                if (volKnobRect (y).contains (pos))
                {
                    dragMode = DragMode::channelVol;
                    dragPatternId = patId != 0 ? patId : owner.activePatternId;
                    dragTrackId = trackId;
                    dragStartY = pos.y;
                    dragStartValue = track->gainDb;
                    return;
                }

                if (fxButtonRect (y).contains (pos))
                {
                    if (owner.onOpenTrackEffects != nullptr)
                        owner.onOpenTrackEffects (trackId, *this);
                    return;
                }

                if (padsButtonRect (y).contains (pos))
                {
                    const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                    const bool currentlyMini = shouldShowMiniRoll (patId, trackId, ch, pat, state->tempoMap(), track->drumGrid);
                    setChannelViewMode (patId, trackId, currentlyMini ? ChannelViewMode::forcePads : ChannelViewMode::forceMini);
                    return;
                }

                if (prButtonRect (y).contains (pos))
                {
                    owner.ensureActivePatternExists();
                    if (patId != 0)
                        owner.setActivePattern (patId);
                    owner.openPianoRoll (trackId);
                    return;
                }

                if (velButtonRect (y).contains (pos))
                {
                    const auto velKey = std::pair<torq::uint32, torq::uint32> { patId, trackId };
                    if (expandedVelocity.count (velKey) > 0)
                        expandedVelocity.erase (velKey);
                    else
                        expandedVelocity.insert (velKey);

                    rebuildLayout();
                    return;
                }

                if (clearButtonRect (y).contains (pos))
                {
                    const auto usePatId = patId != 0 ? patId : owner.activePatternId;
                    if (usePatId != 0)
                    {
                        editSession (owner.engine, "Clear Pattern Channel", [&] (SessionState& s)
                        {
                            return SessionEdits::clearPatternChannel (s, usePatId, trackId);
                        });
                    }
                    return;
                }

                if (nameButtonRect (y).contains (pos))
                {
                    const auto usePatId = patId != 0 ? patId : owner.activePatternId;
                    if (e.mods.isPopupMenu())
                    {
                        const auto* chNow = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                        const bool hasContent = chNow != nullptr && (! chNow->notes.empty() || ! chNow->lanes.empty());
                        torq::PopupMenu menu;
                        menu.addItem (1, "Open Piano Roll");
                        menu.addItem (2, "Open Instrument Editor");
                        menu.addItem (16, "Channel Effects (FX)...", owner.onOpenTrackEffects != nullptr);
                        menu.addItem (15, "Save Channel to Pattern Library...", hasContent && owner.onSaveChannelToLibrary != nullptr);
                        menu.addSeparator();
                        menu.addItem (17, "Toggle Step Pads / Mini-Roll");
                        menu.addItem (10, "Solo Channel (Option+Click LED)", usePatId != 0);
                        menu.addSeparator();
                        menu.addItem (11, "Copy Channel", hasContent);
                        menu.addItem (12, "Paste Channel", owner.copiedChannel.has_value());
                        menu.addItem (13, "Shift Left (1 Step)", hasContent);
                        menu.addItem (14, "Shift Right (1 Step)", hasContent);
                        {
                            torq::PopupMenu transMenu;
                            transMenu.addItem (21, "+1 Semitone", hasContent);
                            transMenu.addItem (22, "-1 Semitone", hasContent);
                            transMenu.addItem (23, "+1 Octave (+12)", hasContent);
                            transMenu.addItem (24, "-1 Octave (-12)", hasContent);
                            menu.addSubMenu ("Transpose Channel", transMenu, hasContent);
                        }
                        menu.addSeparator();
                        menu.addItem (3, "Fill Each 2 Steps");
                        menu.addItem (4, "Fill Each 4 Steps");
                        menu.addItem (5, "Fill Each 8 Steps");
                        menu.addSeparator();
                        menu.addItem (6, "Clear Channel", hasContent);
                        menu.showMenuAsync (torq::PopupMenu::Options(), [this, trackId, usePatId] (int id)
                        {
                            if (usePatId != 0)
                                owner.setActivePattern (usePatId);
                            if (id == 1) { owner.ensureActivePatternExists(); owner.openPianoRoll (trackId); }
                            else if (id == 2 && owner.onOpenTrackInstrument != nullptr) owner.onOpenTrackInstrument (trackId);
                            else if (id == 16 && owner.onOpenTrackEffects != nullptr) owner.onOpenTrackEffects (trackId, *this);
                            else if (id == 17)
                            {
                                const auto sNow = owner.engine.session.getState();
                                const auto* pNow = sNow != nullptr ? sNow->findPattern (usePatId) : nullptr;
                                const auto* cNow = pNow != nullptr ? pNow->findChannel (trackId) : nullptr;
                                const auto* tNow = sNow != nullptr ? sNow->findTrack (trackId) : nullptr;
                                const bool curMini = shouldShowMiniRoll (usePatId, trackId, cNow, pNow, sNow->tempoMap(), tNow != nullptr && tNow->drumGrid);
                                setChannelViewMode (usePatId, trackId, curMini ? ChannelViewMode::forcePads : ChannelViewMode::forceMini);
                            }
                            else if (id == 10 && owner.activePatternId != 0)
                            {
                                editSession (owner.engine, "Solo Pattern Channel", [this, trackId] (SessionState& s)
                                {
                                    return SessionEdits::soloPatternChannel (s, owner.activePatternId, trackId);
                                });
                            }
                            else if (id == 11 && owner.activePatternId != 0)
                            {
                                const auto sNow = owner.engine.session.getState();
                                if (const auto* pNow = sNow->findPattern (owner.activePatternId))
                                    if (const auto* cNow = pNow->findChannel (trackId))
                                        owner.copiedChannel = *cNow;
                            }
                            else if (id == 12 && owner.copiedChannel.has_value())
                            {
                                owner.ensureActivePatternExists();
                                const auto copied = *owner.copiedChannel;
                                editSession (owner.engine, "Paste Pattern Channel", [this, trackId, copied] (SessionState& s)
                                {
                                    return SessionEdits::setPatternChannelNotes (s, owner.activePatternId, trackId, copied.notes, copied.lanes);
                                });
                            }
                            else if ((id == 13 || id == 14) && owner.activePatternId != 0)
                            {
                                const int delta = id == 13 ? -1 : 1;
                                editSession (owner.engine, delta < 0 ? "Shift Channel Left" : "Shift Channel Right", [this, trackId, delta] (SessionState& s)
                                {
                                    return SessionEdits::shiftPatternChannelSteps (s, owner.activePatternId, trackId, delta);
                                });
                            }
                            else if (id == 3) owner.fillSteps (trackId, 2);
                            else if (id == 4) owner.fillSteps (trackId, 4);
                            else if (id == 5) owner.fillSteps (trackId, 8);
                            else if (id >= 21 && id <= 24 && owner.activePatternId != 0)
                            {
                                const int semi = (id == 21) ? 1 : (id == 22) ? -1 : (id == 23) ? 12 : -12;
                                editSession (owner.engine, "Transpose Pattern Channel", [this, trackId, semi] (SessionState& s)
                                {
                                    return SessionEdits::transposePatternChannel (s, owner.activePatternId, trackId, semi);
                                });
                            }
                            else if (id == 15 && owner.activePatternId != 0 && owner.onSaveChannelToLibrary != nullptr)
                                owner.onSaveChannelToLibrary (owner.activePatternId, trackId);
                            else if (id == 6 && owner.activePatternId != 0)
                                editSession (owner.engine, "Clear Pattern Channel", [this, trackId] (SessionState& s)
                                {
                                    return SessionEdits::clearPatternChannel (s, owner.activePatternId, trackId);
                                });
                        });
                    }
                    return;
                }

                const auto grid = stepGridRect (y);
                if (grid.contains (pos))
                {
                    const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                    const auto defaultPitch = owner.defaultPitchForTrack (*track);
                    const auto showMini = shouldShowMiniRoll (patId, trackId, ch, pat, state->tempoMap(), track->drumGrid);

                    if (showMini && ! e.mods.isPopupMenu())
                    {
                        if (patId != 0)
                            owner.setActivePattern (patId);
                        owner.openPianoRoll (trackId);
                        return;
                    }

                    const int step = stepAtX (pos.x, totalSteps);
                    if (step >= 0)
                    {
                        owner.ensureActivePatternExists();
                        const auto usePatId = patId != 0 ? patId : owner.activePatternId;
                        const auto sNow = owner.engine.session.getState();
                        const auto* pNow = sNow->findPattern (usePatId);
                        const auto* chNow = pNow != nullptr ? pNow->findChannel (trackId) : nullptr;
                        const bool currentlyOn = pNow != nullptr && stepVelocityAt (chNow, *pNow, sNow->tempoMap(), step).has_value();
                        const bool paintOn = e.mods.isRightButtonDown() ? false : ! currentlyOn;

                        dragMode = DragMode::steps;
                        dragPatternId = usePatId;
                        dragTrackId = trackId;
                        dragPaintOn = paintOn;
                        dragLastStep = step;

                        editSession (owner.engine, paintOn ? "Add Pattern Step" : "Remove Pattern Step", [&] (SessionState& s)
                        {
                            return SessionEdits::setPatternStep (s, usePatId, trackId, step, paintOn, defaultPitch, 0.85f);
                        });

                        if (paintOn)
                            owner.auditionStepNote (trackId, defaultPitch, 0.85f);
                    }
                    return;
                }
            }

            if (item.expanded)
            {
                const int dy = y + rowHeight + 4;
                if (graphTabRect (dy, 0).contains (pos)) { setGraphMode (patId, trackId, GraphMode::velocity); return; }
                if (graphTabRect (dy, 1).contains (pos)) { setGraphMode (patId, trackId, GraphMode::pitch); return; }
                if (graphTabRect (dy, 2).contains (pos)) { setGraphMode (patId, trackId, GraphMode::pan); return; }

                const auto grid = stepGridRect (dy);
                const auto drawer = torq::Rectangle<int> (grid.getX(), dy - 2, grid.getWidth(), velDrawerHeight - 2);

                if (drawer.contains (pos))
                {
                    dragMode = DragMode::velocity;
                    dragPatternId = patId != 0 ? patId : owner.activePatternId;
                    dragTrackId = trackId;
                    dragDrawerRect = drawer;
                    dragGraphMode = graphModeFor (patId, trackId);
                    dragLastStep = -1;
                    applyGraphDrag (pos, totalSteps);
                    return;
                }
            }
        }

        // Clicking empty rack background clears the highlighted channel.
        owner.setSelectedChannel (0);
    }

    void mouseDoubleClick (const torq::MouseEvent& e) override
    {
        const auto pos = e.getPosition();

        for (const auto& item : items)
        {
            if (item.kind == Item::Kind::patternFold)
            {
                const auto bar = torq::Rectangle<int> (6, item.y, getWidth() - 12, item.h);
                if (bar.contains (pos))
                {
                    owner.askToRenamePattern (item.patternId);
                    return;
                }
                continue;
            }

            if (item.kind != Item::Kind::channelRow)
                continue;

            if (panKnobRect (item.y).contains (pos))
            {
                auto next = *owner.engine.session.getState();
                for (auto& tr : next.tracks)
                    if (tr.id == item.trackId && ! torq::exactlyEqual (tr.pan, 0.0f))
                    {
                        tr.pan = 0.0f;
                        owner.engine.session.apply (std::move (next), "Reset Channel Pan");
                        break;
                    }
                return;
            }

            if (volKnobRect (item.y).contains (pos))
            {
                auto next = *owner.engine.session.getState();
                for (auto& tr : next.tracks)
                    if (tr.id == item.trackId && ! torq::exactlyEqual (tr.gainDb, 0.0f))
                    {
                        tr.gainDb = 0.0f;
                        owner.engine.session.apply (std::move (next), "Reset Channel Volume");
                        break;
                    }
                return;
            }

            if (nameButtonRect (item.y).contains (pos))
            {
                if (item.patternId != 0 && item.patternId != owner.activePatternId)
                    owner.setActivePattern (item.patternId);
                owner.setSelectedChannel (item.trackId);
                if (owner.onOpenTrackInstrument != nullptr)
                    owner.onOpenTrackInstrument (item.trackId);
                return;
            }
        }
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (dragMode == DragMode::none)
            return;

        if (dragMode == DragMode::channelPan || dragMode == DragMode::channelVol)
        {
            const float deltaY = (float) (dragStartY - e.y);
            auto next = *owner.engine.session.getState();
            for (auto& tr : next.tracks)
            {
                if (tr.id != dragTrackId)
                    continue;
                if (dragMode == DragMode::channelPan)
                {
                    const float newPan = torq::jlimit (-1.0f, 1.0f, dragStartValue + deltaY / 80.0f);
                    if (! torq::exactlyEqual (tr.pan, newPan))
                    {
                        tr.pan = newPan;
                        owner.engine.session.apply (std::move (next), "Channel Pan", true);
                    }
                }
                else
                {
                    const float newDb = torq::jlimit (-48.0f, 12.0f, dragStartValue + deltaY * 0.4f);
                    if (! torq::exactlyEqual (tr.gainDb, newDb))
                    {
                        tr.gainDb = newDb;
                        owner.engine.session.apply (std::move (next), "Channel Volume", true);
                    }
                }
                break;
            }
            return;
        }

        if (dragPatternId == 0)
            return;

        const auto state = owner.engine.session.getState();

        if (state == nullptr)
            return;

        const auto* pat = state->findPattern (dragPatternId);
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
                    return SessionEdits::setPatternStep (s, dragPatternId, dragTrackId, step, dragPaintOn, pitch, 0.85f);
                });
            }
        }
        else if (dragMode == DragMode::velocity)
        {
            applyGraphDrag (e.getPosition(), totalSteps);
        }
    }

    void mouseUp (const torq::MouseEvent&) override
    {
        dragMode = DragMode::none;
        dragLastStep = -1;
    }

    void mouseMove (const torq::MouseEvent& e) override
    {
        updateHoverAt (e.getPosition());
    }

    void mouseExit (const torq::MouseEvent&) override
    {
        if (hoverKind != HoverKind::none || hoverPatternId != 0 || hoverTrackId != 0 || hoverStep != -1)
        {
            hoverKind = HoverKind::none;
            hoverPatternId = 0;
            hoverTrackId = 0;
            hoverStep = -1;
            setTooltip ({});
            repaint();
        }
        setMouseCursor (torq::MouseCursor::NormalCursor);
    }

    void mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& w) override
    {
        if (w.isInertial)
            return;

        const auto pos = e.getPosition();
        const auto state = owner.engine.session.getState();
        if (state == nullptr)
        {
            torq::Component::mouseWheelMove (e, w);
            return;
        }

        const float rawDelta = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : w.deltaX;
        const float dirDelta = w.isReversed ? -rawDelta : rawDelta;
        if (std::abs (dirDelta) < 1.0e-5f)
            return;

        for (const auto& item : items)
        {
            if (item.kind != Item::Kind::channelRow)
                continue;

            const int y = item.y;
            const auto trackId = item.trackId;
            const auto patId = item.patternId != 0 ? item.patternId : owner.activePatternId;
            const auto* track = state->findTrack (trackId);
            if (track == nullptr)
                continue;

            // Scroll over Pan mini-knob
            if (panKnobRect (y).expanded (2).contains (pos))
            {
                const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
                const float newPan = torq::jlimit (-1.0f, 1.0f, track->pan + (dirDelta > 0.0f ? step : -step));
                if (! torq::exactlyEqual (track->pan, newPan))
                {
                    editSession (owner.engine, "Channel Pan", [trackId, newPan] (SessionState& s)
                    {
                        for (auto& tr : s.tracks)
                            if (tr.id == trackId) { tr.pan = newPan; return true; }
                        return false;
                    });
                }
                return;
            }

            // Scroll over Volume mini-knob
            if (volKnobRect (y).expanded (2).contains (pos))
            {
                const float step = e.mods.isShiftDown() ? 0.1f : 1.0f;
                const float newDb = torq::jlimit (-48.0f, 12.0f, std::round ((track->gainDb + (dirDelta > 0.0f ? step : -step)) * 10.0f) * 0.1f);
                if (! torq::exactlyEqual (track->gainDb, newDb))
                {
                    editSession (owner.engine, "Channel Volume", [trackId, newDb] (SessionState& s)
                    {
                        for (auto& tr : s.tracks)
                            if (tr.id == trackId) { tr.gainDb = newDb; return true; }
                        return false;
                    });
                }
                return;
            }

            // Scroll over an ACTIVE step pad: adjust pitch (default), octave (Alt), or velocity (Shift)
            const auto grid = stepGridRect (y);
            if (grid.contains (pos))
            {
                const auto* pat = state->findPattern (patId);
                const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                const auto map = state->tempoMap();
                const bool showMini = shouldShowMiniRoll (patId, trackId, ch, pat, map, track->drumGrid);
                if (! showMini && pat != nullptr)
                {
                    const int step = stepAtX (pos.x, pat->totalSteps());
                    if (step >= 0)
                    {
                        const auto velOpt = stepVelocityAt (ch, *pat, map, step);
                        const auto pitchOpt = stepPitchAt (ch, *pat, map, step);
                        if (velOpt.has_value() && pitchOpt.has_value())
                        {
                            // Accumulate gentle trackpad deltas so 1 tick = 1 semitone cleanly
                            const float unit = w.isSmooth ? (dirDelta * 8.0f) : (dirDelta > 0.0f ? 1.0f : -1.0f);
                            wheelAccum += unit;
                            const int ticks = (int) std::trunc (wheelAccum);
                            if (ticks == 0)
                                return;
                            wheelAccum -= (float) ticks;

                            if (e.mods.isShiftDown())
                            {
                                const float newVel = torq::jlimit (0.05f, 1.0f, *velOpt + (float) ticks * 0.05f);
                                editSession (owner.engine, "Set Step Velocity", [patId, trackId, step, newVel] (SessionState& s)
                                {
                                    return SessionEdits::setPatternStepVelocity (s, patId, trackId, step, newVel);
                                });
                            }
                            else
                            {
                                const int deltaSemi = e.mods.isAltDown() ? (ticks * 12) : ticks;
                                const int newPitch = torq::jlimit (0, 127, *pitchOpt + deltaSemi);
                                // Keep channel pinned in Step Pads while sculpting step pitches directly!
                                setChannelViewMode (patId, trackId, ChannelViewMode::forcePads);
                                bool changed = false;
                                editSession (owner.engine, "Set Step Pitch", [patId, trackId, step, newPitch, &changed] (SessionState& s)
                                {
                                    changed = SessionEdits::setPatternStepPitch (s, patId, trackId, step, newPitch);
                                    return changed;
                                });
                                if (changed)
                                    owner.auditionStepNote (trackId, newPitch, *velOpt);
                            }
                            updateHoverAt (pos);
                            return;
                        }
                    }
                }
            }
        }

        // Scroll anywhere else bubbles up to rackViewport
        torq::Component::mouseWheelMove (e, w);
    }

private:
    enum class DragMode { none, steps, velocity, channelPan, channelVol };
    enum class GraphMode { velocity, pitch, pan };
    enum class HoverKind { none, muteLed, panKnob, volKnob, nameButton, fxButton, padsButton, rollButton, graphButton, clearButton, stepPad, miniRoll, graphTab0, graphTab1, graphTab2, graphDrawer };

    void updateHoverAt (torq::Point<int> pos)
    {
        HoverKind nextKind = HoverKind::none;
        torq::uint32 nextPat = 0;
        torq::uint32 nextTrack = 0;
        int nextStep = -1;
        torq::String nextTip;
        auto nextCursor = torq::MouseCursor::NormalCursor;

        const auto state = owner.engine.session.getState();
        if (state != nullptr)
        {
            const auto map = state->tempoMap();
            for (const auto& item : items)
            {
                if (item.kind == Item::Kind::patternFold)
                {
                    const auto bar = torq::Rectangle<int> (6, item.y, getWidth() - 12, item.h);
                    if (bar.contains (pos))
                    {
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Click to fold/expand pattern  |  Double-click to rename";
                        break;
                    }
                    continue;
                }
                if (item.kind == Item::Kind::unusedFold)
                {
                    const auto bar = torq::Rectangle<int> (16, item.y, getWidth() - 28, item.h);
                    if (bar.contains (pos))
                    {
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Click to show or hide unused instrument tracks";
                        break;
                    }
                    continue;
                }

                const int y = item.y;
                const auto patId = item.patternId;
                const auto trackId = item.trackId;
                const auto* track = state->findTrack (trackId);
                const auto* pat = state->findPattern (patId);
                if (track == nullptr)
                    continue;

                const auto rowRect = torq::Rectangle<int> (6, y, getWidth() - 12, rowHeight);
                if (rowRect.contains (pos))
                {
                    nextPat = patId;
                    nextTrack = trackId;
                    if (muteLedRect (y).expanded (4).contains (pos))
                    {
                        nextKind = HoverKind::muteLed;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Mute / Unmute channel (Option+Click to solo this channel)";
                    }
                    else if (panKnobRect (y).contains (pos))
                    {
                        nextKind = HoverKind::panKnob;
                        nextCursor = torq::MouseCursor::UpDownResizeCursor;
                        nextTip = "Pan (" + torq::String (torq::roundToInt (track->pan * 100.0f)) + "%) - drag or scroll (double-click to center)";
                    }
                    else if (volKnobRect (y).contains (pos))
                    {
                        nextKind = HoverKind::volKnob;
                        nextCursor = torq::MouseCursor::UpDownResizeCursor;
                        nextTip = "Volume (" + torq::String (track->gainDb, 1) + " dB) - drag or scroll (Shift: 0.1 dB, double-click: 0 dB)";
                    }
                    else if (nameButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::nameButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = track->name + " - click to select, double-click to open instrument, right-click for Save / Fill / Transpose";
                    }
                    else if (fxButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::fxButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Open channel effects (FX) rack";
                    }
                    else if (padsButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::padsButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Toggle between Step Sequencer Pads (Steps) and Mini Piano Roll preview (Mini)";
                    }
                    else if (prButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::rollButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = track->drumGrid ? "Open full Drum Grid editor for this channel" : "Open full Piano Roll editor for this channel";
                    }
                    else if (velButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::graphButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Toggle per-step Velocity, Pitch & Pan graph editor below this channel";
                    }
                    else if (clearButtonRect (y).contains (pos))
                    {
                        nextKind = HoverKind::clearButton;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        nextTip = "Clear all steps and notes on this channel";
                    }
                    else if (stepGridRect (y).contains (pos))
                    {
                        const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
                        const bool showMini = shouldShowMiniRoll (patId, trackId, ch, pat, map, track->drumGrid);
                        if (showMini)
                        {
                            nextKind = HoverKind::miniRoll;
                            nextCursor = torq::MouseCursor::PointingHandCursor;
                            nextTip = "Melodic preview - click to edit notes & pitches in Piano Roll (or click 'Mini' to switch to Step Pads)";
                        }
                        else if (pat != nullptr)
                        {
                            const int totalSteps = pat->totalSteps();
                            const int step = stepAtX (pos.x, totalSteps);
                            if (step >= 0)
                            {
                                nextKind = HoverKind::stepPad;
                                nextStep = step;
                                nextCursor = torq::MouseCursor::PointingHandCursor;
                                const auto velOpt = stepVelocityAt (ch, *pat, map, step);
                                const auto pitchOpt = stepPitchAt (ch, *pat, map, step);
                                if (velOpt.has_value() && pitchOpt.has_value())
                                    nextTip = "Step " + torq::String (step + 1) + " (" + midiNoteLabel (*pitchOpt)
                                            + ", Vel " + torq::String (torq::roundToInt (*velOpt * 100.0f))
                                            + "%) - Scroll: change pitch (Alt: octave, Shift: velocity)  |  Click/Right-click: erase";
                                else
                                    nextTip = "Step " + torq::String (step + 1) + " (empty) - Click or drag to add "
                                            + midiNoteLabel (owner.defaultPitchForTrack (*track));
                            }
                        }
                    }
                    break;
                }

                if (item.expanded)
                {
                    const int dy = y + rowHeight + 4;
                    nextPat = patId;
                    nextTrack = trackId;
                    if (graphTabRect (dy, 0).contains (pos)) { nextKind = HoverKind::graphTab0; nextCursor = torq::MouseCursor::PointingHandCursor; nextTip = "Edit per-step note velocity"; break; }
                    if (graphTabRect (dy, 1).contains (pos)) { nextKind = HoverKind::graphTab1; nextCursor = torq::MouseCursor::PointingHandCursor; nextTip = "Edit per-step note pitch (-12 to +12 semitones)"; break; }
                    if (graphTabRect (dy, 2).contains (pos)) { nextKind = HoverKind::graphTab2; nextCursor = torq::MouseCursor::PointingHandCursor; nextTip = "Edit per-step stereo pan (CC 10)"; break; }
                    const auto grid = stepGridRect (dy);
                    const auto drawer = torq::Rectangle<int> (grid.getX(), dy - 2, grid.getWidth(), velDrawerHeight - 2);
                    if (drawer.contains (pos))
                    {
                        nextKind = HoverKind::graphDrawer;
                        nextCursor = torq::MouseCursor::PointingHandCursor;
                        const auto gm = graphModeFor (patId, trackId);
                        nextTip = gm == GraphMode::velocity ? "Click or drag vertically to draw step velocity"
                                : gm == GraphMode::pitch    ? "Click or drag vertically to set step pitch (adds step if empty)"
                                                            : "Click or drag vertically to set step pan (up = right, down = left)";
                        break;
                    }
                }
            }
        }

        setMouseCursor (nextCursor);
        if (getTooltip() != nextTip)
            setTooltip (nextTip);

        if (nextKind != hoverKind || nextPat != hoverPatternId || nextTrack != hoverTrackId || nextStep != hoverStep)
        {
            hoverKind = nextKind;
            hoverPatternId = nextPat;
            hoverTrackId = nextTrack;
            hoverStep = nextStep;
            repaint();
        }
    }

    GraphMode graphModeFor (torq::uint32 patId, torq::uint32 trackId) const
    {
        if (auto it = graphModes.find ({ patId, trackId }); it != graphModes.end())
            return it->second;
        return GraphMode::velocity;
    }

    void setGraphMode (torq::uint32 patId, torq::uint32 trackId, GraphMode m)
    {
        graphModes[{ patId, trackId }] = m;
        repaint();
    }

    const SessionPattern* currentPattern() const
    {
        const auto s = owner.engine.session.getState();
        return s != nullptr ? s->findPattern (owner.activePatternId) : nullptr;
    }

    torq::Rectangle<int> muteLedRect (int y) const       { return { 14, y + rowHeight / 2 - 5, 10, 10 }; }
    torq::Rectangle<int> panKnobRect (int y) const       { return { 29, y + 6, 22, 22 }; }
    torq::Rectangle<int> volKnobRect (int y) const       { return { 55, y + 6, 22, 22 }; }
    torq::Rectangle<int> nameButtonRect (int y) const    { return { 82, y + 3, 114, rowHeight - 6 }; }
    torq::Rectangle<int> fxButtonRect (int y) const      { return { 198, y + 10, 38, 22 }; }
    torq::Rectangle<int> padsButtonRect (int y) const    { return { 239, y + 10, 36, 22 }; }
    torq::Rectangle<int> prButtonRect (int y) const      { return { 278, y + 10, 40, 22 }; }
    torq::Rectangle<int> velButtonRect (int y) const     { return { 321, y + 10, 36, 22 }; }
    torq::Rectangle<int> clearButtonRect (int y) const   { return { 360, y + 10, 18, 22 }; }
    torq::Rectangle<int> graphTabRect (int dy, int idx) const { return { 16 + idx * 94, dy + 16, 88, 22 }; }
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

    void applyGraphDrag (torq::Point<int> pos, int totalSteps)
    {
        const int step = stepAtX (pos.x, totalSteps);

        if (step < 0 || dragDrawerRect.getHeight() <= 8)
            return;

        const float norm = torq::jlimit (0.0f, 1.0f, 1.0f - (float) (pos.y - (dragDrawerRect.getY() + 4)) / (float) (dragDrawerRect.getHeight() - 8));

        if (dragGraphMode == GraphMode::velocity)
        {
            const float vel = torq::jlimit (0.05f, 1.0f, norm);
            const auto state = owner.engine.session.getState();
            const auto* track = state != nullptr ? state->findTrack (dragTrackId) : nullptr;
            const int defaultPitch = track != nullptr ? owner.defaultPitchForTrack (*track) : 60;
            editSession (owner.engine, "Set Step Velocity", [&] (SessionState& s)
            {
                if (SessionEdits::setPatternStepVelocity (s, dragPatternId, dragTrackId, step, vel))
                    return true;
                return SessionEdits::setPatternStep (s, dragPatternId, dragTrackId, step, true, defaultPitch, vel);
            });
        }
        else if (dragGraphMode == GraphMode::pitch)
        {
            const auto state = owner.engine.session.getState();
            const auto* track = state != nullptr ? state->findTrack (dragTrackId) : nullptr;
            const int rootPitch = track != nullptr ? owner.defaultPitchForTrack (*track) : 60;
            const int semi = torq::jlimit (-12, 12, (int) std::round ((norm - 0.5f) * 24.0f));
            const int newPitch = torq::jlimit (0, 127, rootPitch + semi);
            // Keep channel pinned in Step Pads while sculpting step pitches in the Graph drawer
            setChannelViewMode (dragPatternId, dragTrackId, ChannelViewMode::forcePads);
            bool changed = false;
            editSession (owner.engine, "Set Step Pitch", [&] (SessionState& s)
            {
                changed = SessionEdits::setPatternStepPitch (s, dragPatternId, dragTrackId, step, newPitch);
                if (! changed)
                    changed = SessionEdits::setPatternStep (s, dragPatternId, dragTrackId, step, true, newPitch, 0.85f);
                return changed;
            });
            if (changed)
                owner.auditionStepNote (dragTrackId, newPitch, 0.8f);
        }
        else // GraphMode::pan
        {
            editSession (owner.engine, "Set Step Pan", [&] (SessionState& s)
            {
                return SessionEdits::setPatternStepPan (s, dragPatternId, dragTrackId, step, norm);
            });
        }
    }

    static void drawMiniButton (torq::Graphics& g, torq::Rectangle<int> r, const torq::String& text, bool on, torq::Colour tint, bool hovered = false)
    {
        auto fill = on ? tint.withAlpha (0.28f) : Theme::inset;
        if (hovered)
            fill = on ? tint.withAlpha (0.42f) : Theme::surface.brighter (0.14f);
        g.setColour (fill);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        g.setColour (on ? tint : (hovered ? tint.withAlpha (0.75f) : Theme::line));
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, hovered ? 1.3f : 1.0f);
        g.setColour ((on || hovered) ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (10.0f, torq::Font::bold));
        g.drawText (text, r, torq::Justification::centred);
    }

    PatternEditorView& owner;
    std::vector<torq::uint32> allInstrumentTracks;
    std::vector<Item> items;
    std::set<torq::uint32> collapsedPatterns;
    std::set<torq::uint32> expandedUnused;
    std::set<std::pair<torq::uint32, torq::uint32>> expandedVelocity;
    std::map<std::pair<torq::uint32, torq::uint32>, GraphMode> graphModes;
    std::map<std::pair<torq::uint32, torq::uint32>, ChannelViewMode> channelViewModes;
    int playheadStep = -1;
    DragMode dragMode = DragMode::none;
    GraphMode dragGraphMode = GraphMode::velocity;
    HoverKind hoverKind = HoverKind::none;
    torq::uint32 hoverPatternId = 0;
    torq::uint32 hoverTrackId = 0;
    int hoverStep = -1;
    float wheelAccum = 0.0f;
    torq::uint32 dragPatternId = 0;
    torq::uint32 dragTrackId = 0;
    torq::uint32 dropPatternId = 0;
    torq::uint32 dropTrackId = 0;
    bool dragPaintOn = true;
    int dragLastStep = -1;
    int dragStartY = 0;
    float dragStartValue = 0.0f;
    torq::Rectangle<int> dragDrawerRect;
};

//==============================================================================
PatternEditorView::PatternEditorView (AudioEngine& e) : engine (e)
{
    setOpaque (true);

    backToRackButton.setTooltip ("Return to the Channel Rack step sequencer");
    backToRackButton.onClick = [this] { closePianoRoll(); };
    addChildComponent (backToRackButton);

    channelBox.setTooltip ("Switch the active instrument channel without leaving Piano Roll");
    channelBox.onChange = [this]
    {
        if (updatingControls)
            return;

        const auto id = (torq::uint32) channelBox.getSelectedId();
        if (id != 0 && id != pianoRollTrackId)
            openPianoRoll (id);
    };
    addChildComponent (channelBox);

    addAndMakeVisible (modeToggleButton);
    modeToggleButton.setTooltip ("Toggle PAT mode (loop this pattern) vs SONG mode (play full Multitrack arrangement)");
    modeToggleButton.onClick = [this] { setPatternPlayMode (! isPatternPlayMode()); };

    addAndMakeVisible (playButton);
    playButton.setTooltip ("Play or stop in the selected PAT or SONG mode");
    playButton.onClick = [this]
    {
        if (isPatternPlayMode())
            ensureActivePatternExists();

        if (onTogglePlay != nullptr)
            onTogglePlay();
    };

    addAndMakeVisible (prevPatButton);
    prevPatButton.setTooltip ("Previous pattern");
    prevPatButton.onClick = [this] { stepActivePattern (-1); };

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

    addAndMakeVisible (nextPatButton);
    nextPatButton.setTooltip ("Next pattern (or F4 for next empty pattern)");
    nextPatButton.onClick = [this] { stepActivePattern (1); };

    addAndMakeVisible (allPatternsButton);
    allPatternsButton.setTooltip ("Show all session patterns as collapsible folds (or show only the active pattern)");
    allPatternsButton.onClick = [this] { setShowAllPatterns (! showAllPatterns); };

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

    addAndMakeVisible (placeButton);
    placeButton.setTooltip ("Place the active pattern onto a Pattern Track at the cursor");
    placeButton.onClick = [this]
    {
        ensureActivePatternExists();
        if (activePatternId != 0 && onPlacePatternAtCursor != nullptr)
            onPlacePatternAtCursor (activePatternId);
    };

    addAndMakeVisible (moreButton);
    moreButton.setTooltip ("Clone, Split by Channel, Save to Sequence Library, or Delete pattern");
    moreButton.onClick = [this] { showMoreMenu(); };

    rebuildBarsBox (1);
    barsBox.setTooltip ("Pattern length in bars");
    barsBox.onChange = [this]
    {
        if (updatingControls || activePatternId == 0)
            return;

        const int selected = barsBox.getSelectedId();
        if (selected <= 0)
            return;

        const int bars = torq::jlimit (1, SessionPattern::maxBars, selected);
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

    keyButton.setTooltip ("Set the session musical key (transposes Pattern Library drops & audition, highlights Piano Roll scale, sets default step pitch)");
    keyButton.onClick = [this] { showKeyMenu(); };
    addAndMakeVisible (keyButton);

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

    rackContent = std::make_unique<RackContent> (*this);
    rackViewport.setViewedComponent (rackContent.get(), false);
    rackViewport.setScrollBarsShown (true, true);
    addAndMakeVisible (rackViewport);

    addInstrumentButton.setTooltip ("Add a new instrument track to the session and Channel Rack");
    addInstrumentButton.onClick = [this] { showAddInstrumentMenu(); };
    addAndMakeVisible (addInstrumentButton);

    hintLabel.setText ("Click/drag pads: paint steps  |  Scroll lit pad: pitch (Alt: octave, Shift: vel)  |  Roll: Piano Roll  |  Graph: Vel/Pitch/Pan", torq::dontSendNotification);
    hintLabel.setFont (torq::FontOptions (11.0f));
    hintLabel.setJustificationType (torq::Justification::centredLeft);
    addAndMakeVisible (hintLabel);

    configureNoteEditor();
    addChildComponent (noteEditor);

    syncFromSession();
    startTimerHz (30);
}

PatternEditorView::~PatternEditorView()
{
    stopTimer();
    releaseStepAudition();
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

void PatternEditorView::setSelectedChannel (torq::uint32 trackId, bool notify)
{
    if (selectedTrackId == trackId)
        return;

    selectedTrackId = trackId;

    if (rackContent != nullptr)
        rackContent->repaint();

    if (notify && onSelectedChannelChanged != nullptr)
        onSelectedChannelChanged (selectedTrackId);
}

void PatternEditorView::openPianoRoll (torq::uint32 trackId)
{
    releaseStepAudition();
    pianoRollTrackId = trackId;
    setSelectedChannel (trackId, true);
    const auto s = engine.session.getState();
    const auto* pat = s != nullptr ? s->findPattern (activePatternId) : nullptr;

    if (pat != nullptr && s != nullptr)
    {
        const int beatsPerBar = torq::jmax (1, s->beatsPerBar);
        const int div = torq::jmax (1, pat->stepsPerBar / beatsPerBar);
        noteEditor.setGridDivision (div);
        noteEditor.setSwing (pat->swing);
    }

    rackViewport.setVisible (false);
    addInstrumentButton.setVisible (false);
    hintLabel.setVisible (false);
    backToRackButton.setVisible (true);
    channelBox.setVisible (true);
    noteEditor.setVisible (true);
    syncFromSession();
    noteEditor.showAnew();
    noteEditor.refresh();
    resized();
    repaint();
}

void PatternEditorView::openPianoRollForPattern (torq::uint32 patternId, torq::uint32 trackId)
{
    if (patternId != 0)
        setActivePattern (patternId);
    if (trackId != 0)
        openPianoRoll (trackId);
}

void PatternEditorView::setChannelForcePads (torq::uint32 patternId, torq::uint32 trackId, bool forcePads)
{
    if (rackContent != nullptr)
        rackContent->setChannelViewMode (patternId, trackId, forcePads ? RackContent::ChannelViewMode::forcePads
                                                                       : RackContent::ChannelViewMode::forceMini);
}

bool PatternEditorView::isChannelShowingPads (torq::uint32 patternId, torq::uint32 trackId) const
{
    if (rackContent == nullptr)
        return true;
    const auto s = engine.session.getState();
    if (s == nullptr)
        return true;
    const auto* pat = s->findPattern (patternId);
    const auto* ch = pat != nullptr ? pat->findChannel (trackId) : nullptr;
    const auto* tr = s->findTrack (trackId);
    return ! rackContent->shouldShowMiniRoll (patternId, trackId, ch, pat, s->tempoMap(), tr != nullptr && tr->drumGrid);
}

void PatternEditorView::closePianoRoll()
{
    if (pianoRollTrackId == 0)
        return;

    pianoRollTrackId = 0;
    backToRackButton.setVisible (false);
    channelBox.setVisible (false);
    noteEditor.setVisible (false);
    rackViewport.setVisible (true);
    addInstrumentButton.setVisible (true);
    hintLabel.setVisible (true);
    rackContent->rebuildLayout();
    resized();
    repaint();
}

void PatternEditorView::setShowAllPatterns (bool showAll)
{
    if (showAllPatterns == showAll)
        return;

    showAllPatterns = showAll;
    syncFromSession();
}

void PatternEditorView::setPatternFoldCollapsed (torq::uint32 patternId, bool collapsed)
{
    if (rackContent != nullptr)
        rackContent->setPatternCollapsed (patternId, collapsed);
}

bool PatternEditorView::isPatternFoldCollapsed (torq::uint32 patternId) const
{
    return rackContent != nullptr && rackContent->isPatternCollapsed (patternId);
}

void PatternEditorView::setUnusedTracksExpanded (torq::uint32 patternId, bool expanded)
{
    if (rackContent != nullptr)
        rackContent->setUnusedExpanded (patternId, expanded);
}

bool PatternEditorView::isUnusedTracksExpanded (torq::uint32 patternId) const
{
    return rackContent != nullptr && rackContent->isUnusedExpanded (patternId);
}

int PatternEditorView::getVisibleChannelRowCount() const
{
    return rackContent != nullptr ? rackContent->visibleChannelRows() : 0;
}

bool PatternEditorView::isInterestedInDragSource (const SourceDetails& details)
{
    return ! isPianoRollOpen() && SequenceLibraryView::fileOfDrag (details.description) != torq::File();
}

void PatternEditorView::itemDragMove (const SourceDetails& details)
{
    if (rackContent == nullptr || isPianoRollOpen())
        return;

    const auto localInRack = rackContent->getLocalPoint (this, details.localPosition);
    const auto [patId, trkId] = rackContent->channelAtY (localInRack.y);
    rackContent->setDropHighlight (patId, trkId);
}

void PatternEditorView::itemDragExit (const SourceDetails&)
{
    if (rackContent != nullptr)
        rackContent->setDropHighlight (0u, 0u);
}

void PatternEditorView::itemDropped (const SourceDetails& details)
{
    if (rackContent != nullptr)
        rackContent->setDropHighlight (0u, 0u);

    const auto file = SequenceLibraryView::fileOfDrag (details.description);
    if (file == torq::File() || onDropSequenceOnChannel == nullptr || rackContent == nullptr)
        return;

    const auto localInRack = rackContent->getLocalPoint (this, details.localPosition);
    const auto [patId, trkId] = rackContent->channelAtY (localInRack.y);
    ensureActivePatternExists();
    onDropSequenceOnChannel (file, patId != 0 ? patId : activePatternId, trkId);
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

    if (const auto s = engine.session.getState(); s != nullptr && s->musicalKey.isNotEmpty())
        if (const auto scale = NoteTools::parseKey (s->musicalKey))
        {
            int pitch = 60 + scale->root;
            if (pitch > 67)
                pitch -= 12;   // keep A3..G4 comfortable middle register
            return pitch;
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

void PatternEditorView::auditionStepNote (torq::uint32 trackId, int pitch, float velocity)
{
    releaseStepAudition();

    if (trackId == 0 || onAuditionNote == nullptr)
        return;

    onAuditionNote (trackId, pitch, velocity);
    stepAuditionTrackId = trackId;
    stepAuditionPitch = pitch;
    stepAuditionReleaseMs = torq::Time::getMillisecondCounterHiRes() + 160.0;
}

void PatternEditorView::releaseStepAudition()
{
    if (stepAuditionPitch >= 0 && onAuditionNote != nullptr)
        onAuditionNote (stepAuditionTrackId, stepAuditionPitch, 0.0f);

    stepAuditionTrackId = 0;
    stepAuditionPitch = -1;
    stepAuditionReleaseMs = 0.0;
}

void PatternEditorView::showKeyMenu()
{
    const auto s = engine.session.getState();
    const auto curKey = s != nullptr ? s->musicalKey : torq::String();
    const bool hasPat = activePatternId != 0;

    static const char* minorKeys[12] = {
        "A minor", "Bb minor", "B minor", "C minor", "C# minor", "D minor",
        "Eb minor", "E minor", "F minor", "F# minor", "G minor", "G# minor"
    };
    static const char* majorKeys[12] = {
        "C major", "Db major", "D major", "Eb major", "E major", "F major",
        "F# major", "G major", "Ab major", "A major", "Bb major", "B major"
    };
    static const char* modeKeys[8] = {
        "A dorian", "D dorian", "E dorian", "E phrygian", "F lydian",
        "G mixolydian", "A harmonic minor", "C minor pentatonic"
    };

    torq::PopupMenu menu;
    menu.addItem (1, "No Key (Don't Auto-Transpose)", true, curKey.isEmpty());

    torq::PopupMenu minorMenu;
    for (int i = 0; i < 12; ++i)
        minorMenu.addItem (100 + i, minorKeys[i], true, curKey.equalsIgnoreCase (minorKeys[i]));
    menu.addSubMenu ("Minor Keys", minorMenu);

    torq::PopupMenu majorMenu;
    for (int i = 0; i < 12; ++i)
        majorMenu.addItem (200 + i, majorKeys[i], true, curKey.equalsIgnoreCase (majorKeys[i]));
    menu.addSubMenu ("Major Keys", majorMenu);

    torq::PopupMenu modesMenu;
    for (int i = 0; i < 8; ++i)
        modesMenu.addItem (300 + i, modeKeys[i], true, curKey.equalsIgnoreCase (modeKeys[i]));
    menu.addSubMenu ("Modes & Scales", modesMenu);

    menu.addItem (2, "Custom Key...");
    menu.addSeparator();
    menu.addItem (3, "Auto-Transpose Library Drops & Audition", true, SequenceLibrary::transposesDrops());

    if (hasPat)
    {
        menu.addSeparator();
        torq::PopupMenu transMenu;
        transMenu.addItem (401, "+1 Semitone");
        transMenu.addItem (402, "-1 Semitone");
        transMenu.addItem (403, "+1 Octave (+12)");
        transMenu.addItem (404, "-1 Octave (-12)");
        menu.addSubMenu ("Transpose Active Pattern", transMenu);
    }

    torq::Component::SafePointer<PatternEditorView> safe (this);
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (&keyButton), [safe] (int choice)
    {
        if (safe == nullptr || choice == 0)
            return;

        auto setKey = [safe] (const torq::String& newKey)
        {
            editSession (safe->engine, newKey.isNotEmpty() ? ("Set Key to " + newKey) : torq::String ("Clear Session Key"),
                         [newKey] (SessionState& st) { return SessionEdits::setKey (st, newKey); });
        };

        if (choice == 1)
            setKey ({});
        else if (choice == 2)
            safe->askCustomKey();
        else if (choice == 3)
        {
            SequenceLibrary::setTransposesDrops (! SequenceLibrary::transposesDrops());
            safe->syncFromSession();
        }
        else if (choice >= 100 && choice < 112)
            setKey (minorKeys[choice - 100]);
        else if (choice >= 200 && choice < 212)
            setKey (majorKeys[choice - 200]);
        else if (choice >= 300 && choice < 308)
            setKey (modeKeys[choice - 300]);
        else if (choice >= 401 && choice <= 404 && safe->activePatternId != 0)
        {
            const int semi = (choice == 401) ? 1 : (choice == 402) ? -1 : (choice == 403) ? 12 : -12;
            const auto patId = safe->activePatternId;
            editSession (safe->engine, "Transpose Pattern", [patId, semi] (SessionState& st)
            {
                return SessionEdits::transposePattern (st, patId, semi);
            });
        }
    });
}

void PatternEditorView::askCustomKey()
{
    const auto s = engine.session.getState();
    const auto curKey = s != nullptr ? s->musicalKey : torq::String();
    auto* box = new torq::AlertWindow ("Session Key",
                                       "Enter a key and scale (such as A minor, F# dorian, or Bb major; leave empty for none):",
                                       torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("key", curKey, "Key:");
    box->addButton ("Set Key", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    torq::Component::SafePointer<PatternEditorView> safe (this);
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, box] (int result)
    {
        const auto typed = box->getTextEditorContents ("key").trim();
        delete box;
        if (result != 1 || safe == nullptr)
            return;

        if (typed.isEmpty() || NoteTools::parseKey (typed).has_value())
        {
            editSession (safe->engine, typed.isNotEmpty() ? ("Set Key to " + typed) : torq::String ("Clear Session Key"),
                         [typed] (SessionState& st) { return SessionEdits::setKey (st, typed); });
        }
        else
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Session Key",
                                                    "\"" + typed + "\" is not a recognized key. Try e.g. A minor, C major, or F# dorian.");
        }
    }), false);
}

void PatternEditorView::showMoreMenu()
{
    torq::PopupMenu menu;
    const bool hasPat = activePatternId != 0;
    menu.addItem (4, "Save Pattern to Pattern Library...", hasPat);
    menu.addSeparator();
    menu.addItem (6, "Rename Active Pattern...", hasPat);
    menu.addItem (1, "Clone Active Pattern", hasPat);
    menu.addItem (8, "Next Empty Pattern (F4)", true);
    menu.addItem (2, "Split by Channel (Keep Placed Clips)", hasPat);
    menu.addItem (3, "Split by Channel & Replace Placed Clips", hasPat);
    menu.addSeparator();
    menu.addItem (7, "Quick Render Pattern as Audio Clip", hasPat && onQuickRenderPattern != nullptr);
    menu.addItem (9, "Export Pattern as MIDI (.mid)...", hasPat && onExportPatternMidi != nullptr);
    menu.addSeparator();
    menu.addItem (5, "Delete Active Pattern", hasPat);

    menu.showMenuAsync (torq::PopupMenu::Options(), [this] (int id)
    {
        if (id == 6 && activePatternId != 0)
        {
            askToRenamePattern (activePatternId);
        }
        else if (id == 8)
        {
            selectNextEmptyPattern();
        }
        else if (id == 7 && activePatternId != 0 && onQuickRenderPattern != nullptr)
        {
            onQuickRenderPattern (activePatternId);
        }
        else if (id == 9 && activePatternId != 0 && onExportPatternMidi != nullptr)
        {
            onExportPatternMidi (activePatternId);
        }
        else if (id == 1 && activePatternId != 0)
        {
            torq::uint32 cloned = 0;
            editSession (engine, "Clone Pattern", [&] (SessionState& s)
            {
                cloned = SessionEdits::clonePattern (s, activePatternId);
                return cloned != 0;
            });
            if (cloned != 0)
                setActivePattern (cloned);
        }
        else if ((id == 2 || id == 3) && activePatternId != 0)
        {
            std::vector<torq::uint32> created;
            editSession (engine, "Split Pattern by Channel", [&] (SessionState& s)
            {
                created = SessionEdits::splitPatternByChannel (s, activePatternId, id == 3);
                return ! created.empty();
            });
            if (! created.empty())
                setActivePattern (created.front());
        }
        else if (id == 4 && activePatternId != 0 && onSavePatternToLibrary != nullptr)
        {
            onSavePatternToLibrary (activePatternId);
        }
        else if (id == 5 && activePatternId != 0)
        {
            const auto doomed = activePatternId;
            editSession (engine, "Delete Pattern", [doomed] (SessionState& s)
            {
                return SessionEdits::removePattern (s, doomed);
            });
            syncFromSession();
        }
    });
}

void PatternEditorView::askToRenamePattern (torq::uint32 patternId)
{
    const auto s = engine.session.getState();
    const auto* pat = s != nullptr ? s->findPattern (patternId) : nullptr;
    if (pat == nullptr)
        return;

    auto* box = new torq::AlertWindow ("Rename Pattern", "Enter a new name for this pattern:", torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("name", pat->name, "Name:");
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    torq::Component::SafePointer<PatternEditorView> safe (this);
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, box, patternId] (int result)
    {
        if (result == 1 && safe != nullptr)
        {
            const auto name = box->getTextEditorContents ("name").trim();
            if (name.isNotEmpty())
                editSession (safe->engine, "Rename Pattern", [patternId, name] (SessionState& st)
                {
                    return SessionEdits::renamePattern (st, patternId, name);
                });
        }
        delete box;
    }), false);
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

void PatternEditorView::rebuildBarsBox (int currentBars)
{
    std::vector<int> choices = { 1, 2, 4, 8, 16, 24, 32, 48, 64, 128, SessionPattern::maxBars };
    const int clamped = torq::jlimit (1, SessionPattern::maxBars, currentBars);

    if (std::find (choices.begin(), choices.end(), clamped) == choices.end())
    {
        choices.push_back (clamped);
        std::sort (choices.begin(), choices.end());
    }

    const bool prevUpdating = updatingControls;
    updatingControls = true;
    barsBox.clear (torq::dontSendNotification);

    for (int b : choices)
        barsBox.addItem (torq::String (b) + (b == 1 ? " bar" : " bars"), b);

    barsBox.setSelectedId (clamped, torq::dontSendNotification);
    updatingControls = prevUpdating;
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

        if (selectedTrackId != 0 && s->findTrack (selectedTrackId) == nullptr)
            selectedTrackId = 0;

        patternBox.clear (torq::dontSendNotification);

        for (auto& p : s->patterns)
            patternBox.addItem (p.name, (int) p.id);

        if (activePatternId != 0)
            patternBox.setSelectedId ((int) activePatternId, torq::dontSendNotification);

        channelBox.clear (torq::dontSendNotification);
        for (auto& t : s->tracks)
            if (t.isInstrument && ! t.isBus && ! t.isControl())
                channelBox.addItem (t.name, (int) t.id);

        if (pianoRollTrackId != 0)
            channelBox.setSelectedId ((int) pianoRollTrackId, torq::dontSendNotification);

        if (const auto* pat = s->findPattern (activePatternId))
        {
            rebuildBarsBox (pat->bars);
            stepsBox.setSelectedId (pat->stepsPerBar, torq::dontSendNotification);
            const double pct = std::round ((pat->swing - 0.5) / (NoteQuantize::maxSwing - 0.5) * 100.0);
            swingSlider.setValue (torq::jlimit (0.0, 100.0, pct), torq::dontSendNotification);
        }
    }

    const auto keyText = (s != nullptr && s->musicalKey.isNotEmpty()) ? ("Key: " + s->musicalKey) : torq::String ("Key: Any");
    keyButton.setButtonText (keyText);
    const bool hasKey = (s != nullptr && s->musicalKey.isNotEmpty());
    keyButton.setColour (torq::TextButton::buttonColourId, hasKey ? Theme::accent.withAlpha (0.25f) : Theme::inset);
    keyButton.setColour (torq::TextButton::textColourOffId, hasKey ? Theme::textStrong : Theme::text);

    const bool patMode = isPatternPlayMode();
    modeToggleButton.setButtonText (patMode ? "PAT" : "SONG");
    modeToggleButton.setColour (torq::TextButton::buttonColourId, patMode ? Theme::brandOrange() : Theme::inset);
    modeToggleButton.setColour (torq::TextButton::textColourOffId, patMode ? torq::Colours::white : Theme::text);
    allPatternsButton.setColour (torq::TextButton::buttonColourId, showAllPatterns ? Theme::accent : Theme::inset);
    allPatternsButton.setColour (torq::TextButton::textColourOffId, showAllPatterns ? torq::Colours::white : Theme::text);
    swingLabel.setColour (torq::Label::textColourId, Theme::text);
    swingSlider.setColour (torq::Slider::textBoxTextColourId, Theme::text);
    swingSlider.setColour (torq::Slider::textBoxBackgroundColourId, Theme::inset);
    swingSlider.setColour (torq::Slider::textBoxOutlineColourId, Theme::line);
    swingSlider.lookAndFeelChanged();
    hintLabel.setColour (torq::Label::textColourId, Theme::dimText);
    playButton.setButtonText (engine.getPlayer().isPlaying() ? "Stop" : "Play");

    const bool hasPat = activePatternId != 0;
    const bool hasMultiPat = s != nullptr && s->patterns.size() > 1;
    prevPatButton.setEnabled (hasMultiPat);
    nextPatButton.setEnabled (hasMultiPat);
    moreButton.setEnabled (hasPat);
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
    if (stepAuditionPitch >= 0 && stepAuditionReleaseMs > 0.0
        && torq::Time::getMillisecondCounterHiRes() >= stepAuditionReleaseMs)
        releaseStepAudition();

    if (engine.session.getVersion() != lastSessionVersion)
        syncFromSession();

    const bool playing = engine.getPlayer().isPlaying();
    const torq::String playText = playing ? "Stop" : "Play";
    if (playButton.getButtonText() != playText)
        playButton.setButtonText (playText);

    const bool patMode = isPatternPlayMode();
    const torq::String modeText = patMode ? "PAT" : "SONG";
    if (modeToggleButton.getButtonText() != modeText)
        modeToggleButton.setButtonText (modeText);
    modeToggleButton.setColour (torq::TextButton::buttonColourId, patMode ? Theme::brandOrange() : Theme::inset);
    modeToggleButton.setColour (torq::TextButton::textColourOffId, patMode ? torq::Colours::white : Theme::text);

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
    const bool inRoll = isPianoRollOpen();

    backToRackButton.setVisible (inRoll);
    channelBox.setVisible (inRoll);
    allPatternsButton.setVisible (! inRoll);
    newButton.setVisible (! inRoll);
    moreButton.setVisible (! inRoll);
    stepsBox.setVisible (! inRoll);

    if (inRoll)
    {
        backToRackButton.setBounds (top.removeFromLeft (64));
        top.removeFromLeft (6);
        channelBox.setBounds (top.removeFromLeft (150));
        top.removeFromLeft (10);
    }

    modeToggleButton.setBounds (top.removeFromLeft (48));
    top.removeFromLeft (4);
    playButton.setBounds (top.removeFromLeft (46));
    top.removeFromLeft (10);

    prevPatButton.setBounds (top.removeFromLeft (22));
    top.removeFromLeft (2);
    patternBox.setBounds (top.removeFromLeft (inRoll ? 116 : 124));
    top.removeFromLeft (2);
    nextPatButton.setBounds (top.removeFromLeft (22));
    top.removeFromLeft (4);

    if (! inRoll)
    {
        allPatternsButton.setBounds (top.removeFromLeft (36));
        top.removeFromLeft (4);
        newButton.setBounds (top.removeFromLeft (52));
        top.removeFromLeft (4);
    }

    placeButton.setBounds (top.removeFromLeft (50));
    top.removeFromLeft (4);

    if (! inRoll)
    {
        moreButton.setBounds (top.removeFromLeft (56));
        top.removeFromLeft (10);
    }
    else
    {
        top.removeFromLeft (6);
    }

    barsBox.setBounds (top.removeFromLeft (78));

    if (! inRoll)
    {
        top.removeFromLeft (4);
        stepsBox.setBounds (top.removeFromLeft (76));
        top.removeFromLeft (6);

        if (top.getWidth() >= 86)
        {
            keyButton.setVisible (true);
            keyButton.setBounds (top.removeFromLeft (torq::jmin (116, top.getWidth())));
            top.removeFromLeft (8);
        }
        else
        {
            keyButton.setVisible (false);
        }

        if (top.getWidth() >= 156)
        {
            swingLabel.setVisible (true);
            swingSlider.setVisible (true);
            swingLabel.setBounds (top.removeFromLeft (40));
            top.removeFromLeft (4);
            swingSlider.setBounds (top.removeFromLeft (torq::jmin (128, top.getWidth())));
        }
        else
        {
            swingLabel.setVisible (false);
            swingSlider.setVisible (false);
        }
    }
    else
    {
        top.removeFromLeft (6);
        if (top.getWidth() >= 86)
        {
            keyButton.setVisible (true);
            keyButton.setBounds (top.removeFromLeft (torq::jmin (116, top.getWidth())));
        }
        else
        {
            keyButton.setVisible (false);
        }
        swingLabel.setVisible (false);
        swingSlider.setVisible (false);
    }

    if (inRoll)
    {
        // Zero secondary bar: NoteEditor takes the full remaining height immediately!
        noteEditor.setBounds (r);
    }
    else
    {
        auto bottom = r.removeFromBottom (32).reduced (8, 4);
        addInstrumentButton.setBounds (bottom.removeFromLeft (140));
        bottom.removeFromLeft (10);
        hintLabel.setBounds (bottom);
        rackViewport.setBounds (r);
        if (rackContent != nullptr)
            rackContent->rebuildLayout();
    }
}

void PatternEditorView::stepActivePattern (int delta)
{
    const auto s = engine.session.getState();
    if (s == nullptr || s->patterns.empty())
        return;

    int cur = 0;
    for (int i = 0; i < (int) s->patterns.size(); ++i)
        if (s->patterns[(size_t) i].id == activePatternId)
        {
            cur = i;
            break;
        }

    const int n = (int) s->patterns.size();
    const int nextIdx = ((cur + delta) % n + n) % n;
    setActivePattern (s->patterns[(size_t) nextIdx].id);
}

void PatternEditorView::selectNextEmptyPattern()
{
    const auto s = engine.session.getState();
    if (s != nullptr)
    {
        for (const auto& p : s->patterns)
        {
            if (p.id == activePatternId)
                continue;
            const bool empty = std::all_of (p.channels.begin(), p.channels.end(), [] (const PatternChannel& ch)
            {
                return ch.notes.empty() && ch.lanes.empty();
            });
            if (empty)
            {
                setActivePattern (p.id);
                return;
            }
        }
    }

    torq::uint32 created = 0;
    editSession (engine, "New Empty Pattern", [&] (SessionState& st)
    {
        created = SessionEdits::addPattern (st);
        return created != 0;
    });
    if (created != 0)
        setActivePattern (created);
}

bool PatternEditorView::keyPressed (const torq::KeyPress& k)
{
    if (k == torq::KeyPress::F4Key)
    {
        selectNextEmptyPattern();
        return true;
    }
    return false;
}
