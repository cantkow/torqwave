#include <torq/TorqHeader.h>
#include "../Source/AudioEdits.h"
#include "../Source/AudioFileIO.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/MixerView.h"
#include "../Source/MultitrackView.h"
#include "../Source/SessionOverview.h"
#include "../Source/Theme.h"
#include "../Source/TrackColours.h"
#include "../Source/TrackEffects.h"
#include "../Source/TrackTools.h"
#include "TestUtils.h"
#include "MultitrackViewTests.h"

namespace
{
    using TestUtils::check;

    constexpr double rate = 48000.0;
    constexpr int timelineWidth = 1000;

    AudioDocument::Snapshot silence (torq::int64 frames)
    {
        torq::AudioBuffer<float> b (1, (int) frames);
        b.clear();
        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (b)), 0, frames } };
        return std::make_shared<const AudioSnapshot> (1, std::move (segments));
    }

    /** Drives the view with the mouse, the way the app's window would. */
    struct Mouse
    {
        MultitrackView& view;

        torq::MouseEvent event (torq::Point<float> at, torq::Point<float> down, torq::ModifierKeys mods, bool dragged) const
        {
            const auto now = torq::Time::getCurrentTime();
            return { torq::Desktop::getInstance().getMainMouseSource(), at, mods, torq::MouseInputSource::defaultPressure,
                     torq::MouseInputSource::defaultOrientation, torq::MouseInputSource::defaultRotation,
                     torq::MouseInputSource::defaultTiltX, torq::MouseInputSource::defaultTiltY,
                     &view, &view, now, down, now, 1, dragged };
        }

        void drag (torq::Point<float> from, torq::Point<float> to, torq::ModifierKeys mods = {}) const
        {
            const auto held = mods.withFlags (torq::ModifierKeys::leftButtonModifier);
            view.mouseDown (event (from, from, held, false));

            if (from != to)
                view.mouseDrag (event (to, from, held, true));

            view.mouseUp (event (to, from, mods, from != to));
            settle();
        }

        void click (torq::Point<float> at, torq::ModifierKeys mods = {}) const   { drag (at, at, mods); }

        torq::MouseCursor cursorAt (torq::Point<float> at, torq::ModifierKeys mods = {}) const
        {
            view.mouseMove (event (at, at, mods, false));
            return view.getMouseCursor();
        }

        /** Lets the view hear about the session's changes. */
        static void settle()
        {
            torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
        }
    };
}

namespace
{
    /** Several note clips selected at once: Shift-click adds and removes them, audio clips join
        the same selection, and the lot is moved, nudged, quantized, muted, copied, pasted,
        duplicated and deleted together. */
    void testNoteClipSelection (AudioEngine& engine)
    {
        // An instrument track with note clips at 1-2 s and 3-4 s, and an audio track with a clip at 5-6 s.
        SessionState s;
        s.sampleRate = rate;
        s.addInstrumentTrack();
        s.addTrack();
        NoteClip a;
        a.length = 48000;
        a.notes = { { 60, 0, 24000, 0.8f } };
        const auto aId = SessionEdits::placeNoteClip (s, 0, a, 48000);
        const auto bId = SessionEdits::placeNoteClip (s, 0, a, 144000);
        const auto cId = SessionEdits::addClip (s, 1, torq::File ("/tmp/c.wav"), silence (48000), 240000);
        engine.session.reset (s, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        view.zoomToRange ({ 0, 480000 });
        view.setSnapping (false);
        Mouse mouse { view };
        Mouse::settle();
        const auto x = [&] (torq::int64 frame)
        {
            const auto visible = view.getVisibleFrames();
            const auto fraction = ((double) frame - visible.getStart()) / visible.getLength();
            return (float) MultitrackView::headerWidth + (float) (fraction * timelineWidth);
        };
        const auto laneY = [] (int track) { return (float) MultitrackView::rulerHeight + (float) (track * MultitrackView::trackHeight) + 60.0f; };
        const auto shift = torq::ModifierKeys::shiftModifier;
        const auto state = [&] { return engine.session.getState(); };
        const auto notePos = [&] (torq::uint32 id) { const auto st = state(); const auto w = st->findNoteClip (id); return w ? st->tracks[(size_t) w->first].noteClips[(size_t) w->second].position : (torq::int64) -1; };

        // The instrument track's volume envelope, shown over note clip A: a click on its line adds
        // a point, rather than picking the note clip under it.
        {
            const auto trackId = state()->tracks[0].id;
            view.showEnvelope (trackId, AutomationParameter::volume);
            auto lineAt = -1.0f;

            for (auto y = (float) MultitrackView::rulerHeight; y < (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight); y += 1.0f)
                if (mouse.cursorAt ({ x (72000), y }) == torq::MouseCursor (torq::MouseCursor::CrosshairCursor))
                {
                    lineAt = y + 3.0f;
                    break;
                }

            mouse.click ({ x (72000), lineAt });
            const auto added = lineAt > 0.0f && state()->tracks[0].volumeEnvelope.points.size() == 1 && notePos (aId) == 48000
                            && engine.session.getUndoDescription() == "Add Envelope Point" && ! view.isNoteClipSelected (aId);
            engine.session.undo();
            Mouse::settle();
            view.showEnvelope (trackId, std::nullopt);
            check (added, "note clips: a click on an instrument track's envelope line over a note clip adds a point to the envelope");
        }
        const auto noteTrack = [&] (torq::uint32 id) { const auto w = state()->findNoteClip (id); return w ? w->first : -1; };
        const auto noteMuted = [&] (torq::uint32 id) { const auto st = state(); const auto w = st->findNoteClip (id); return w && st->tracks[(size_t) w->first].noteClips[(size_t) w->second].muted; };
        const auto clipPos = [&] (torq::uint32 id) { const auto st = state(); const auto w = st->findClip (id); return w ? st->tracks[(size_t) w->first].clips[(size_t) w->second].position : (torq::int64) -1; };
        const auto clipTrack = [&] (torq::uint32 id) { const auto w = state()->findClip (id); return w ? w->first : -1; };
        using Ids = std::vector<torq::uint32>;

        // Shift-click adds and removes; an audio clip joins the same selection; a plain click selects one alone.
        mouse.click ({ x (72000), laneY (0) });
        mouse.click ({ x (168000), laneY (0) }, shift);
        const auto both = view.getSelectedNoteClips();
        const auto last = view.getSelectedNoteClip();
        mouse.click ({ x (264000), laneY (1) }, shift);
        const auto acrossKinds = view.getSelectedNoteClips() == Ids { aId, bId } && view.getSelectedClips() == Ids { cId } && view.hasSelectedClip();
        mouse.click ({ x (72000), laneY (0) }, shift);
        const auto justB = view.getSelectedNoteClips();
        mouse.click ({ x (72000), laneY (0) });
        check (both == Ids { aId, bId } && last == bId && acrossKinds && justB == Ids { bId }
                   && view.getSelectedNoteClips() == Ids { aId } && view.getSelectedClips().empty() && view.getSelectedNoteClip() == aId,
               "note clips: Shift-click adds a note clip to the selection and takes it out again, an audio clip joins the same selection, and a plain click selects one alone");

        // Dragging one of them moves every selected clip, notes and audio, by the same time, each on its own track.
        mouse.click ({ x (168000), laneY (0) }, shift);
        mouse.click ({ x (264000), laneY (1) }, shift);
        mouse.drag ({ x (72000), laneY (0) }, { x (72000) + 50.0f, laneY (0) });
        const auto movedA = notePos (aId) - 48000, movedB = notePos (bId) - 144000, movedC = clipPos (cId) - 240000;
        const auto moved = movedA > 0 && movedA == movedB && movedA == movedC && noteTrack (aId) == 0 && noteTrack (bId) == 0 && clipTrack (cId) == 1
                           && engine.session.getUndoDescription() == "Move Notes";
        engine.session.undo();
        Mouse::settle();
        mouse.drag ({ x (72000), laneY (0) }, { x (72000) - 400.0f, laneY (1) });
        check (moved && notePos (aId) == 0 && notePos (bId) == 96000 && clipPos (cId) == 192000 && noteTrack (aId) == 0 && noteTrack (bId) == 0 && clipTrack (cId) == 1,
               "note clips: dragging a selected note clip moves every selected clip, notes and audio, by the same time (" + torq::String (movedA)
                   + "), stopping when the earliest reaches the start, each keeping its track");
        engine.session.undo();
        Mouse::settle();

        // Nudged together, by the grid step from the clip clicked last.
        view.nudge (true);
        Mouse::settle();
        const auto nudgedA = notePos (aId) - 48000;
        check (nudgedA > 0 && notePos (bId) - 144000 == nudgedA && clipPos (cId) - 240000 == nudgedA && engine.session.getUndoDescription() == "Nudge Clips",
               "note clips: nudged, every selected clip moves by the same step (" + torq::String (nudgedA) + ")");
        engine.session.undo();
        Mouse::settle();

        // Muted and unmuted together.
        view.setSelectedClipsMuted (true);
        Mouse::settle();
        const auto muted = noteMuted (aId) && noteMuted (bId) && view.areSelectedClipsMuted() && engine.session.getUndoDescription() == "Mute 3 Clips";
        view.setSelectedClipsMuted (false);
        Mouse::settle();
        check (muted && ! noteMuted (aId) && ! noteMuted (bId) && ! view.areSelectedClipsMuted(),
               "note clips: Mute Clip mutes every selected clip, notes and audio, and unmutes them again");

        // The two note clips copied and pasted with the audio track selected: both onto one new
        // instrument track, keeping their spacing from the cursor; duplicated after themselves;
        // deleted together; Select All takes both kinds. (A click on a selected clip keeps the
        // selection, so it is emptied first: a click on the lane drops the audio clips, and
        // selecting no note clip the note clips.)
        mouse.click ({ x (400000), laneY (1) });
        view.selectNoteClip (0);
        mouse.click ({ x (72000), laneY (0) });
        mouse.click ({ x (168000), laneY (0) }, shift);
        view.copySelectedClip();
        mouse.click ({ x (400000), laneY (1) });
        view.setCursor (300000);
        view.pasteClip();
        Mouse::settle();
        const auto pasted = view.getSelectedNoteClips();
        const auto pastedOk = pasted.size() == 2 && state()->tracks.size() == 3 && state()->tracks[2].isInstrument
                              && noteTrack (pasted[0]) == 2 && noteTrack (pasted[1]) == 2 && notePos (pasted[0]) == 300000 && notePos (pasted[1]) == 396000
                              && view.getCursor() == 444000 && engine.session.getUndoDescription() == "Paste 2 Clips";
        view.duplicateSelectedClip();
        Mouse::settle();
        const auto duplicated = view.getSelectedNoteClips();
        const auto duplicatedOk = duplicated.size() == 2 && noteTrack (duplicated[0]) == 2 && noteTrack (duplicated[1]) == 2
                                  && notePos (duplicated[0]) == 444000 && notePos (duplicated[1]) == 540000
                                  && engine.session.getUndoDescription() == "Duplicate 2 Clips";
        view.deleteSelectedClip();
        Mouse::settle();
        const auto deletedOk = engine.session.getUndoDescription() == "Delete 2 Clips" && notePos (duplicated[0]) == -1 && notePos (duplicated[1]) == -1
                               && view.getSelectedNoteClips().empty();
        view.selectAllClips();
        const auto all = view.getSelectedNoteClips().size() == 4 && view.getSelectedClips() == Ids { cId };
        view.deleteSelectedClip();
        Mouse::settle();
        check (pastedOk && duplicatedOk && deletedOk && all && engine.session.getUndoDescription() == "Delete 5 Clips"
                   && state()->tracks[0].noteClips.empty() && state()->tracks[2].noteClips.empty() && state()->tracks[1].clips.empty(),
               "note clips: two copied note clips paste onto one new instrument track keeping their spacing, duplicate after themselves, and delete together; Select All takes both kinds");

        // Quantized to the grid, every selected clip of either kind.
        SessionState off;
        off.sampleRate = rate;
        off.addInstrumentTrack();
        off.addTrack();
        const auto offA = SessionEdits::placeNoteClip (off, 0, a, 50000);
        const auto offB = SessionEdits::placeNoteClip (off, 0, a, 146000);
        const auto offC = SessionEdits::addClip (off, 1, torq::File ("/tmp/c.wav"), silence (48000), 242000);
        engine.session.reset (off, {});
        view.setShowBars (true);
        Mouse::settle();
        view.selectAllClips();
        const auto quantized = view.quantizeSelectedClips();
        Mouse::settle();
        const auto onGrid = [&] (torq::int64 p) { return p >= 0 && view.gridStepFrom (p - 1, true) == p; };
        check (quantized == 3 && onGrid (notePos (offA)) && onGrid (notePos (offB)) && onGrid (clipPos (offC))
                   && notePos (offA) != 50000 && notePos (offB) != 146000 && clipPos (offC) != 242000
                   && engine.session.getUndoDescription() == "Quantize 3 Clips",
               "note clips: Quantize moves every selected clip, notes and audio, onto the grid");
        view.setShowBars (false);

        // The Notes commands on the selected note clips: transposed, given a velocity, their
        // notes quantized to a quarter of the beat (6000 frames at 120 a minute).
        SessionState tune;
        tune.sampleRate = rate;
        tune.addInstrumentTrack();
        NoteClip riff;
        riff.length = 48000;
        riff.notes = { { 60, 0, 6000, 0.8f }, { 62, 7000, 6000, 0.4f } };
        const auto riffA = SessionEdits::placeNoteClip (tune, 0, riff, 0);
        const auto riffB = SessionEdits::placeNoteClip (tune, 0, riff, 96000);
        engine.session.reset (tune, {});
        Mouse::settle();
        view.selectAllClips();
        const auto transposed = view.transposeSelectedNotes (2) == 2 && engine.session.getUndoDescription() == "Transpose Notes";
        const auto velocity = view.setSelectedNotesVelocity (100, 1.0) == 2 && engine.session.getUndoDescription() == "Note Velocity";
        const auto quantizedNotes = view.quantizeSelectedNotes (4) == 2 && engine.session.getUndoDescription() == "Quantize Notes";
        const auto after = [&] (torq::uint32 id) { const auto st = state(); const auto w = st->findNoteClip (id); return st->tracks[(size_t) w->first].noteClips[(size_t) w->second].notes; };
        const auto expected = std::vector<ClipNote> { { 62, 0, 6000, (float) (100.0 / 127.0) }, { 64, 6000, 6000, (float) (100.0 / 127.0) } };
        check (transposed && velocity && quantizedNotes && after (riffA) == expected && after (riffB) == expected,
               "note clips: Transpose Notes, Note Velocity and Quantize Notes work on every selected note clip's notes, each as one undo step");
    }

    /** The Select tool's rubber band over empty lane space, and the Range tool. */
    void testRangeAndRubberBand (AudioEngine& engine)
    {
        using Tool = MultitrackView::Tool;

        // An audio track (clips 1-3 s and 9-10 s) and an instrument track with note clips at 1-2 s and 3-4 s.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addInstrumentTrack();
        const auto c1 = SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
        SessionEdits::addClip (s, 0, torq::File ("/tmp/b.wav"), silence (48000), 432000);
        NoteClip a;
        a.length = 48000;
        a.notes = { { 60, 0, 24000, 0.8f } };
        const auto aId = SessionEdits::placeNoteClip (s, 1, a, 48000);
        const auto bId = SessionEdits::placeNoteClip (s, 1, a, 144000);
        engine.session.reset (s, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        view.setSnapping (false);
        Mouse mouse { view };
        Mouse::settle();
        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto laneY = [] (int track) { return (float) MultitrackView::rulerHeight + (float) (track * MultitrackView::trackHeight) + 60.0f; };
        const auto tolerance = (torq::int64) framesPerPixel * 2;
        const auto near = [tolerance] (torq::int64 p, torq::int64 q) { return std::abs (p - q) <= tolerance; };
        const auto shift = torq::ModifierKeys::shiftModifier;
        using Ids = std::vector<torq::uint32>;

        // A band from empty lane across both lanes over the first audio clip and the first note
        // clip selects both without a time range; with Shift, a band over the second note clip
        // adds it; without, it is selected alone.
        mouse.drag ({ x (10000), laneY (0) - 30.0f }, { x (100000), laneY (1) + 20.0f });
        const auto banded = view.getSelectedClips() == Ids { c1 } && view.getSelectedNoteClips() == Ids { aId } && view.getTimeSelection().isEmpty();
        mouse.drag ({ x (200000), laneY (1) + 20.0f }, { x (150000), laneY (1) - 20.0f }, shift);   // backwards, with Shift
        const auto added = view.getSelectedClips() == Ids { c1 } && view.getSelectedNoteClips() == Ids { aId, bId };
        mouse.drag ({ x (200000), laneY (1) + 20.0f }, { x (150000), laneY (1) - 20.0f });
        check (banded && added && view.getSelectedClips().empty() && view.getSelectedNoteClips() == Ids { bId },
               "tools: a drag across empty lane with the Select tool selects the clips the band crosses, audio and notes, without a time range; Shift adds them to the selection");

        // The Range tool: a drag over a clip selects a time range and moves nothing, the cursor
        // at its start, the clip selection as it was; a click sets the cursor and clears the range.
        view.setTool (Tool::range);
        mouse.drag ({ x (60000), laneY (0) }, { x (120000), laneY (0) });
        const auto range = view.getTimeSelection();
        const auto ranged = near (range.getStart(), 60000) && near (range.getEnd(), 120000) && view.getCursor() == range.getStart()
                            && engine.session.getState()->tracks[0].clips[0].position == 48000 && view.getSelectedNoteClips() == Ids { bId };
        mouse.click ({ x (300000), laneY (0) });
        check (ranged && view.getTimeSelection().isEmpty() && near (view.getCursor(), 300000) && engine.session.getState()->tracks[0].clips[0].position == 48000,
               "tools: the Range tool's drag selects a time range over the clips (" + torq::String (range.getStart()) + " to " + torq::String (range.getEnd())
                   + ") moving nothing, and its click sets the cursor");

        // The Mute tool: a click on a clip, audio or notes, mutes it; another lets it be heard again.
        view.setTool (Tool::mute);
        mouse.click ({ x (72000), laneY (0) });
        const auto mutedAudio = engine.session.getState()->tracks[0].clips[0].muted && engine.session.getUndoDescription() == "Mute Clip";
        mouse.click ({ x (72000), laneY (0) });
        const auto heardAgain = ! engine.session.getState()->tracks[0].clips[0].muted && engine.session.getUndoDescription() == "Unmute Clip";
        mouse.click ({ x (72000), laneY (1) });
        check (mutedAudio && heardAgain && engine.session.getState()->tracks[1].noteClips[0].muted && engine.session.getUndoDescription() == "Mute Notes"
                   && engine.session.getState()->tracks[0].clips[0].position == 48000 && engine.session.getState()->tracks[1].noteClips[0].position == 48000,
               "tools: the Mute tool's click mutes a clip, audio or notes, another click lets it be heard again, and nothing moves");
        view.setTool (Tool::select);
    }

    /** The tools and the toolbar: Draw, Split, Stretch and Glue on clips in the lanes, and the
        strip's buttons lit for the tool in hand, each running its command. */
    void testTrackTools (AudioEngine& engine)
    {
        using Tool = MultitrackView::Tool;

        // An audio track (clips 1-3 s and 9-10 s, so the view fits 10 s) and an instrument track
        // with note clips at 1-2 s (a note) and 3-4 s (a note and a lane).
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addInstrumentTrack();
        SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
        SessionEdits::addClip (s, 0, torq::File ("/tmp/b.wav"), silence (48000), 432000);
        NoteClip a;
        a.length = 48000;
        a.notes = { { 60, 0, 24000, 0.8f } };
        NoteClip b;
        b.length = 48000;
        b.notes = { { 64, 12000, 12000, 0.5f } };
        b.lanes = { { 1, Envelope { { { 0, 0.2f } } } } };
        const auto aId = SessionEdits::placeNoteClip (s, 1, a, 48000);
        const auto bId = SessionEdits::placeNoteClip (s, 1, b, 144000);
        engine.session.reset (s, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        view.setSnapping (false);
        Mouse mouse { view };
        Mouse::settle();
        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto laneY = [] (int track) { return (float) MultitrackView::rulerHeight + (float) (track * MultitrackView::trackHeight) + 60.0f; };
        const auto state = [&] { return engine.session.getState(); };
        const auto tolerance = (torq::int64) framesPerPixel * 2;
        const auto near = [tolerance] (torq::int64 p, torq::int64 q) { return std::abs (p - q) <= tolerance; };

        // Draw: a drag along the instrument lane makes a note clip there, selected; on the audio
        // lane nothing; below the tracks a new instrument track with the clip.
        view.setTool (Tool::draw);
        mouse.drag ({ x (240000), laneY (1) }, { x (288000), laneY (1) });
        const auto& drawn = state()->tracks[1].noteClips;
        const auto drew = drawn.size() == 3 && near (drawn[2].position, 240000) && near (drawn[2].length, 48000) && drawn[2].notes.empty()
                          && view.getSelectedNoteClip() == drawn[2].id && engine.session.getUndoDescription() == "Draw Notes";
        mouse.drag ({ x (240000), laneY (0) }, { x (288000), laneY (0) });
        const auto notOnAudio = state()->tracks.size() == 2 && state()->tracks[0].noteClips.empty() && state()->tracks[0].clips.size() == 2;
        mouse.drag ({ x (96000), laneY (2) }, { x (48000), laneY (2) });   // backwards, below the tracks
        const auto below = state()->tracks.size() == 3 && state()->tracks[2].isInstrument && state()->tracks[2].noteClips.size() == 1
                           && near (state()->tracks[2].noteClips[0].position, 48000) && near (state()->tracks[2].noteClips[0].length, 48000);
        mouse.click ({ x (300000), laneY (1) });   // a click draws nothing
        check (drew && notOnAudio && below && state()->tracks[1].noteClips.size() == 3,
               "tools: Draw makes a note clip along an instrument track's lane, a new instrument track below the tracks, nothing on an audio track or from a click");

        // Split: a click cuts the clip under it, audio or notes, where it is clicked.
        view.setTool (Tool::split);
        mouse.click ({ x (96000), laneY (0) });
        const auto& cut = state()->tracks[0].clips;
        const auto splitAudio = cut.size() == 3 && engine.session.getUndoDescription() == "Split Clip"
                                && std::count_if (cut.begin(), cut.end(), [&] (auto& c) { return near (c.position, 96000) || near (c.getEnd(), 96000); }) == 2;
        mouse.click ({ x (72000), laneY (1) });
        const auto& cutNotes = state()->tracks[1].noteClips;
        const auto splitNotes = cutNotes.size() == 4 && engine.session.getUndoDescription() == "Split Notes"
                                && std::count_if (cutNotes.begin(), cutNotes.end(), [&] (auto& c) { return near (c.position, 72000) || near (c.getEnd(), 72000); }) == 2;
        mouse.click ({ x (320000), laneY (1) });   // nothing there
        check (splitAudio && splitNotes && state()->tracks[1].noteClips.size() == 4, "tools: Split cuts the clip under a click, audio or notes, where it is clicked; a click on nothing does nothing");

        // Stretch: dragging a note clip's end scales its notes with its length; its lane too.
        view.setTool (Tool::stretch);
        mouse.drag ({ x (192000) - 2.0f, laneY (1) }, { x (216000) - 2.0f, laneY (1) });
        const auto bNow = state()->findNoteClip (bId);
        const auto* stretched = bNow.has_value() ? &state()->tracks[(size_t) bNow->first].noteClips[(size_t) bNow->second] : nullptr;
        const auto ratio = stretched != nullptr ? (double) stretched->length / 48000.0 : 0.0;
        const auto scaled = stretched != nullptr && engine.session.getUndoDescription() == "Stretch Notes" && stretched->position == 144000 && near (stretched->length, 72000)
                            && stretched->notes.size() == 1 && stretched->notes[0].start == (torq::int64) std::llround (12000.0 * ratio)
                            && stretched->notes[0].length == (torq::int64) std::llround (12000.0 * ratio);
        check (scaled, "tools: Stretch drags a note clip's end and scales its notes with it (" + torq::String (ratio, 3) + ")");

        // Glue: a click on a note clip joins it with the next one on its track.
        engine.session.reset (s, {});
        Mouse::settle();
        view.setTool (Tool::glue);
        mouse.click ({ x (60000), laneY (1) });
        const auto& glued = state()->tracks[1].noteClips;
        const auto joined = glued.size() == 1 && glued[0].id == aId && glued[0].position == 48000 && glued[0].length == 144000 && engine.session.getUndoDescription() == "Merge Notes"
                            && glued[0].notes == std::vector<ClipNote> { { 60, 0, 24000, 0.8f }, { 64, 108000, 12000, 0.5f } }
                            && glued[0].lanes.size() == 1 && glued[0].lanes[0].envelope.points == std::vector<AutomationPoint> { { 96000, 0.2f } }
                            && view.getSelectedNoteClip() == aId && view.nextNoteClip (aId) == 0;
        mouse.click ({ x (60000), laneY (1) });   // no next: nothing
        check (joined && state()->tracks[1].noteClips.size() == 1 && ! engine.session.getState()->tracks[1].noteClips.empty(),
               "tools: Glue joins a note clip with the next on its track, the second's notes and lane moved along; with no next it does nothing");

        // The toolbar: a button a tool, the one in hand lit, each running its command; the tempo
        // shown (a click runs Tempo...); Bars lit while the ruler counts bars.
        torq::ApplicationCommandManager commands;
        TrackTools strip (commands, view, engine, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 });
        torq::Array<int> ran;
        strip.run = [&ran] (int id) { ran.add (id); };
        strip.setSize (900, TrackTools::height);
        view.setTool (Tool::draw);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto lit = [&] { torq::String t; for (auto tool : { Tool::select, Tool::draw, Tool::split, Tool::stretch, Tool::glue, Tool::range, Tool::mute }) t << (strip.getToolButton (tool).getToggleState() ? "1" : "0"); return t; };
        const auto drawLit = lit();

        for (auto tool : { Tool::select, Tool::draw, Tool::split, Tool::stretch, Tool::glue, Tool::range, Tool::mute })
            strip.getToolButton (tool).triggerClick();

        strip.getTempoButton().triggerClick();
        strip.getBarsButton().triggerClick();
        strip.getSnapButton().triggerClick();
        strip.getTapButton().triggerClick();
        auto tempoSession = *state();
        tempoSession.tempo = 98.5;
        tempoSession.beatsPerBar = 3;
        engine.session.reset (tempoSession, {});
        view.setShowBars (true);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto leftToRight = strip.getToolButton (Tool::select).getX() < strip.getToolButton (Tool::draw).getX()
                                 && strip.getToolButton (Tool::glue).getRight() < strip.getToolButton (Tool::range).getX()
                                 && strip.getToolButton (Tool::range).getRight() < strip.getToolButton (Tool::mute).getX()
                                 && strip.getToolButton (Tool::mute).getRight() < strip.getTempoButton().getX() && strip.getTempoButton().getRight() < strip.getBarsButton().getX();
        check (drawLit == "0100000" && ran == torq::Array<int> { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } && leftToRight && strip.getTempoButton().getButtonText() == "98.5 bpm, 3/4"
                   && strip.getBarsButton().getToggleState() && TrackTools::tempoText (120.0, 4) == "120 bpm, 4/4" && TrackTools::hintFor (Tool::draw).startsWith ("Draw:"),
               "toolbar: a button a tool, left to right, the one in hand lit, each running its command, then the tempo (" + strip.getTempoButton().getButtonText() + ") and Bars, lit while the ruler counts bars");

        // The grid box sets the view's grid and says so; the locators show the loop in bars and
        // move it when one is typed (with no loop, the other end a bar away).
        torq::Array<int> kept;
        strip.onGridSize = [&kept] (MultitrackView::GridSize g) { kept.add ((int) g); };
        strip.getGridBox().setSelectedId ((int) MultitrackView::GridSize::sixteenth + 1, torq::sendNotificationSync);
        const auto gridSet = view.getGridSize() == MultitrackView::GridSize::sixteenth && kept == torq::Array<int> { (int) MultitrackView::GridSize::sixteenth }
                             && strip.getGridBox().isEnabled();
        const auto tempoState = state();   // kept: the map refers to its tempo changes
        const auto map = tempoState->tempoMap();
        const auto noLoop = strip.getLoopStartField().getText() == "-";
        strip.getLoopStartField().setText ("3.1.1.0", torq::sendNotificationSync);
        const auto fromStart = state()->loop == torq::Range<torq::int64> (map.barFrame (2), map.barFrame (3));
        strip.getLoopEndField().setText (" 5 ", torq::sendNotificationSync);
        const auto toEnd = state()->loop == torq::Range<torq::int64> (map.barFrame (2), map.barFrame (4));
        strip.getLoopEndField().setText ("2.1", torq::sendNotificationSync);       // before the start: refused
        strip.getLoopStartField().setText ("4.9.1.0", torq::sendNotificationSync); // no ninth beat in 3/4: refused
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto refused = state()->loop == torq::Range<torq::int64> (map.barFrame (2), map.barFrame (4));
        const auto shown = strip.getLoopStartField().getText() == "3.1.1.0" && strip.getLoopEndField().getText() == "5.1.1.0";
        const auto sixteenth = map.frameAtBeatPosition (6.25);
        const auto text = Metronome::positionText (map, sixteenth + 1) == "3.1.2.0" && Metronome::positionText (map, 0) == "1.1.1.0"
                          && Metronome::parsePosition (map, "3.1.2.0") == sixteenth && Metronome::parsePosition (map, "3. 1. 2. 60") == map.frameAtBeatPosition (6.375)
                          && ! Metronome::parsePosition (map, "0.1").has_value() && ! Metronome::parsePosition (map, "1.1.5").has_value()
                          && ! Metronome::parsePosition (map, "1.1.1.120").has_value() && ! Metronome::parsePosition (map, "x").has_value();
        check (gridSet && noLoop && fromStart && toEnd && refused && shown && text,
               "toolbar: the grid box sets the snap grid; the loop locators show it in bars (" + strip.getLoopStartField().getText() + " to "
                   + strip.getLoopEndField().getText() + ") and move it when typed, refusing what isn't a place after the start");

        view.setGridSize (MultitrackView::GridSize::automatic);
        view.setTool (Tool::select);
        view.setShowBars (false);
        engine.session.reset ({}, {});
        Mouse::settle();
    }
}

namespace
{
    /** The loop, as Cubase's cycle: drawn, sized and moved along the top of the ruler (snapping to
        the beats in bars and beats), set from the selection, kept with the session, and never an
        undo step: an undo or redo leaves it, and Bars and Beats, as they are. */
    void testLoop (AudioEngine& engine)
    {
        constexpr double r = 48000.0;
        SessionState s;
        s.sampleRate = r;
        s.addTrack();
        SessionEdits::addClip (s, 0, torq::File ("/tmp/loop.wav"), silence (480000), 0);
        engine.session.reset (s, {});
        MultitrackView view (engine);
        view.setSize (1200, MultitrackView::rulerHeight + 2 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        Mouse mouse { view };
        Mouse::settle();
        const auto state = [&engine] { return engine.session.getState(); };
        // zoomToFit shows the 10 s and a 5% margin across the lanes.
        const auto lanes = 1200.0 - MultitrackView::headerWidth - 12.0;
        const auto x = [lanes] (double seconds) { return (float) (MultitrackView::headerWidth + seconds / (10.0 * 1.05) * lanes); };
        const auto onBeat = [] (torq::int64 f) { return f % 24000 == 0; };   // 120 a minute: a beat each 0.5 s
        const float y = 3.0f;

        view.setShowBars (true);
        const auto barsKept = state()->barsAndBeats && view.isShowingBars() && ! engine.session.canUndo() && engine.session.isDirty();

        // Counting in bars the ends go onto the grid, however far from a line the mouse is (as in Cubase).
        mouse.drag ({ x (1.22), y }, { x (3.2), y });
        const auto drawn = view.getLoop();
        const auto drawnOk = drawn == state()->loop && onBeat (drawn.getStart()) && onBeat (drawn.getEnd())
                             && std::abs (drawn.getStart() - 48000) <= 24000 && std::abs (drawn.getEnd() - 144000) <= 24000 && ! engine.session.canUndo();

        const auto edgeCursor = mouse.cursorAt ({ x ((double) drawn.getEnd() / r), y }) == torq::MouseCursor (torq::MouseCursor::LeftRightResizeCursor);
        mouse.drag ({ x ((double) drawn.getEnd() / r), y }, { x (5.01), y });
        const auto sized = state()->loop.getStart() == drawn.getStart() && onBeat (state()->loop.getEnd()) && std::abs (state()->loop.getEnd() - 240000) <= 24000;

        const auto before = state()->loop;
        const auto middle = (double) (before.getStart() + before.getLength() / 2) / r;
        mouse.drag ({ x (middle), y }, { x (middle + 1.0), y });
        const auto moved = state()->loop.getLength() == before.getLength() && onBeat (state()->loop.getStart())
                           && std::abs (state()->loop.getStart() - (before.getStart() + 48000)) <= 24000;

        const auto kept = state()->loop;
        mouse.click ({ x (8.0), y });
        const auto clickKeeps = state()->loop == kept;

        // A grid of sixteenths holds at this zoom: a new loop's ends go onto it, not only onto beats.
        view.setGridSize (MultitrackView::GridSize::sixteenth);
        mouse.drag ({ x (6.07), y }, { x (7.19), y });
        const auto sixteenths = state()->loop;
        const auto onSixteenths = sixteenths != kept && sixteenths.getStart() % 6000 == 0 && sixteenths.getEnd() % 6000 == 0
                                  && (! onBeat (sixteenths.getStart()) || ! onBeat (sixteenths.getEnd()))
                                  && view.snapGrid().division == 4 && view.snapGrid().bars == 0;
        view.setGridSize (MultitrackView::GridSize::automatic);

        // An edit, then a new loop: undo and redo change the edit, not the loop or the bars.
        auto next = *state();
        SessionEdits::setTempo (next, 90.0, 3);
        engine.session.apply (next, "Tempo");
        view.setTimeSelection ({ 96000, 192000 });
        const auto fromSelection = view.setLoopFromSelection() && state()->loop == torq::Range<torq::int64> (96000, 192000);
        engine.session.undo();
        const auto undoKeeps = torq::exactlyEqual (state()->tempo, 120.0) && state()->loop == torq::Range<torq::int64> (96000, 192000) && state()->barsAndBeats;
        engine.session.redo();
        const auto redoKeeps = torq::exactlyEqual (state()->tempo, 90.0) && state()->loop == torq::Range<torq::int64> (96000, 192000)
                               && engine.session.getHistory().size() == 2;

        // Kept in the file.
        const auto file = torq::File::createTempFile (".tqsession");
        torq::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto plain = *state();
        plain.tracks.clear();
        const auto saveError = SessionFile::save (plain, file);
        const auto loaded = SessionFile::load (file, formats);
        plain.loop = {};
        plain.barsAndBeats = false;
        const auto saveError2 = SessionFile::save (plain, file);
        const auto loadedOff = SessionFile::load (file, formats);
        file.deleteFile();
        const auto filed = saveError.isEmpty() && saveError2.isEmpty() && loaded.state.loop == torq::Range<torq::int64> (96000, 192000) && loaded.state.barsAndBeats
                           && loadedOff.state.loop.isEmpty() && ! loadedOff.state.barsAndBeats;

        view.clearLoop();
        const auto cleared = state()->loop.isEmpty() && engine.session.getHistory().size() == 2;
        view.setShowBars (false);

        check (barsKept && drawnOk && edgeCursor && sized && moved && clickKeeps && onSixteenths,
               "loop: Bars and Beats kept with the session, not an undo step; a loop drawn along the top of the ruler snaps to the beats, or with a 1/16 grid to sixteenths ("
                   + torq::String ((double) drawn.getStart() / r, 2) + " s to " + torq::String ((double) drawn.getEnd() / r, 2)
                   + " s), its end dragged, the whole moved, a click beside it changing nothing, none of it an undo step");
        check (fromSelection && undoKeeps && redoKeeps && filed && cleared,
               "loop: set from the time range; an undo and a redo leave the loop and the bars as they are; kept in the session file, and cleared");
    }

    /** A new session counts in bars and beats, and the lanes draw the grid plainly in the Dark,
        Light and High Contrast themes: a bar's line strongest, then a beat's, then the lines
        between beats. In time they draw the ruler's ticks, so the lanes are never bare. */
    void testLaneGrid (AudioEngine& engine)
    {
        const Session fresh;
        const auto newInBars = SessionState::newEmpty (44100.0).barsAndBeats && torq::exactlyEqual (SessionState::newEmpty (44100.0).sampleRate, 44100.0)
                               && fresh.getState()->barsAndBeats && ! SessionState().barsAndBeats;

        // An empty track over one with a clip, 10 s at 120 a minute in 4/4, eighths on the grid.
        auto s = SessionState::newEmpty (rate);
        s.addTrack();
        s.addTrack();
        SessionEdits::addClip (s, 1, torq::File ("/tmp/grid.wav"), silence (480000), 0);
        engine.session.reset (s, {});
        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 2 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        view.setGridSize (MultitrackView::GridSize::eighth);
        Mouse::settle();

        const auto grid = view.laneGrid();
        const auto count = [&grid] (MultitrackView::GridLine kind)
        {
            return (int) std::count_if (grid.begin(), grid.end(), [kind] (auto& l) { return l.second == kind; });
        };
        // The first line of a kind past the start, where the edit cursor is drawn.
        const auto first = [&grid] (MultitrackView::GridLine kind)
        {
            return std::find_if (grid.begin(), grid.end(), [kind] (auto& l) { return l.second == kind && l.first > (float) MultitrackView::headerWidth + 20.0f; })->first;
        };
        // 10.5 s shown: 5 or 6 bars, 3 more beats in each, a line between each two beats.
        const auto lines = count (MultitrackView::GridLine::bar) >= 5 && count (MultitrackView::GridLine::beat) >= 15
                           && count (MultitrackView::GridLine::division) >= 20 && count (MultitrackView::GridLine::time) == 0;

        // On a 2x render, each kind of line against the empty lane beside it.
        const auto before = Theme::current();
        const auto y = 2 * (MultitrackView::rulerHeight + MultitrackView::trackHeight / 2);
        auto plain = true;
        torq::String contrasts;

        for (const auto* name : { "Dark", "Light", "High Contrast" })
        {
            Theme::apply (Theme::make (name, "Blue"));
            const auto image = view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f);
            const auto against = [&] (MultitrackView::GridLine kind)
            {
                const auto x = (int) first (kind);
                return Theme::contrast (image.getPixelAt (2 * x, y), image.getPixelAt (2 * x + 10, y));
            };
            const auto bar = against (MultitrackView::GridLine::bar), beat = against (MultitrackView::GridLine::beat),
                       division = against (MultitrackView::GridLine::division);
            plain = plain && bar >= 1.8 && beat >= 1.3 && division >= 1.1 && bar > beat && beat > division;
            contrasts << name << " " << torq::String (bar, 2) << "/" << torq::String (beat, 2) << "/" << torq::String (division, 2) << "; ";
        }

        Theme::apply (before);

        // In time, the ruler's ticks.
        view.setShowBars (false);
        const auto timeGrid = view.laneGrid();
        const auto ticks = timeGrid.size() >= 5
                           && std::all_of (timeGrid.begin(), timeGrid.end(), [] (auto& l) { return l.second == MultitrackView::GridLine::time; });
        const auto image = view.createComponentSnapshot (view.getLocalBounds(), true, 2.0f);
        const auto tickX = (int) timeGrid[1].first;
        const auto tickContrast = Theme::contrast (image.getPixelAt (2 * tickX, y), image.getPixelAt (2 * tickX + 10, y));
        view.setGridSize (MultitrackView::GridSize::automatic);

        check (newInBars, "grid: a new session counts in bars and beats; a state built in code, or a file without the setting, in time");
        check (lines && plain, "grid: the lanes draw bars, beats and the lines between, bars strongest, plainly in each theme (contrast bar/beat/between: " + contrasts + ")");
        check (ticks && tickContrast >= 1.2, "grid: in time the lanes draw the ruler's ticks (contrast " + torq::String (tickContrast, 2) + ")");
    }

    void testListWidth (AudioEngine& engine)
    {
        // The edge between the track list and the lanes drags the list wider (the headers and the
        // lanes follow), within its limits; the width is reported once the drag ends.
        SessionState s;
        s.sampleRate = 48000.0;
        s.addTrack();
        engine.session.reset (s, {});
        MultitrackView view (engine);
        view.setSize (1200, MultitrackView::rulerHeight + 2 * MultitrackView::trackHeight + 12);
        int reported = -1;
        view.onListWidthChanged = [&reported] (int w) { reported = w; };
        Mouse mouse { view };
        Mouse::settle();
        const auto edgeY = (float) (MultitrackView::rulerHeight + 20);
        const auto resizeCursor = mouse.cursorAt ({ (float) MultitrackView::headerWidth + 1.0f, edgeY })
                                  == torq::MouseCursor (torq::MouseCursor::LeftRightResizeCursor);
        mouse.drag ({ (float) MultitrackView::headerWidth + 1.0f, edgeY }, { 340.0f, edgeY });
        const auto widened = view.getListWidth() == 340 && reported == 340;
        mouse.drag ({ 341.0f, edgeY }, { 2000.0f, edgeY });
        const auto widest = view.getListWidth();
        view.setListWidth (10);
        const auto narrowest = view.getListWidth();

        check (resizeCursor && widened && widest == MultitrackView::maxListWidth && narrowest == MultitrackView::headerWidth,
               "multitrack: the track list's edge shows a resize pointer and drags the list wider (to 340 px, "
               "reported at the end), up to " + torq::String (widest) + " px and down to " + torq::String (narrowest));
    }
    /** Splitting several clips at once: Split Clip cuts every selected clip the cursor crosses,
        Split All Tracks every clip under it on every track (locked ones left whole), and the
        Split tool does that with Shift, each as one undo step. */
    /** Take lanes: Show Takes opens a row per take under the track, moving the tracks below
        down; a drag across a take lane comps that range, as one step; a take's name plays it
        throughout. */
    void testTakeLanes (AudioEngine& engine)
    {
        SessionState initial;
        initial.sampleRate = rate;
        initial.addTrack();
        initial.addTrack();
        const auto takes = SessionEdits::recordTakes (initial, 0, torq::File ("/tmp/takes.wav"), silence (288000), 48000, 96000, { 0, 96000, 192000 });
        const auto plain = SessionEdits::addClip (initial, 1, torq::File ("/tmp/b.wav"), silence (96000), 48000);
        const auto trackId = initial.tracks[0].id;
        engine.session.reset (initial, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 6 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        view.setSnapping (false);
        Mouse mouse { view };
        Mouse::settle();

        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto lane = MultitrackView::trackHeight / 2;
        const auto takeY = [&] (int take) { return (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight + take * lane + lane / 2 + 4); };
        const auto& clip = [&]() -> const SessionClip& { return engine.session.getState()->tracks[0].clips[0]; };

        view.setTakeLanesShown (trackId, true);
        mouse.click ({ x (60000), (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight + 3 * lane + 60) });
        check (view.areTakeLanesShown (trackId) && view.getSelectedClip() == plain, "take lanes: shown, they move the track below down by three lanes");

        mouse.drag ({ x (72000), takeY (0) }, { x (96000), takeY (0) });
        const auto from = clip().takeZeroFrame (72000), to = clip().takeZeroFrame (96000);
        check (clip().comp.size() == 3 && clip().takeAt ((from + to) / 2) == 0 && clip().takeAt (to + (torq::int64) framesPerPixel) == 2 && std::abs (clip().comp[1].from - from) <= (torq::int64) framesPerPixel
                   && std::abs (clip().comp[2].from - to) <= (torq::int64) framesPerPixel && engine.session.getUndoDescription() == "Comp Take 1"
                   && view.getSelectedClip() == takes,
               "take lanes: a drag across take 1's lane comps that range of it into the clip, as one step");

        mouse.click ({ x (48000) + 20.0f, takeY (1) - (float) lane / 2.0f + 8.0f });
        check (clip().comp.empty() && clip().activeTake == 1 && engine.session.getUndoDescription() == "Choose Take 2",
               "take lanes: clicking take 2's name plays it throughout");

        view.setTakeLanesShown (trackId, false);
        mouse.click ({ x (60000), (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight + 60) });
        check (view.getSelectedClip() == plain, "take lanes: hidden, the track below moves back up");
    }

    void testArrangerStrip (AudioEngine& engine)
    {
        SessionState initial;
        initial.sampleRate = rate;
        initial.addTrack();
        SessionEdits::addClip (initial, 0, torq::File ("/tmp/a.wav"), silence (96000), 0);
        engine.session.reset (initial, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 2 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        view.setSnapping (false);
        Mouse mouse { view };
        Mouse::settle();

        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto stripY = (float) (MultitrackView::arrangerTop + MultitrackView::arrangerHeight / 2);
        const auto near = [&] (torq::int64 a, torq::int64 b) { return std::abs (a - b) <= (torq::int64) framesPerPixel; };
        const auto& sections = [&]() -> const std::vector<ArrangerSection>& { return engine.session.getState()->sections; };

        mouse.drag ({ x (48000), stripY }, { x (144000), stripY });
        check (sections().size() == 1 && near (sections()[0].start, 48000) && near (sections()[0].getEnd(), 144000) && engine.session.getUndoDescription() == "Add Section",
               "arranger strip: a drag across an empty part of it draws a section, as one step");

        const auto id = sections()[0].id;
        const auto start = sections()[0].start, length = sections()[0].length;
        mouse.drag ({ x (start + length / 2), stripY }, { x (start + length / 2 + 2 * length), stripY });
        check (sections().size() == 1 && sections()[0].id == id && near (sections()[0].start, start + length) && sections()[0].length == length
                   && engine.session.getUndoDescription() == "Move Section",
               "arranger strip: dragging a section moves it; the gap it left closes");

        const auto moved = sections()[0].start;
        mouse.drag ({ x (moved + length / 2), stripY }, { x (moved + length / 2 + length + 4800), stripY }, torq::ModifierKeys::altModifier);
        check (sections().size() == 2 && sections()[0].id == id && sections()[0].start == moved && near (sections()[1].start, moved + length + 4800)
                   && engine.session.getUndoDescription() == "Copy Section",
               "arranger strip: Alt-dragging a section copies it, and it stays");

        const auto end = sections()[1].getEnd();
        mouse.drag ({ x (end) - 2.0f, stripY }, { x (end + 48000), stripY });
        check (sections().size() == 2 && near (sections()[1].getEnd(), end + 48000) && engine.session.getUndoDescription() == "Size Section",
               "arranger strip: dragging a section's end edge sizes it");

        engine.session.undo();
        engine.session.undo();
        engine.session.undo();
        check (sections().size() == 1 && sections()[0].start == start, "arranger strip: each drag undoes on its own");
    }

    void testSplitting (AudioEngine& engine)
    {
        SessionState initial;
        initial.sampleRate = rate;
        initial.addTrack();
        initial.addTrack();
        initial.addTrack();
        SessionEdits::addClip (initial, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
        SessionEdits::addClip (initial, 1, torq::File ("/tmp/b.wav"), silence (96000), 48000);
        SessionEdits::addClip (initial, 2, torq::File ("/tmp/c.wav"), silence (96000), 48000);
        engine.session.reset (initial, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 4 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        Mouse mouse { view };
        Mouse::settle();

        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto bodyY = [] (int track) { return (float) (MultitrackView::rulerHeight + track * MultitrackView::trackHeight + 60); };
        const auto starts = [&] (int track)
        {
            std::vector<torq::int64> v;

            for (const auto& c : engine.session.getState()->tracks[(size_t) track].clips)
                v.push_back (c.position);

            std::sort (v.begin(), v.end());
            return v;
        };
        const std::vector<torq::int64> whole { 48000 }, cut { 48000, 96000 };

        mouse.click ({ x (60000), bodyY (0) });
        mouse.click ({ x (60000), bodyY (1) }, torq::ModifierKeys::shiftModifier);
        view.setCursor (96000);
        view.splitSelectedClip();
        check (starts (0) == cut && starts (1) == cut && starts (2) == whole && engine.session.getUndoDescription() == "Split Clips",
               "split: Split Clip cuts both selected clips at the cursor, as one step, and leaves the third");

        engine.session.undo();
        Mouse::settle();
        auto locked = *engine.session.getState();
        SessionEdits::setClipLocked (locked, locked.tracks[1].clips[0].id, true);
        engine.session.apply (std::move (locked), "Lock Clip");
        Mouse::settle();
        check (view.splitAllTracksAtCursor() && starts (0) == cut && starts (1) == whole && starts (2) == cut
                   && engine.session.getUndoDescription() == "Split All Tracks",
               "split: Split All Tracks cuts every track's clip under the cursor but the locked one");
        engine.session.undo();
        Mouse::settle();
        view.setCursor (0);
        check (! view.splitAllTracksAtCursor() && engine.session.getUndoDescription() == "Lock Clip", "split: with no clip under the cursor nothing is split");

        view.setSnapping (false);
        view.setTool (MultitrackView::Tool::split);
        mouse.click ({ x (120000), bodyY (2) }, torq::ModifierKeys::shiftModifier);
        const auto at = engine.session.getState()->tracks[0].clips.size() == 2 ? starts (0)[1] : -1;
        check (starts (0).size() == 2 && starts (2).size() == 2 && starts (2)[1] == at && starts (1) == whole && std::abs (at - 120000) <= (torq::int64) framesPerPixel,
               "split: a Shift-click with the Split tool cuts every track there (at " + torq::String (at) + ")");
        view.setTool (MultitrackView::Tool::select);
        view.setSnapping (true);
    }

    /** Ripple: deleting a clip with Ripple Track closes its gap on its own track (clips and
        envelope after it move back, other tracks and markers stay); with Ripple All Tracks the
        time leaves the whole session, unless another track still plays over it; off, nothing
        moves. Cutting ripples the same way. */
    void testRipple (AudioEngine& engine)
    {
        // Track 0: A 0-1 s, B 1-2 s, C 3-4 s. Track 1: D 3-4 s. A marker at 3 s, a volume point at 3.5 s on track 0.
        SessionState initial;
        initial.sampleRate = rate;
        initial.addTrack();
        initial.addTrack();
        SessionEdits::addClip (initial, 0, torq::File ("/tmp/a.wav"), silence (48000), 0);
        SessionEdits::addClip (initial, 0, torq::File ("/tmp/b.wav"), silence (48000), 48000);
        SessionEdits::addClip (initial, 0, torq::File ("/tmp/c.wav"), silence (48000), 144000);
        SessionEdits::addClip (initial, 1, torq::File ("/tmp/d.wav"), silence (48000), 144000);
        initial.markers = { { 144000, 0, "Here" } };
        initial.tracks[0].volumeEnvelope.points = { { 168000, -6.0f } };
        engine.session.reset (initial, {});

        MultitrackView view (engine);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        view.zoomToFit();
        Mouse mouse { view };
        Mouse::settle();

        const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;   // zoomToFit shows at least 10 s
        const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
        const auto bodyY = (float) (MultitrackView::rulerHeight + 60);
        const auto starts = [&] (int track)
        {
            std::vector<torq::int64> v;

            for (const auto& c : engine.session.getState()->tracks[(size_t) track].clips)
                v.push_back (c.position);

            std::sort (v.begin(), v.end());
            return v;
        };
        const auto state = [&] { return engine.session.getState(); };

        // B, the middle clip of track 0, is deleted each time.
        const auto deleteB = [&] (SessionEdits::Ripple r)
        {
            view.setRipple (r);
            mouse.click ({ x (72000), bodyY });
            view.deleteSelectedClip();
        };

        deleteB (SessionEdits::Ripple::off);
        check (starts (0) == std::vector<torq::int64> { 0, 144000 } && starts (1) == std::vector<torq::int64> { 144000 }, "ripple: off, deleting a clip leaves the gap");
        engine.session.undo();
        Mouse::settle();

        deleteB (SessionEdits::Ripple::track);
        check (starts (0) == std::vector<torq::int64> { 0, 96000 } && starts (1) == std::vector<torq::int64> { 144000 }
                   && state()->markers[0].start == 144000 && state()->tracks[0].volumeEnvelope.points.back().frame == 120000,
               "ripple: Ripple Track moves the clips and envelope after it on its track back by its length, and nothing else");
        engine.session.undo();
        Mouse::settle();

        deleteB (SessionEdits::Ripple::allTracks);
        check (starts (0) == std::vector<torq::int64> { 0, 96000 } && starts (1) == std::vector<torq::int64> { 96000 } && state()->markers[0].start == 96000,
               "ripple: Ripple All Tracks takes its time out of the session, other tracks and markers too");
        engine.session.undo();
        Mouse::settle();

        // With D moved over B's time on track 1, that time isn't empty on every track: nothing closes.
        auto covered = *state();
        covered.tracks[1].clips[0].position = 48000;
        engine.session.apply (std::move (covered), "Move Clip");
        Mouse::settle();
        deleteB (SessionEdits::Ripple::allTracks);
        check (starts (0) == std::vector<torq::int64> { 0, 144000 } && starts (1) == std::vector<torq::int64> { 48000 },
               "ripple: Ripple All Tracks leaves time another track still plays over");
        engine.session.undo();
        engine.session.undo();
        Mouse::settle();

        view.setRipple (SessionEdits::Ripple::track);
        mouse.click ({ x (72000), bodyY });
        view.cutSelectedClip();
        check (starts (0) == std::vector<torq::int64> { 0, 96000 } && engine.session.getUndoDescription() == "Cut Clip", "ripple: cutting a clip ripples too");
        engine.session.undo();
        Mouse::settle();

        // A time range drawn with the Range tool over the middle of B (1.25 s to 1.75 s), where
        // track 1 has nothing: Delete and Cut act on it, as the ripple setting says.
        view.setSnapping (false);
        const auto drawRange = [&]
        {
            view.setTool (MultitrackView::Tool::range);
            mouse.drag ({ x (60000), bodyY }, { x (84000), bodyY });
            view.setTool (MultitrackView::Tool::select);
            return view.hasRangeForEdits();
        };
        const auto range = [&] { return view.getTimeSelection(); };

        auto drawn = drawRange();
        const auto cut = range();   // where the drag landed, to the pixel
        const auto len = cut.getLength();
        view.setRipple (SessionEdits::Ripple::off);
        const auto offDeleted = view.deleteRange (false) && starts (0) == std::vector<torq::int64> { 0, 48000, cut.getEnd(), 144000 }
                             && starts (1) == std::vector<torq::int64> { 144000 } && engine.session.getUndoDescription() == "Delete Range"
                             && range() == cut;
        engine.session.undo();
        Mouse::settle();

        view.setRipple (SessionEdits::Ripple::track);
        const auto trackDeleted = view.deleteRange (false) && starts (0) == std::vector<torq::int64> { 0, 48000, cut.getStart(), 144000 - len }
                               && starts (1) == std::vector<torq::int64> { 144000 } && state()->markers[0].start == 144000
                               && range().isEmpty() && ! view.hasRangeForEdits();
        engine.session.undo();
        Mouse::settle();

        drawn = drawRange() && drawn && range() == cut;
        view.setRipple (SessionEdits::Ripple::allTracks);
        const auto allDeleted = view.deleteRange (false) && starts (0) == std::vector<torq::int64> { 0, 48000, cut.getStart(), 144000 - len }
                             && starts (1) == std::vector<torq::int64> { 144000 - len } && state()->markers[0].start == 144000 - len;
        engine.session.undo();
        Mouse::settle();

        drawn = drawRange() && drawn;
        view.setRipple (SessionEdits::Ripple::track);
        const auto cutRange = view.deleteRange (true) && starts (0) == std::vector<torq::int64> { 0, 48000, cut.getStart(), 144000 - len }
                           && engine.session.getUndoDescription() == "Cut Range" && view.canPaste();
        engine.session.undo();
        Mouse::settle();

        // A click on a clip turns Delete back to the clips; a range with nothing in it deletes nothing.
        drawn = drawRange() && drawn;
        mouse.click ({ x (24000), bodyY });
        const auto clickDrops = ! view.hasRangeForEdits();
        view.setTool (MultitrackView::Tool::range);
        mouse.drag ({ x (400000), bodyY }, { x (420000), bodyY });
        view.setTool (MultitrackView::Tool::select);
        const auto emptyRange = view.hasRangeForEdits() && ! view.deleteRange (false) && ! view.copyRange();
        view.setSnapping (true);

        check (drawn && offDeleted && trackDeleted && allDeleted && cutRange && clickDrops && emptyRange,
               "ripple: Delete and Cut on a time range follow the setting (off leaves the gap, Ripple Track closes it on the "
               "tracks it cut, Ripple All Tracks takes it out of the session, markers too); Cut copies it for Paste; a click "
               "on a clip turns them back to clips");

        // Envelopes show themselves: track 0 has volume automation, track 1 none. Hiding one in
        // the A menu keeps it hidden.
        const auto id0 = state()->tracks[0].id, id1 = state()->tracks[1].id;
        const auto autoShown = view.getShownEnvelope (id0) == std::optional<AutomationTarget> (AutomationParameter::volume)
                            && ! view.getShownEnvelope (id1).has_value();
        view.showEnvelope (id0, std::nullopt);
        const auto staysHidden = ! view.getShownEnvelope (id0).has_value();
        view.showEnvelope (id0, AutomationParameter::pan);
        const auto chosen = view.getShownEnvelope (id0) == std::optional<AutomationTarget> (AutomationParameter::pan);
        // An envelope left by an effect no longer on the track (a removed effect, a swapped
        // instrument) drives nothing: it neither shows itself nor counts as automation.
        auto leftOver = *state();
        SessionEdits::setEnvelope (leftOver, id1, AutomationTarget::effect (987654, "level"), Envelope { { { 0, 0.5f } } });
        engine.session.apply (std::move (leftOver), "Envelope");
        Mouse::settle();
        const auto orphanIgnored = ! state()->tracks[1].effectEnvelopes.empty() && ! view.getShownEnvelope (id1).has_value()
                                && ! view.hasLiveAutomation (state()->tracks[1]) && view.hasLiveAutomation (state()->tracks[0]);
        engine.session.undo();
        Mouse::settle();

        check (autoShown && staysHidden && chosen && orphanIgnored,
               "envelopes: a track with automation shows its envelope without asking, one without shows none, and hiding it keeps it "
               "hidden; an envelope of an effect no longer on the track neither shows nor lights the A button");

        view.setRipple (SessionEdits::Ripple::off);
    }

}

void runMultitrackViewTests (AudioEngine& engine)
{
    testRipple (engine);
    testTakeLanes (engine);
    testArrangerStrip (engine);
    testSplitting (engine);
    testTrackTools (engine);
    testListWidth (engine);
    testLoop (engine);
    testLaneGrid (engine);
    testNoteClipSelection (engine);
    testRangeAndRubberBand (engine);
    // Two clips on one track: A from 1 s to 3 s, B from 5 s to 6 s, in a 10 s view.
    SessionState initial;
    initial.sampleRate = rate;
    auto& track = initial.addTrack();
    SessionEdits::addClip (initial, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
    SessionEdits::addClip (initial, 0, torq::File ("/tmp/b.wav"), silence (48000), 240000);
    const auto trackId = track.id;
    const auto clipA = initial.tracks[0].clips[0].id, clipB = initial.tracks[0].clips[1].id;
    engine.session.reset (initial, {});

    MultitrackView view (engine);
    view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
    view.zoomToFit();
    Mouse mouse { view };
    Mouse::settle();

    // zoomToFit shows 10 s and a 5% margin across the timeline.
    const auto framesPerPixel = rate * 10.0 * 1.05 / timelineWidth;
    const auto x = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) ((double) frame / framesPerPixel); };
    const auto handleY = (float) MultitrackView::rulerHeight + 3.0f + 8.0f;     // the fade handles, in each clip's title bar
    const auto bodyY = (float) MultitrackView::rulerHeight + 60.0f;
    const auto clip = [&] (torq::uint32 id) -> const SessionClip&
    {
        const auto where = engine.session.getState()->findClip (id);
        return engine.session.getState()->tracks[(size_t) where->first].clips[(size_t) where->second];
    };

    // Drag A's fade-in handle half way along it: nothing to snap to there.
    mouse.drag ({ x (48000) + 4.0f, handleY }, { x (48000 + 48000), handleY });
    const auto fadeIn = clip (clipA).fadeIn;
    check (std::abs (fadeIn - 48000) <= (torq::int64) framesPerPixel && engine.session.getUndoDescription() == "Clip Fade In",
           "view: dragging a clip's fade-in handle sets its fade in (" + torq::String (fadeIn) + " frames, 48000 wanted)");

    // Drag A's fade-out handle to 3 px past the cursor at 2.5 s: it snaps to the cursor exactly.
    view.setCursor (120000);
    mouse.drag ({ x (144000) - 4.0f, handleY }, { x (120000) + 3.0f, handleY });
    check (clip (clipA).fadeOut == 24000 && clip (clipA).fadeIn == fadeIn,
           "view: a fade-out handle dragged near the cursor snaps to it (" + torq::String (clip (clipA).fadeOut) + " frames, 24000 wanted)");

    // Move B so that its start comes 3 px after A's end: with snapping it butts up exactly.
    const auto grab = torq::Point<float> (x (260000), bodyY);
    const auto offset = x (144000) + 3.0f - x (240000);
    mouse.drag (grab, grab.translated (offset, 0.0f));
    check (clip (clipB).position == 144000 && engine.session.getUndoDescription() == "Move Clip",
           "view: a clip moved near another's end snaps to it (start " + torq::String (clip (clipB).position) + ", 144000 wanted)");

    engine.session.undo();
    Mouse::settle();
    view.setSnapping (false);
    mouse.drag (grab, grab.translated (offset, 0.0f));
    check (clip (clipB).position != 144000 && std::abs (clip (clipB).position - 144000) < 4 * (torq::int64) framesPerPixel,
           "view: with snapping off it lands where it is dropped (start " + torq::String (clip (clipB).position) + ")");
    view.setSnapping (true);
    engine.session.undo();
    Mouse::settle();

    // Option-drag copies B: B stays, the copy lands where it is dropped and is selected, in one
    // undo step. Option pressed during the drag copies too.
    {
        const auto copyCursor = mouse.cursorAt (grab, torq::ModifierKeys::altModifier) == torq::MouseCursor (torq::MouseCursor::CopyingCursor)
                             && mouse.cursorAt (grab) == torq::MouseCursor (torq::MouseCursor::DraggingHandCursor);
        const auto copyTrack = engine.session.getState()->findClip (clipB)->first;
        const auto clipsOnTrack = [&] { return engine.session.getState()->tracks[(size_t) copyTrack].clips.size(); };
        const auto before = clipsOnTrack();
        const auto to = grab.translated (x (400000) - x (240000), 0.0f);
        view.setSnapping (false);
        mouse.drag (grab, to, torq::ModifierKeys::altModifier);
        const auto& copy = engine.session.getState()->tracks[(size_t) copyTrack].clips.back();
        const auto copied = clipsOnTrack() == before + 1 && clip (clipB).position == 240000 && copy.id != clipB
                         && std::abs (copy.position - 400000) < 4 * (torq::int64) framesPerPixel && copy.length == clip (clipB).length
                         && view.isClipSelected (copy.id) && ! view.isClipSelected (clipB)
                         && engine.session.getUndoDescription() == "Copy Clip";
        engine.session.undo();
        Mouse::settle();
        const auto undone = clipsOnTrack() == before && clip (clipB).position == 240000;

        // Option pressed only once the drag is under way.
        const auto held = torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier);
        view.mouseDown (mouse.event (grab, grab, held, false));
        view.mouseDrag (mouse.event (grab.translated (20.0f, 0.0f), grab, held, true));
        view.mouseDrag (mouse.event (to, grab, held.withFlags (torq::ModifierKeys::altModifier), true));
        view.mouseUp (mouse.event (to, grab, {}, true));
        Mouse::settle();
        const auto lateOption = clipsOnTrack() == before + 1 && clip (clipB).position == 240000;
        engine.session.undo();
        Mouse::settle();
        view.setSnapping (true);
        mouse.click (grab);

        check (copyCursor && copied && undone && lateOption,
               "view: Option-dragging a clip copies it (Option over a clip shows the copy cursor; the original stays, the copy is "
               "selected and one undo removes it; Option pressed mid-drag copies too)");
    }

    // Move B over A's end, snapping its start to the cursor at 2.5 s: they crossfade over the
    // 0.5 s they share. With crossfading off, the fades stay as they were.
    auto noFadeOut = *engine.session.getState();
    SessionEdits::setClipFades (noFadeOut, clipA, fadeIn, 0);
    engine.session.apply (std::move (noFadeOut), "Clip Fade Out");
    Mouse::settle();
    const auto overlapOffset = x (120000) + 3.0f - x (240000);
    mouse.drag (grab, grab.translated (overlapOffset, 0.0f));
    check (clip (clipB).position == 120000 && clip (clipB).fadeIn == 24000 && clip (clipA).fadeOut == 24000
               && clip (clipA).fadeIn == fadeIn && engine.session.getUndoDescription() == "Move Clip",
           "view: a clip moved over another's end crossfades with it (fade in " + torq::String (clip (clipB).fadeIn) + ", 24000 wanted)");

    engine.session.undo();
    Mouse::settle();
    view.setCrossfading (false);
    mouse.drag (grab, grab.translated (overlapOffset, 0.0f));
    check (clip (clipB).position == 120000 && clip (clipB).fadeIn == 0 && clip (clipA).fadeOut == 0,
           "view: with crossfading off, overlapping clips keep their fades");
    view.setCrossfading (true);

    // Envelopes: show the track's volume envelope, find its line by hovering down the lane.
    view.showEnvelope (trackId, AutomationParameter::volume);
    const auto pointX = x (400000);
    auto lineY = -1.0f;

    for (auto y = (float) MultitrackView::rulerHeight; y < (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight); y += 1.0f)
    {
        if (mouse.cursorAt ({ pointX, y }) == torq::MouseCursor (torq::MouseCursor::CrosshairCursor))
        {
            lineY = y + 5.0f;   // the first row within 5 px of the line, so the line is 5 px below
            break;
        }
    }

    check (lineY > 0.0f, "view: a shown envelope's line can be found under the mouse");

    mouse.click ({ pointX, lineY });
    auto points = engine.session.getState()->tracks[0].volumeEnvelope.points;
    check (points.size() == 1 && points[0].value == 0.0f && std::abs (points[0].frame - 400000) <= (torq::int64) framesPerPixel
               && engine.session.getUndoDescription() == "Add Envelope Point",
           "view: a click on the line adds a point at the track's volume, where it was clicked");

    mouse.drag ({ pointX, lineY }, { pointX, lineY + 25.0f });
    points = engine.session.getState()->tracks[0].volumeEnvelope.points;
    check (points.size() == 1 && points[0].value < -3.0f && engine.session.getUndoDescription() == "Move Envelope Point",
           "view: dragging the point down lowers it (" + torq::String (points.empty() ? 0.0f : points[0].value, 1) + " dB)");

    const auto pointY = lineY + 25.0f;
    check (mouse.cursorAt ({ pointX, pointY }) == torq::MouseCursor (torq::MouseCursor::DraggingHandCursor),
           "view: the point shows a hand under the mouse");

    // With Option held the pointer says a click deletes: the delete pointer over the point, a plain
    // arrow on the line, where an Option-click does nothing (a near miss adds no point).
    const auto optionHeld = torq::ModifierKeys (torq::ModifierKeys::altModifier);
    check (mouse.cursorAt ({ pointX, pointY }, optionHeld) == MultitrackView::getDeletePointCursor()
               && mouse.cursorAt ({ pointX, pointY }) == torq::MouseCursor (torq::MouseCursor::DraggingHandCursor),
           "view: with Option held, the pointer over a point is the delete pointer, and the hand again without it");

    const auto pointsBefore = engine.session.getState()->tracks[0].volumeEnvelope.points.size();
    const auto undoBefore = engine.session.getUndoDescription();
    auto lineAt = -1.0f;

    for (auto y = (float) MultitrackView::rulerHeight; y < (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight); y += 1.0f)
        if (mouse.cursorAt ({ x (100000), y }) == torq::MouseCursor (torq::MouseCursor::CrosshairCursor))
        {
            lineAt = y + 3.0f;
            break;
        }

    check (lineAt > 0.0f && mouse.cursorAt ({ x (100000), lineAt }, optionHeld) == torq::MouseCursor (torq::MouseCursor::NormalCursor),
           "view: with Option held, the pointer on the line between points is a plain arrow");
    mouse.click ({ x (100000), lineAt }, optionHeld);
    check (engine.session.getState()->tracks[0].volumeEnvelope.points.size() == pointsBefore && engine.session.getUndoDescription() == undoBefore,
           "view: an Option-click on the line, off every point, adds nothing");

    // Selecting points and deleting them: a click on the line adds a point and selects it alone,
    // Shift-click adds the other, and Delete takes both out in one step.
    {
        const auto volumeCount = [&] { return engine.session.getState()->tracks[0].volumeEnvelope.points.size(); };
        mouse.click ({ x (100000), lineAt });
        const auto addedSelected = volumeCount() == pointsBefore + 1 && view.getNumSelectedPoints() == 1
                                && engine.session.getUndoDescription() == "Add Envelope Point";
        mouse.click ({ pointX, pointY }, torq::ModifierKeys::shiftModifier);
        const auto shiftAdded = view.getNumSelectedPoints() == 2 && volumeCount() == pointsBefore + 1;
        const auto deleted = view.deleteSelectedPoints() && volumeCount() == pointsBefore - 1
                          && engine.session.getUndoDescription() == "Delete 2 Envelope Points" && ! view.hasSelectedPoints();
        Mouse::settle();
        engine.session.undo();
        Mouse::settle();
        const auto undone = volumeCount() == pointsBefore + 1;
        engine.session.undo();
        Mouse::settle();

        // A click selects a point; Shift-clicking it again takes it out; a hidden line's points
        // are never deleted.
        mouse.click ({ pointX, pointY });
        const auto clickSelects = view.getNumSelectedPoints() == 1 && volumeCount() == pointsBefore;
        mouse.click ({ pointX, pointY }, torq::ModifierKeys::shiftModifier);
        const auto shiftRemoves = ! view.hasSelectedPoints();
        mouse.click ({ pointX, pointY });
        view.showEnvelope (trackId, std::nullopt);
        const auto hiddenKept = ! view.hasSelectedPoints() && ! view.deleteSelectedPoints() && volumeCount() == pointsBefore;
        view.showEnvelope (trackId, AutomationParameter::volume);
        view.selectAllClips();
        const auto clipsClear = ! view.hasSelectedPoints();
        Mouse::settle();

        check (addedSelected && shiftAdded && deleted && undone && clickSelects && shiftRemoves && hiddenKept && clipsClear,
               "view: a click selects a point (a new one too), Shift-click adds or removes one, and Delete removes the selected "
               "points in one undo step; selecting clips drops them, and a hidden envelope's points stay");
    }

    mouse.click ({ pointX, pointY }, optionHeld);
    check (engine.session.getState()->tracks[0].volumeEnvelope.isEmpty() && engine.session.getUndoDescription() == "Delete Envelope Point",
           "view: Option-click deletes the point");

    // Writing automation: a pass as the play position moves, with the control moved, held and
    // moved again. It is one undo step, and a value held still makes no extra points.
    view.setWritingAutomation (true);
    view.startAutomationPass (trackId, AutomationParameter::volume, 50000, 0.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 60000, -10.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 60000, -12.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 70000, -12.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 80000, -12.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 90000, -3.0f);
    view.releaseAutomationPass (trackId, AutomationParameter::volume);
    Mouse::settle();
    const auto volumePoints = [&]
    {
        points = engine.session.getState()->tracks[0].volumeEnvelope.points;
        return points;
    };
    const std::vector<AutomationPoint> wanted { { 50000, 0.0f }, { 50000, 0.0f }, { 60000, -12.0f }, { 80000, -12.0f }, { 90000, -3.0f }, { 94800, 0.0f } };
    check (volumePoints() == wanted && engine.session.getUndoDescription() == "Write Volume Automation",
           "view: a pass of automation is written as the play position moves (" + torq::String ((int) points.size()) + " points, 6 wanted)");

    view.startAutomationPass (trackId, AutomationParameter::volume, 120000, -6.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 130000, -6.0f);
    view.continueAutomationPass (trackId, AutomationParameter::volume, 125000, 6.0f);   // playback jumped back: the pass ends
    check (! view.isAutomationPassUnderWay (trackId, AutomationParameter::volume) && volumePoints().size() == 10,
           "view: a second pass adds to the envelope, and a jump back in time ends it");

    engine.session.undo();
    Mouse::settle();
    check (volumePoints() == wanted, "view: undo takes off the second pass alone");
    engine.session.undo();
    Mouse::settle();
    check (volumePoints().empty(), "view: undo takes off the first pass in one step");
    view.setWritingAutomation (false);

    // Drawing with fades, handles and both envelopes shown must not fail.
    SessionEdits::setEnvelope (initial, trackId, AutomationParameter::pan, { { { 0, -1.0f }, { 300000, 1.0f } } });
    engine.session.apply (initial, "Pan Envelope");
    Mouse::settle();
    view.showEnvelope (trackId, AutomationParameter::pan);
    const auto image = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
    auto envelopePixels = 0;

    for (int py = MultitrackView::rulerHeight; py < MultitrackView::rulerHeight + MultitrackView::trackHeight; ++py)
        for (int px = MultitrackView::headerWidth; px < image.getWidth(); ++px)
            if (image.getPixelAt (px, py) == torq::Colour (0xffff9de0))
                ++envelopePixels;

    check (envelopePixels > 50, "view: draws the pan envelope over the lane (" + torq::String (envelopePixels) + " pixels of its colour)");

    // An effect's parameter: Apple's AUDelay on the track, its first parameter's envelope shown.
    // A click on the line adds a point at the parameter's current value.
    torq::AudioPluginFormat* au = nullptr;

    for (auto* f : engine.pluginFormatManager.getFormats())
        if (f->getName() == "AudioUnit")
            au = f;

    torq::OwnedArray<torq::PluginDescription> types;

    if (au != nullptr)
        au->findAllTypesForFile (types, "AudioUnit:Effects/aufx,dely,appl");

    if (types.size() == 1)
    {
        auto added = false;
        engine.addTrackPlugin (trackId, *types[0], [&] (const torq::String&) { added = true; });
        TestUtils::runUntil ([&] { return added; }, 30000);
        const auto slotId = engine.getTrackEffects().getSlotId (trackId, 0);
        auto* plugin = engine.getTrackEffects().getPlugin (trackId, 0);
        const auto parameters = plugin != nullptr ? TrackEffects::parametersById (*plugin) : decltype (TrackEffects::parametersById (*plugin)) {};

        if (! parameters.empty())
        {
            const auto& [parameterId, parameter] = *parameters.begin();
            const auto target = AutomationTarget::effect (slotId, parameterId);
            view.showEnvelope (trackId, target);
            auto effectLineY = -1.0f;

            for (auto y = (float) MultitrackView::rulerHeight; y < (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight); y += 1.0f)
            {
                if (mouse.cursorAt ({ pointX, y }) == torq::MouseCursor (torq::MouseCursor::CrosshairCursor))
                {
                    effectLineY = y + 5.0f;
                    break;
                }
            }

            mouse.click ({ pointX, effectLineY });
            const auto& effectPoints = engine.session.getState()->tracks[0].envelope (target).points;
            check (effectLineY > 0.0f && effectPoints.size() == 1 && std::abs (effectPoints[0].value - parameter->getValue()) < 1.0e-6f
                       && engine.session.getUndoDescription() == "Add Envelope Point",
                   "view: a click on an effect parameter's line adds a point at its current value (" + parameter->getName (40) + ")");

            const auto effectImage = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
            auto effectPixels = 0;
            // A level line is antialiased across two rows, blending it with the lane, so count
            // pixels of its yellow-green hue (green over red over blue; the clips are teal).
            const auto yellowGreen = [] (torq::Colour c)
            {
                return (int) c.getGreen() > (int) c.getRed() + 20 && (int) c.getRed() > (int) c.getBlue() + 20;
            };

            for (int py = MultitrackView::rulerHeight; py < MultitrackView::rulerHeight + MultitrackView::trackHeight; ++py)
                for (int px = MultitrackView::headerWidth; px < effectImage.getWidth(); ++px)
                    if (yellowGreen (effectImage.getPixelAt (px, py)))
                        ++effectPixels;

            check (effectPixels > 50, "view: draws the effect parameter's envelope (" + torq::String (effectPixels) + " pixels of its hue)");

            // Writing it from the effect's window: grabbed at 0.3 while playing at 10000, turned to
            // 0.6 by 20000, let go. Without playback a grab writes nothing.
            const auto clicked = engine.session.getState()->tracks[0].envelope (target).points;
            using Kind = TrackEffects::ParameterTouch::Kind;
            // No message loop between touches: with the player stopped, the view's timer would end the pass.
            const auto touch = [&] (Kind kind, float value, std::optional<torq::int64> frame)
            {
                view.effectParameterTouched ({ kind, trackId, slotId, parameterId, value }, frame);
            };

            view.setWritingAutomation (true);
            touch (Kind::begin, 0.3f, std::nullopt);
            check (! view.isAutomationPassUnderWay (trackId, target), "view: an effect's control grabbed while stopped writes nothing");

            touch (Kind::begin, 0.3f, 10000);
            touch (Kind::change, 0.6f, 20000);
            touch (Kind::end, 0.6f, 20000);
            Mouse::settle();
            const auto before = clicked[0].value;
            const std::vector<AutomationPoint> wantWritten { { 10000, before }, { 10000, 0.3f }, { 20000, 0.6f }, { 24800, before }, clicked[0] };
            check (engine.session.getState()->tracks[0].envelope (target).points == wantWritten
                       && engine.session.getUndoDescription() == "Write Effect Automation" && ! view.isAutomationPassUnderWay (trackId, target),
                   "view: turning an effect's control in its window while playing writes its envelope, as one step");

            engine.session.undo();
            Mouse::settle();
            view.setWritingAutomation (false);
        }

        engine.removeTrackPlugin (trackId, 0);
    }

    // A loop-recorded clip: choosing another take is an undo step of its own.
    {
        SessionState withTakes;
        withTakes.sampleRate = rate;
        withTakes.addTrack();
        const auto id = SessionEdits::recordTakes (withTakes, 0, torq::File ("/tmp/takes.wav"), silence (96000), 48000, 24000, { 0, 24000, 48000 });
        engine.session.reset (withTakes, {});
        Mouse::settle();
        view.chooseTake (id, 0);
        check (clip (id).activeTake == 0 && clip (id).offset == 0 && engine.session.getUndoDescription() == "Choose Take 1",
               "view: choosing a clip's take is one undo step");

        engine.session.undo();
        check (clip (id).activeTake == 2 && clip (id).offset == 48000, "view: undo goes back to the take that was playing");
    }

    // Several tracks armed at once, each with its own input; buses can't be armed.
    {
        SessionState several;
        several.sampleRate = rate;
        const auto one = several.addTrack().id;
        const auto two = several.addTrack().id;
        const auto three = several.addTrack().id;
        const auto bus = several.addBus().id;
        engine.session.reset (several, {});
        Mouse::settle();

        view.setArmed (three, true);
        view.setArmed (one, true);
        view.setArmed (bus, true);
        check (view.getArmedTracks() == std::vector<torq::uint32> { one, three } && ! view.isArmed (two) && ! view.isArmed (bus),
               "view: several tracks can be armed at once, in the session's order; a bus can't");

        view.setTrackInput (one, { 2, 2 });
        const auto* t = engine.session.getState()->findTrack (one);
        check (t->input == TrackInput { 2, 2 } && engine.session.getUndoDescription() == "Track Input",
               "view: choosing a track's input is one undo step");

        auto without = *engine.session.getState();
        SessionEdits::removeTrack (without, 2);
        engine.session.apply (std::move (without), "Delete Track");
        Mouse::settle();
        check (view.getArmedTracks() == std::vector<torq::uint32> { one }, "view: a deleted track is no longer armed");

        view.setArmed (one, false);
    }

    // Bars and beats at 100 a minute (a beat every 28800 frames): a clip dragged near beat 2
    // lands on it; with seconds on the ruler it lands where it was dropped.
    {
        SessionState timed;
        timed.sampleRate = rate;
        timed.tempo = 100.0;
        timed.addTrack();
        SessionEdits::addClip (timed, 0, torq::File ("/tmp/beat.wav"), silence (48000), 48000);
        const auto id = timed.tracks[0].clips[0].id;
        engine.session.reset (timed, {});
        view.setTimeSelection ({});
        view.setCursor (0);
        Mouse::settle();

        view.setShowBars (true);
        mouse.drag ({ x (48000) + 40.0f, bodyY }, { x (57000) + 40.0f, bodyY });
        const auto onBeat = clip (id).position;
        engine.session.undo();
        Mouse::settle();

        view.setShowBars (false);
        mouse.drag ({ x (48000) + 40.0f, bodyY }, { x (57000) + 40.0f, bodyY });
        const auto inSeconds = clip (id).position;
        engine.session.undo();
        Mouse::settle();

        check (onBeat == 57600 && inSeconds != 57600 && view.isSnapping(),
               "view: in bars and beats a dragged clip snaps to the beat (" + torq::String (onBeat) + "), not otherwise ("
                   + torq::String (inSeconds) + ")");
    }

    // Markers on the session's time: added at the cursor and over the time range, gone to, clicked,
    // dragged with snapping, snapped to, and saved.
    {
        SessionState marked;
        marked.sampleRate = rate;
        marked.addTrack();
        SessionEdits::addClip (marked, 0, torq::File ("/tmp/marked.wav"), silence (96000), 48000);
        const auto id = marked.tracks[0].clips[0].id;
        engine.session.reset (marked, {});
        view.setTimeSelection ({});
        view.setCursor (200000);
        Mouse::settle();

        view.addMarker();
        view.setTimeSelection ({ 300000, 360000 });
        view.addMarker();
        view.setTimeSelection ({});
        Mouse::settle();
        auto markers = engine.session.getState()->markers;
        check (markers.size() == 2 && markers[0] == Marker { 200000, 0, "Marker 01" } && markers[1] == Marker { 300000, 60000, "Region 01" }
                   && engine.session.getUndoDescription() == "Add Region 01",
               "view: Add Marker marks the cursor, or makes a region of the time range, as undo steps");

        view.setCursor (0);
        std::vector<torq::int64> stops;

        while (view.goToMarker (true))
            stops.push_back (view.getCursor());

        view.goToMarker (false);
        check (stops == std::vector<torq::int64> { 200000, 300000, 360000 } && view.getCursor() == 300000,
               "view: Next Marker stops at each marker and region edge, Previous Marker goes back");

        const auto laneY = (float) MultitrackView::timeRulerHeight + (float) MultitrackView::markerLaneHeight * 0.5f;
        view.setCursor (0);
        mouse.click ({ x (200000) + 2.0f, laneY });
        const auto clickedMarker = view.getCursor();
        mouse.click ({ x (330000), laneY });
        check (clickedMarker == 200000 && view.getCursor() == 300000 && view.getTimeSelection() == torq::Range<torq::int64> (300000, 360000)
                   && engine.session.getUndoDescription() == "Add Region 01"
                   && mouse.cursorAt ({ x (200000), laneY }) == torq::MouseCursor::DraggingHandCursor,
               "view: clicking a marker moves the cursor to it, clicking a region selects it, and neither is an edit");

        // Grabbed 2 px right of its flag and dropped 3 px past the clip's end: it snaps to the end.
        view.setTimeSelection ({});
        mouse.drag ({ x (200000) + 2.0f, laneY }, { x (144000) + 5.0f, laneY });
        markers = engine.session.getState()->markers;
        check (markers[0].start == 144000 && markers[0].name == "Marker 01" && markers[1].start == 300000 && view.getCursor() == 144000
                   && engine.session.getUndoDescription() == "Move Marker 01",
               "view: a dragged marker snaps to a clip's end, as an undo step (" + torq::String (markers[0].start) + ")");

        // A clip moved so its start comes 3 px after the region's start snaps to it; without the
        // markers it lands where it is dropped.
        const auto clipGrab = torq::Point<float> (x (60000), bodyY);
        const auto toRegion = x (300000) + 3.0f - x (48000);
        mouse.drag (clipGrab, clipGrab.translated (toRegion, 0.0f));
        const auto onRegion = clip (id).position;
        engine.session.undo();
        auto unmarked = *engine.session.getState();
        unmarked.markers.clear();
        engine.session.apply (std::move (unmarked), "Delete All Markers");
        Mouse::settle();
        mouse.drag (clipGrab, clipGrab.translated (toRegion, 0.0f));
        const auto withoutMarkers = clip (id).position;
        check (onRegion == 300000 && withoutMarkers != 300000,
               "view: a clip dragged near a region's start snaps to it (" + torq::String (onRegion) + "), and not without it ("
                   + torq::String (withoutMarkers) + ")");
        engine.session.undo();
        engine.session.undo();
        Mouse::settle();

        // The marker being dragged is not a target for itself.
        SessionState one;
        one.markers = { { 1000, 0, "Marker 01" } };
        SessionSnap::Targets targets, ignoring;
        ignoring.ignoreMarker = 0;
        check (SessionSnap::snap (one, 1003, 10, targets) == 1000 && SessionSnap::snap (one, 1003, 10, ignoring) == 1003
                   && SessionSnap::snap (one, 1100, 10, targets) == 1100,
               "snapping: markers are targets, except the one being dragged");

        // Session files keep them, sorted, at their frames.
        auto saved = *engine.session.getState();
        saved.markers = { { 5000000000, 0, "Late" }, { 300000, 60000, "Chorus" }, { 300000, 0, "Drop" } };
        const auto file = torq::File::createTempFile (".tqsession");
        const auto error = SessionFile::save (saved, file);
        const auto loaded = SessionFile::load (file, engine.formatManager);
        file.deleteFile();
        check (error.isEmpty() && loaded.state.markers == Markers { { 300000, 0, "Drop" }, { 300000, 60000, "Chorus" }, { 5000000000, 0, "Late" } },
               "session files: markers and regions are saved and loaded, in order");

        check (MarkerEdits::nextStop ({ { 10, 5, "R" }, { 12, 0, "M" } }, 10, true) == 12
                   && MarkerEdits::nextStop ({ { 10, 5, "R" }, { 12, 0, "M" } }, 12, true) == 15
                   && ! MarkerEdits::nextStop ({ { 10, 5, "R" } }, 15, true).has_value()
                   && MarkerEdits::nextStop ({ { 10, 5, "R" } }, 15, false) == 10,
               "markers: the next stop is the nearest marker or region edge in that direction");

        // Select Between Markers: the time range around the cursor, to the end of the last clip
        // past the last marker; not an edit.
        auto spanned = *engine.session.getState();
        spanned.markers = { { 30000, 0, "Verse" }, { 60000, 20000, "Chorus" } };
        engine.session.apply (std::move (spanned), "Markers");
        Mouse::settle();
        const auto lastClipEnd = engine.session.getState()->getLength();
        view.setCursor (50000);
        const auto middle = view.selectBetweenMarkers() && view.getTimeSelection() == torq::Range<torq::int64> (30000, 60000);
        view.setCursor (100000);
        const auto toEnd = view.selectBetweenMarkers() && view.getTimeSelection() == torq::Range<torq::int64> (80000, lastClipEnd);
        view.setCursor (10000);
        const auto fromStart = view.selectBetweenMarkers() && view.getTimeSelection() == torq::Range<torq::int64> (0, 30000);
        view.setTimeSelection ({});
        view.setCursor (lastClipEnd + 1000);
        const auto pastEnd = ! view.selectBetweenMarkers() && view.getTimeSelection().isEmpty();
        check (lastClipEnd == 144000 && middle && toEnd && fromStart && pastEnd && engine.session.getUndoDescription() == "Markers",
               "view: Select Between Markers selects around the cursor, from the session's start or to the last clip's end; nothing past it; no edit");
        view.setTimeSelection ({});

        // Select Region at Cursor: the chorus from inside it; nothing in the verse, which is a point.
        view.setCursor (70000);
        const auto inRegion = view.selectRegionAtCursor() && view.getTimeSelection() == torq::Range<torq::int64> (60000, 80000);
        view.setTimeSelection ({});
        view.setCursor (40000);
        check (inRegion && ! view.selectRegionAtCursor() && view.getTimeSelection().isEmpty() && engine.session.getUndoDescription() == "Markers",
               "view: Select Region at Cursor selects the region the cursor is in, and nothing outside one; no edit");

        // Markers at intervals over the whole session (no time selection): 0, 1 s and 2 s, one undo step.
        const auto markersBefore = engine.session.getState()->markers;
        const auto addedEvery = view.addMarkersAtIntervals (48000);
        const auto& spacedMarkers = engine.session.getState()->markers;
        const auto atSeconds = addedEvery == 3 && spacedMarkers.size() == markersBefore.size() + 3
                               && std::count_if (spacedMarkers.begin(), spacedMarkers.end(), [] (const Marker& m)
                                                 { return ! m.isRegion() && (m.start == 0 || m.start == 48000 || m.start == 96000); }) == 3
                               && engine.session.getUndoDescription() == "Add 3 Markers";
        engine.session.undo();
        check (atSeconds && engine.session.getState()->markers == markersBefore,
               "view: markers at intervals through the whole session as one undo step, and undo takes them away");

        // Regions from markers: the verse point runs to the end of the last clip; the chorus region stays.
        const auto turnedInView = view.regionsFromMarkers();
        const auto& regioned = engine.session.getState()->markers;
        const auto verseRegion = std::find_if (regioned.begin(), regioned.end(), [] (const Marker& m) { return m.name == "Verse"; });
        check (turnedInView == 1 && verseRegion != regioned.end() && verseRegion->start == 30000 && verseRegion->getEnd() == 144000
                   && engine.session.getUndoDescription() == "Regions from Markers",
               "view: regions from markers runs the last point to the end of the last clip, as one undo step");
        engine.session.undo();

        const auto renamedInView = view.renameMarkersInSequence ("Part");
        const auto& partNames = engine.session.getState()->markers;
        check (renamedInView && partNames.size() == 2 && partNames[0].name == "Part 01" && partNames[1].name == "Part 02"
                   && engine.session.getUndoDescription() == "Rename Markers" && ! view.renameMarkersInSequence ("Part"),
               "view: renaming the markers in sequence is one undo step; the same names again add none");
        engine.session.undo();

        // Going to a time far out of view scrolls there, keeping the zoom; one in view doesn't scroll.
        const auto viewBefore = view.getVisibleFrames();
        const auto zoomBefore = viewBefore.getLength();
        view.showFrame (48000 * 300);
        const auto far = view.getVisibleFrames();
        view.showFrame (48000 * 300 + 4800);
        check (view.getCursor() == 48000 * 300 + 4800 && far.contains (48000.0 * 300) && std::abs (far.getLength() - zoomBefore) < 1.0
                   && std::abs (far.getStart() - (48000.0 * 300 - zoomBefore * 0.1)) < 1.0 && view.getVisibleFrames() == far,
               "view: showing a frame out of view scrolls it a tenth of the way in, keeping the zoom; one in view doesn't scroll, even past the session's end");
        view.scrollTo (viewBefore.getStart());
        Mouse::settle();

        // Double-clicking an empty spot in the marker lane adds a marker there, snapped with
        // snapping on (3 px past the clip's end lands on it).
        const auto wasSnapping = view.isSnapping();
        const auto doubleClick = [&] (float atX)
        {
            const torq::Point<float> at { atX, laneY };
            view.mouseDoubleClick (mouse.event (at, at, {}, false));
            Mouse::settle();
        };
        view.setSnapping (false);
        doubleClick (x (100000));
        const auto plain = engine.session.getState()->markers;
        const auto plainStep = engine.session.getUndoDescription();
        view.setSnapping (true);
        view.setCursor (0);
        doubleClick (x (144000) + 3.0f);
        const auto snappedMarkers = engine.session.getState()->markers;
        view.setSnapping (wasSnapping);
        check (plain.size() == 3 && plain[2].name == "Marker 01" && std::abs (plain[2].start - 100000) <= 1000 && ! plain[2].isRegion()
                   && plainStep == "Add Marker 01" && snappedMarkers.size() == 4 && snappedMarkers[3].start == 144000
                   && snappedMarkers[3].name == "Marker 02",
               "view: double-clicking an empty spot in the marker lane adds a marker there (" + torq::String (plain.size() == 3 ? plain[2].start : -1)
                   + "), snapped to a clip's end with snapping on, as undo steps");
        engine.session.undo();
        engine.session.undo();
        Mouse::settle();

        // Marker colours: chosen as undo steps, drawn on the ruler, kept through edits and files.
        auto coloured = *engine.session.getState();
        coloured.markers = { { 100000, 0, "Verse" }, { 200000, 50000, "Chorus" } };
        engine.session.apply (std::move (coloured), "Markers");
        Mouse::settle();
        const auto verse = engine.session.getState()->markers[0];
        const auto set = view.setMarkerColour (verse, 1);
        const auto setStep = engine.session.getUndoDescription();
        const auto again = view.setMarkerColour (engine.session.getState()->markers[0], 1);
        const auto gone = view.setMarkerColour (verse, 2);
        const auto chorus = engine.session.getState()->markers[1];
        const auto clamped = view.setMarkerColour (chorus, 99) || engine.session.getState()->markers[1].colour != -1;
        auto nowMarkers = engine.session.getState()->markers;
        check (set && setStep == "Colour Verse" && ! again && ! gone && ! clamped && nowMarkers[0].colour == 1 && nowMarkers[1].colour == -1,
               "marker colours: choosing one is an undo step; the same colour, a marker that is gone or a colour past the palette changes nothing");

        view.setTimeSelection ({});
        Mouse::settle();
        const auto picture = view.createComponentSnapshot (view.getLocalBounds());
        const auto flagX = torq::roundToInt (x (100000)) + 2;
        const auto laneMid = MultitrackView::timeRulerHeight + MultitrackView::markerLaneHeight / 2;
        const auto drawn = picture.getPixelAt (flagX, laneMid) == torq::Colour (TrackColours::palette[1].argb)
                           && TrackColours::of (nowMarkers[1]) == torq::Colour (0xff58a6ff) && TrackColours::of (Marker { 1, 0, "p" }) == torq::Colour (0xffff8a3d);

        const auto moved = MarkerEdits::afterReplace (nowMarkers, 0, 1000, 0);
        const auto cropped = MarkerEdits::afterCrop (nowMarkers, 150000, 260000);
        const auto kept = moved.size() == 2 && moved[0].colour == 1 && cropped.size() == 1 && cropped[0].colour == -1
                          && MarkerEdits::afterCrop (nowMarkers, 50000, 220000)[0].colour == 1;

        auto colouredFile = *engine.session.getState();
        colouredFile.markers[1].colour = 7;
        const auto colourFile = torq::File::createTempFile (".tqsession");
        const auto colourError = SessionFile::save (colouredFile, colourFile);
        const auto colourLoaded = SessionFile::load (colourFile, engine.formatManager);
        auto text = colourFile.loadFileAsString();
        colourFile.replaceWithText (text.replace ("colour=\"7\"", "colour=\"42\""));
        const auto pastPalette = SessionFile::load (colourFile, engine.formatManager);
        colourFile.deleteFile();
        const auto filed = colourError.isEmpty() && colourLoaded.state.markers == colouredFile.markers
                           && pastPalette.state.markers.size() == 2 && pastPalette.state.markers[1].colour == 7
                           && text.contains ("colour=\"1\"") && text.contains ("colour=\"7\"");

        engine.session.undo();
        const auto undone = engine.session.getState()->markers[0].colour == -1;
        check (drawn && kept && filed && undone,
               "marker colours: the flag drawn in its colour, defaults orange and blue, kept by time edits and crops, saved and loaded, undone");
    }

    // Clip gain: normalizing to the peak of the part a clip plays, its limits, and Command-dragging.
    {
        // Two channels of a slow sine, with a louder spike outside the part the clip plays.
        torq::AudioBuffer<float> b (2, 96000);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            b.setSample (0, i, 0.3f * std::sin ((float) i * 0.001f));
            b.setSample (1, i, -0.45f * std::sin ((float) i * 0.0007f + 0.2f));
        }

        b.setSample (0, 100, 0.99f);
        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (torq::AudioBuffer<float> (b)), 0, 96000 } };
        auto audio = std::make_shared<const AudioSnapshot> (2, std::move (segments));

        SessionState gained;
        gained.sampleRate = rate;
        gained.addTrack();
        const auto id = SessionEdits::addClip (gained, 0, torq::File ("/tmp/gain.wav"), audio, 48000);
        SessionEdits::trimClip (gained, id, 48000 + 1000, 48000 + 96000);

        auto peak = 0.0f;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 1000; i < 96000; ++i)
                peak = torq::jmax (peak, std::abs (b.getSample (ch, i)));

        auto normalized = gained;
        const auto changed = SessionEdits::normalizeClip (normalized, id, -1.0f);
        const auto& c = normalized.tracks[0].clips[0];
        const auto normalGain = -1.0f - torq::Decibels::gainToDecibels (peak, -1000.0f);
        check (changed && torq::exactlyEqual (c.gainDb, normalGain) && normalGain > 5.9f && normalGain < 6.0f,
               "clip gain: normalizing sets the gain from the loudest sample the clip plays, not what it leaves out ("
                   + torq::String (c.gainDb, 3) + " dB)");

        auto silent = gained;
        silent.tracks[0].clips[0].audio = silence (96000);
        auto limited = gained;
        SessionEdits::setClipGain (limited, id, 40.0f);
        const auto high = limited.tracks[0].clips[0].gainDb;
        SessionEdits::setClipGain (limited, id, -200.0f);
        check (! SessionEdits::normalizeClip (silent, id, 0.0f) && torq::exactlyEqual (silent.tracks[0].clips[0].gainDb, 0.0f)
                   && torq::exactlyEqual (high, SessionClip::maxGainDb) && torq::exactlyEqual (limited.tracks[0].clips[0].gainDb, SessionClip::minGainDb)
                   && ! SessionEdits::setClipGain (limited, 9999, 1.0f),
               "clip gain: a silent clip is left alone, and the gain stays within its limits");

        // Command-dragged 20 px up and then 8 px down from where it started: +5 dB, then -2 dB.
        engine.session.reset (gained, {});
        Mouse::settle();
        const auto at = torq::Point<float> (x (100000), bodyY);
        mouse.drag (at, at.translated (0.0f, -20.0f), torq::ModifierKeys::commandModifier);
        const auto up = engine.session.getState()->tracks[0].clips[0].gainDb;
        const auto upDescription = engine.session.getUndoDescription();
        const auto upPosition = engine.session.getState()->tracks[0].clips[0].position;
        engine.session.undo();
        Mouse::settle();
        mouse.drag (at, at.translated (30.0f, 8.0f), torq::ModifierKeys::commandModifier);
        const auto down = engine.session.getState()->tracks[0].clips[0];
        check (torq::exactlyEqual (up, 5.0f) && upDescription == "Clip Gain" && upPosition == 49000 && torq::exactlyEqual (down.gainDb, -2.0f)
                   && down.position == 49000
                   && mouse.cursorAt (at) == torq::MouseCursor::DraggingHandCursor,
               "view: Command-dragging a clip up or down changes its gain by 0.25 dB a pixel, without moving it ("
                   + torq::String (up, 2) + ", " + torq::String (down.gainDb, 2) + ")");
    }

    // Copying, pasting and duplicating clips: copies share the audio, keep gain and fades, and
    // replace what was under them.
    {
        SessionState copying;
        copying.sampleRate = rate;
        copying.addTrack();
        copying.addTrack();
        const auto a = SessionEdits::addClip (copying, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
        SessionEdits::addClip (copying, 1, torq::File ("/tmp/long.wav"), silence (200000), 0);
        SessionEdits::setClipGain (copying, a, 3.0f);
        SessionEdits::setClipFades (copying, a, 1000, 2000);
        engine.session.reset (copying, {});
        view.setTimeSelection ({});
        Mouse::settle();
        const auto laneY = [] (int lane) { return (float) (MultitrackView::rulerHeight + lane * MultitrackView::trackHeight) + 60.0f; };
        const auto same = [] (const SessionClip& c, const SessionClip& o)
        {
            return c.audio == o.audio && c.offset == o.offset && c.length == o.length && torq::exactlyEqual (c.gainDb, o.gainDb)
                && c.fadeIn == o.fadeIn && c.fadeOut == o.fadeOut && c.name == o.name;
        };

        mouse.click ({ x (100000), laneY (0) });
        const auto original = engine.session.getState()->tracks[0].clips[0];
        view.duplicateSelectedClip();
        Mouse::settle();
        auto st = engine.session.getState();
        check (view.getSelectedClip() != a && st->tracks[0].clips.size() == 2 && st->tracks[0].clips[1].position == 144000
                   && st->tracks[0].clips[1].id == view.getSelectedClip() && same (st->tracks[0].clips[1], original)
                   && engine.session.getUndoDescription() == "Duplicate Clip",
               "clips: Duplicate places a copy right after the clip, sharing its audio, gain and fades, and selects it");

        // Copy A, then paste it twice onto the second track from 50000: the long clip is cut
        // around the first paste, and the second takes the rest.
        mouse.click ({ x (100000), laneY (0) });
        const auto copied = view.copySelectedClip();
        mouse.click ({ x (20000), laneY (1) });
        view.setCursor (50000);
        view.pasteClip();
        Mouse::settle();
        st = engine.session.getState();
        const auto firstCursor = view.getCursor();
        const auto& t1 = st->tracks[1].clips;
        const auto pastedOk = t1.size() == 3 && t1[0].position == 0 && t1[0].length == 50000 && t1[1].position == 146000
                              && t1[1].getEnd() == 200000 && t1[2].position == 50000 && same (t1[2], original)
                              && t1[2].id == view.getSelectedClip() && engine.session.getUndoDescription() == "Paste Clip";
        view.pasteClip();
        Mouse::settle();
        st = engine.session.getState();
        const auto& again = st->tracks[1].clips;
        check (copied && pastedOk && firstCursor == 146000 && again.size() == 3 && again[0].getEnd() == 50000
                   && again[1].position == 50000 && again[2].position == 146000 && view.getCursor() == 242000,
               "clips: Paste puts the copy at the cursor on the selected track over what is there, and the next paste follows it");

        view.cutSelectedClip();
        Mouse::settle();
        st = engine.session.getState();
        const auto cutOk = st->tracks[1].clips.size() == 2 && engine.session.getUndoDescription() == "Cut Clip" && view.getSelectedClip() == 0
                           && view.canPaste();
        auto otherRate = copying;
        otherRate.sampleRate = 44100.0;
        engine.session.reset (otherRate, {});
        Mouse::settle();
        check (cutOk && ! view.canPaste(), "clips: Cut removes the clip and keeps it to paste, but not into a session at another rate");

        auto withBus = copying;
        withBus.addBus();
        const auto onBus = SessionEdits::placeClip (withBus, 2, original, 0);
        check (withBus.tracks.size() == 4 && withBus.tracks[3].clips.size() == 1 && withBus.tracks[3].clips[0].id == onBus && withBus.tracks[2].clips.empty(),
               "clips: a clip placed on a bus goes onto a new track");
    }

    // Several clips selected with Shift-click: moved together, pasted and duplicated keeping
    // their places, deleted together.
    {
        SessionState several;
        several.sampleRate = rate;
        several.addTrack();
        several.addTrack();
        several.addTrack();
        const auto a = SessionEdits::addClip (several, 0, torq::File ("/tmp/a.wav"), silence (48000), 48000);
        const auto b = SessionEdits::addClip (several, 1, torq::File ("/tmp/b.wav"), silence (48000), 120000);
        const auto c = SessionEdits::addClip (several, 2, torq::File ("/tmp/c.wav"), silence (48000), 0);
        engine.session.reset (several, {});
        view.setTimeSelection ({});
        Mouse::settle();
        const auto laneY = [] (int lane) { return (float) (MultitrackView::rulerHeight + lane * MultitrackView::trackHeight) + 60.0f; };
        const auto shift = torq::ModifierKeys::shiftModifier;
        const auto positionOf = [&] (torq::uint32 id) { return clip (id).position; };
        const auto trackOf = [&] (torq::uint32 id) { return engine.session.getState()->findClip (id)->first; };

        mouse.click ({ x (70000), laneY (0) });
        mouse.click ({ x (140000), laneY (1) }, shift);
        const auto both = view.getSelectedClips();
        const auto primary = view.getSelectedClip();
        mouse.click ({ x (70000), laneY (0) }, shift);
        const auto justB = view.getSelectedClips();
        mouse.click ({ x (70000), laneY (0) }, shift);
        check (both == std::vector<torq::uint32> { a, b } && primary == b && justB == std::vector<torq::uint32> { b }
                   && view.getSelectedClips() == std::vector<torq::uint32> { a, b } && ! view.isClipSelected (c),
               "selection: Shift-click adds a clip to the selection and takes it out again");

        // Dragging one of them moves both by the same time, each on its own track.
        view.setSnapping (false);
        mouse.drag ({ x (70000), laneY (0) }, { x (70000) + 50.0f, laneY (0) });
        const auto movedA = positionOf (a) - 48000, movedB = positionOf (b) - 120000;
        check (movedA > 0 && movedA == movedB && trackOf (a) == 0 && trackOf (b) == 1 && positionOf (c) == 0
                   && engine.session.getUndoDescription() == "Move Clip",
               "selection: dragging a selected clip moves every selected clip in time by the same amount (" + torq::String (movedA) + ")");
        engine.session.undo();
        Mouse::settle();

        mouse.drag ({ x (70000), laneY (0) }, { x (70000) - 400.0f, laneY (2) });
        check (positionOf (a) == 0 && positionOf (b) == 72000 && trackOf (a) == 0 && trackOf (b) == 1,
               "selection: moved together they stop when the earliest reaches the start, and keep their tracks");
        engine.session.undo();
        Mouse::settle();
        view.setSnapping (true);

        // Copy both, paste with the third track selected: the copies keep their spacing, the
        // second on a new track below.
        view.copySelectedClip();
        mouse.click ({ x (20000), laneY (2) });
        view.setCursor (300000);
        view.pasteClip();
        Mouse::settle();
        auto pasted = view.getSelectedClips();
        auto st = engine.session.getState();
        check (pasted.size() == 2 && st->tracks.size() == 4 && trackOf (pasted[0]) == 2 && trackOf (pasted[1]) == 3
                   && positionOf (pasted[0]) == 300000 && positionOf (pasted[1]) == 372000 && view.getCursor() == 420000
                   && engine.session.getUndoDescription() == "Paste 2 Clips",
               "selection: pasted clips keep their places relative to each other, from the cursor and the selected track");

        view.duplicateSelectedClip();
        Mouse::settle();
        const auto duplicated = view.getSelectedClips();
        check (duplicated.size() == 2 && trackOf (duplicated[0]) == 2 && trackOf (duplicated[1]) == 3
                   && positionOf (duplicated[0]) == 420000 && positionOf (duplicated[1]) == 492000
                   && engine.session.getUndoDescription() == "Duplicate 2 Clips",
               "selection: Duplicate places the selected clips together right after them");

        view.deleteSelectedClip();
        Mouse::settle();
        st = engine.session.getState();
        const auto deleted = engine.session.getUndoDescription() == "Delete 2 Clips" && ! st->findClip (duplicated[0]).has_value()
                             && ! st->findClip (duplicated[1]).has_value() && view.getSelectedClips().empty();
        view.selectAllClips();
        check (deleted && view.getSelectedClips().size() == 5,
               "selection: deleting removes every selected clip, and Select All selects every clip");

        mouse.click ({ x (900000), laneY (0) });
        check (view.getSelectedClips().empty() && view.getSelectedClip() == 0, "selection: clicking where there is no clip selects none");
    }

    // Zoom to Time Range: the range fills the timeline, with 2.5% of it either side.
    {
        view.zoomToRange ({ 96000, 192000 });
        const auto shownFrames = view.getVisibleFrames();
        view.zoomToRange ({});
        check (std::abs (shownFrames.getStart() - 93600.0) < 1.0e-6 && std::abs (shownFrames.getEnd() - 194400.0) < 1.0e-6
                   && view.getVisibleFrames() == shownFrames,
               "view: Zoom to Time Range shows the range with a margin either side (" + torq::String (shownFrames.getStart(), 1) + " to "
                   + torq::String (shownFrames.getEnd(), 1) + "); an empty range changes nothing");
    }

    // Moving tracks: the edit, the undo step, and dragging a header by its background.
    {
        SessionState ordered;
        ordered.sampleRate = rate;

        for (auto name : { "One", "Two", "Three", "Four" })
            ordered.addTrack().name = name;

        const auto names = [] (const SessionState& st)
        {
            torq::StringArray result;

            for (auto& t : st.tracks)
                result.add (t.name);

            return result.joinIntoString (" ");
        };

        auto edited = ordered;
        const auto down = SessionEdits::moveTrack (edited, 0, 2);
        const auto afterDown = names (edited);
        const auto up = SessionEdits::moveTrack (edited, 3, 1);
        check (down && afterDown == "Two Three One Four" && up && names (edited) == "Two Four Three One"
                   && ! SessionEdits::moveTrack (edited, 1, 1) && ! SessionEdits::moveTrack (edited, 0, 4) && ! SessionEdits::moveTrack (edited, -1, 0),
               "tracks: moving a track puts it at the new place and closes up behind it (" + afterDown + ", then " + names (edited) + ")");

        engine.session.reset (ordered, {});
        Mouse::settle();
        view.moveTrack (3, 0);
        Mouse::settle();
        const auto moved = names (*engine.session.getState());
        const auto selected = view.getSelectedTrack();
        engine.session.undo();
        Mouse::settle();
        check (moved == "Four One Two Three" && selected == 0 && names (*engine.session.getState()) == "One Two Three Four",
               "tracks: Move Track is an undo step, and the moved track stays selected");

        // The header's background, below its controls (above the 6 px bottom-edge lane height grip):
        // drag the first track down to the third lane.
        const auto background = torq::Point<float> (6.0f, (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight) - 10.0f);
        // The view isn't on screen here, so look through the header area's children for it.
        torq::Component* header = nullptr;

        for (auto* area : view.getChildren())
            for (auto* child : area->getChildren())
                if (view.getLocalArea (child, child->getLocalBounds()).contains (background.toInt()) && child->getNumChildComponents() > 3)
                    header = child;

        const auto isHeader = header != nullptr;

        if (isHeader)
        {
            const auto event = [&] (torq::Point<float> at, bool dragged)
            {
                const auto now = torq::Time::getCurrentTime();
                const auto local = header->getLocalPoint (&view, at), pressed = header->getLocalPoint (&view, background);
                return torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), local, torq::ModifierKeys::leftButtonModifier,
                                         torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                         torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                         torq::MouseInputSource::defaultTiltY, header, header, now, pressed, now, 1, dragged);
            };
            const auto target = background.translated (0.0f, 2.0f * MultitrackView::trackHeight);
            header->mouseDown (event (background, false));
            header->mouseDrag (event (target, true));
            header->mouseUp (event (target, true));
            Mouse::settle();
        }

        check (isHeader && names (*engine.session.getState()) == "Two Three One Four" && engine.session.getUndoDescription() == "Move Track",
               "tracks: dragging a track's header down two lanes moves it there (" + names (*engine.session.getState()) + ")");
    }

    // Nudging by the grid: at 504 frames a pixel the ruler marks every 2 s (96000 frames), and in
    // bars and beats at 120 a minute every beat (24000).
    {
        SessionState nudged;
        nudged.sampleRate = rate;
        nudged.addTrack();
        nudged.addTrack();
        const auto a = SessionEdits::addClip (nudged, 0, torq::File ("/tmp/a.wav"), silence (48000), 48000);
        const auto b = SessionEdits::addClip (nudged, 1, torq::File ("/tmp/b.wav"), silence (48000), 120000);
        engine.session.reset (nudged, {});
        view.setShowBars (false);
        view.setTimeSelection ({});
        view.zoomToRange ({ 0, 480000 });
        Mouse::settle();
        const auto laneY = [] (int lane) { return (float) (MultitrackView::rulerHeight + lane * MultitrackView::trackHeight) + 60.0f; };

        const auto seconds = std::vector<torq::int64> { view.gridStepFrom (100000, true), view.gridStepFrom (100000, false),
                                                        view.gridStepFrom (96000, false), view.gridStepFrom (96000, true), view.gridStepFrom (0, false) };
        view.setShowBars (true);
        const auto beats = std::vector<torq::int64> { view.gridStepFrom (30000, true), view.gridStepFrom (30000, false),
                                                      view.gridStepFrom (24000, false), view.gridStepFrom (0, false) };
        view.setShowBars (false);
        check (seconds == std::vector<torq::int64> { 192000, 96000, 0, 192000, 0 } && beats == std::vector<torq::int64> { 48000, 24000, 0, 0 },
               "nudge: grid points either side of a frame, in seconds and in beats, never before 0");

        mouse.click ({ x (900000), laneY (0) });
        view.setCursor (100000);
        view.nudge (true);
        const auto cursorNudged = view.getCursor();

        mouse.click ({ x (70000), laneY (0) });
        mouse.click ({ x (140000), laneY (1) }, torq::ModifierKeys::shiftModifier);
        mouse.click ({ x (70000), laneY (0) }, torq::ModifierKeys::shiftModifier);
        mouse.click ({ x (70000), laneY (0) }, torq::ModifierKeys::shiftModifier);   // a, clicked last
        view.nudge (true);
        view.nudge (true);
        Mouse::settle();
        const auto twice = std::pair (clip (a).position, clip (b).position);
        engine.session.undo();
        Mouse::settle();
        const auto undone = std::pair (clip (a).position, clip (b).position);
        view.nudge (false);
        view.nudge (false);
        Mouse::settle();
        check (cursorNudged == 192000 && twice == std::pair<torq::int64, torq::int64> (192000, 264000)
                   && undone == std::pair<torq::int64, torq::int64> (48000, 120000)
                   && clip (a).position == 0 && clip (b).position == 72000 && engine.session.getUndoDescription() == "Nudge Clips",
               "nudge: the cursor, or the selected clips together, move to the next grid point, and a run of nudges is one undo step");
        engine.session.undo();
        Mouse::settle();
    }

    // Repeating a clip to the end of the time range, and reversing one.
    {
        torq::AudioBuffer<float> counting (2, 1000);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 1000; ++i)
                counting.setSample (ch, i, (float) (i + 1) * (ch == 0 ? 0.001f : -0.0005f));

        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (counting)), 0, 1000 } };
        const auto audio = std::make_shared<const AudioSnapshot> (2, std::move (segments));

        SessionState repeated;
        repeated.sampleRate = rate;
        repeated.addTrack();
        const auto id = SessionEdits::addClip (repeated, 0, torq::File ("/tmp/count.wav"), audio, 10000);
        SessionEdits::trimClip (repeated, id, 10100, 10400);   // plays frames 100 to 399
        SessionEdits::setClipFades (repeated, id, 50, 20);
        SessionEdits::addClip (repeated, 0, torq::File ("/tmp/other.wav"), silence (5000), 10500);

        auto filled = repeated;
        const auto copies = SessionEdits::repeatClip (filled, id, 11000);
        std::vector<std::pair<torq::int64, torq::int64>> spans;

        for (auto& c : filled.tracks[0].clips)
            spans.emplace_back (c.position, c.getEnd());

        std::sort (spans.begin(), spans.end());
        check (copies == 2 && spans == std::vector<std::pair<torq::int64, torq::int64>> { { 10100, 10400 }, { 10400, 10700 }, { 10700, 11000 }, { 11000, 15500 } }
                   && SessionEdits::repeatClip (filled, id, 10300) == 0,
               "repeat: copies end to end up to the range's end, over what was there, the last cut short");

        engine.session.reset (repeated, {});
        view.zoomToRange ({ 10000, 11000 });
        Mouse::settle();
        const auto shownFrames = view.getVisibleFrames();
        const auto zoomedX = [&] (torq::int64 frame)
        {
            return (float) MultitrackView::headerWidth + (float) (((double) frame - shownFrames.getStart()) / (shownFrames.getLength() / timelineWidth));
        };
        mouse.click ({ zoomedX (10250), bodyY });
        view.setTimeSelection ({ 0, 10950 });
        const auto viaView = view.repeatSelectedClip() && engine.session.getUndoDescription() == "Repeat Clip (2 copies)";
        check (viaView, "repeat: from the view, on the selected clip to the end of the time range, as one undo step");
        view.setTimeSelection ({});

        const auto& original = repeated.tracks[0].clips[0];
        const auto reversed = SessionEdits::reversedAudio (original);
        auto backwards = reversed != nullptr && reversed->getNumFrames() == 300 && reversed->getNumChannels() == 2;

        if (backwards)
        {
            torq::AudioBuffer<float> got (2, 300);
            reversed->read (got, 0, 0, 300);

            for (int i = 0; i < 300; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    backwards = backwards && torq::exactlyEqual (got.getSample (ch, i), (float) (400 - i) * (ch == 0 ? 0.001f : -0.0005f));
        }

        auto flipped = repeated;
        SessionEdits::reverseClip (flipped, id, torq::File ("/tmp/count Reversed.wav"), reversed);
        const auto& r = flipped.tracks[0].clips[0];
        check (backwards && r.position == 10100 && r.offset == 0 && r.length == 300 && r.fadeIn == 20 && r.fadeOut == 50
                   && r.source == torq::File ("/tmp/count Reversed.wav") && r.audio == reversed,
               "reverse: the part the clip plays, back to front bit for bit, in place, its fades changing ends");
    }

    // Lane height: clicks find the right lane at another height, the height stays within its
    // limits, and short headers leave out their lower rows.
    {
        SessionState tall;
        tall.sampleRate = rate;
        tall.addTrack();
        tall.addTrack();
        SessionEdits::addClip (tall, 0, torq::File ("/tmp/top.wav"), silence (96000), 0);
        const auto lower = SessionEdits::addClip (tall, 1, torq::File ("/tmp/lower.wav"), silence (96000), 0);
        engine.session.reset (tall, {});
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * 200 + 12);
        view.zoomToRange ({ 0, 96000 });
        view.setLaneHeight (200);
        Mouse::settle();
        const auto shownFrames = view.getVisibleFrames();
        const auto at = (float) MultitrackView::headerWidth + (float) ((48000.0 - shownFrames.getStart()) / (shownFrames.getLength() / timelineWidth));

        // 150 px down the second lane: past where the first lane would end at the usual height.
        mouse.click ({ at, (float) (MultitrackView::rulerHeight + 200 + 150) });
        const auto picked = view.getSelectedClip() == lower && view.getSelectedTrack() == 1;

        const auto headerHeights = [&]
        {
            std::vector<int> heights;

            for (auto* area : view.getChildren())
                for (auto* child : area->getChildren())
                    if (child->getNumChildComponents() > 3)
                        heights.push_back (child->getHeight());

            return heights;
        };

        const auto tallHeaders = headerHeights();
        view.setLaneHeight (1000);
        const auto highest = view.getLaneHeight();
        view.setLaneHeight (0);
        const auto lowest = view.getLaneHeight();

        // At the shortest, each header keeps its top row only: its sliders get no room.
        auto slidersHidden = true;

        for (auto* area : view.getChildren())
            for (auto* child : area->getChildren())
                if (child->getNumChildComponents() > 3)
                    for (auto* control : child->getChildren())
                        if (dynamic_cast<torq::Slider*> (control) != nullptr)
                            slidersHidden = slidersHidden && control->getBounds().isEmpty();

        view.setLaneHeight (MultitrackView::trackHeight);
        view.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        check (picked && tallHeaders == std::vector<int> { 200, 200 } && highest == MultitrackView::maxLaneHeight
                   && lowest == MultitrackView::minLaneHeight && slidersHidden,
               "lanes: at 200 px a click finds the second lane's clip, headers follow the height, which stays within "
                   + torq::String (MultitrackView::minLaneHeight) + " to " + torq::String (MultitrackView::maxLaneHeight)
                   + " px, and short headers leave out their sliders");
    }

    // Locked clips: the edits refuse them, clips placed over them overlap, and through the view
    // they can be selected but not dragged, nudged or deleted.
    {
        SessionState locking;
        locking.sampleRate = rate;
        locking.addTrack();
        const auto fixed = SessionEdits::addClip (locking, 0, torq::File ("/tmp/fixed.wav"), silence (48000), 0);
        const auto loose = SessionEdits::addClip (locking, 0, torq::File ("/tmp/loose.wav"), silence (36000), 60000);
        const auto locked = SessionEdits::setClipLocked (locking, fixed, true) && ! SessionEdits::setClipLocked (locking, fixed, true);

        auto tried = locking;
        const auto refused = ! SessionEdits::moveClip (tried, fixed, 0, 1000) && ! SessionEdits::trimClip (tried, fixed, 100, 400)
                             && ! SessionEdits::splitClip (tried, fixed, 24000) && ! SessionEdits::setClipGain (tried, fixed, -6.0f)
                             && ! SessionEdits::setClipFades (tried, fixed, 100, 100) && ! SessionEdits::removeClip (tried, fixed)
                             && ! SessionEdits::reverseClip (tried, fixed, torq::File ("/tmp/fixed Reversed.wav"), silence (48000))
                             && ! SessionEdits::crossfade (tried, fixed);
        const auto& kept = tried.tracks[0].clips[0];
        check (locked && refused && kept.position == 0 && kept.length == 48000 && kept.fadeIn == 0 && tried.tracks[0].clips.size() == 2,
               "locking: moving, trimming, splitting, gain, fades, reversing, crossfading and removing a locked clip are refused");

        // A copy placed over it, then the unlocked clip moved onto its end and crossfaded.
        auto over = locking;
        const auto copy = SessionEdits::placeClip (over, 0, over.tracks[0].clips[0], 12000);
        SessionEdits::moveClip (over, loose, 0, 40000);
        SessionEdits::crossfade (over, loose);
        const auto* placed = &over.tracks[0].clips.back();
        const auto stillWhole = over.tracks[0].clips[0].id == fixed && over.tracks[0].clips[0].length == 48000
                                && over.tracks[0].clips[0].fadeOut == 0;
        check (stillWhole && placed->id == copy && ! placed->locked && over.tracks[0].clips.size() == 3,
               "locking: a clip placed over a locked one overlaps it, unlocked; crossfading leaves the locked one's fades alone");

        // Saved and loaded, with real audio for the clips to find.
        const auto folder = torq::File::createTempFile ("locking");
        folder.createDirectory();
        const auto wav = folder.getChildFile ("fixed.wav");
        auto onDisk = locking;

        for (auto& c : onDisk.tracks[0].clips)
            c.source = wav;

        const auto file = folder.getChildFile ("locking.tqsession");
        const auto wrote = AudioFileIO::save (*silence (48000), rate, wav, 24, engine.formatManager).isEmpty() && SessionFile::save (onDisk, file).isEmpty();
        const auto loaded = SessionFile::load (file, engine.formatManager);
        folder.deleteRecursively();
        check (wrote && loaded.state.tracks.size() == 1 && loaded.state.tracks[0].clips.size() == 2
                   && loaded.state.tracks[0].clips[0].locked && ! loaded.state.tracks[0].clips[1].locked,
               "locking: session files keep which clips are locked");

        engine.session.reset (locking, {});
        view.zoomToRange ({ 0, 96000 });
        Mouse::settle();
        const auto lockFrames = view.getVisibleFrames();
        const auto lockX = [&] (torq::int64 frame)
        {
            return (float) MultitrackView::headerWidth + (float) (((double) frame - lockFrames.getStart()) / (lockFrames.getLength() / timelineWidth));
        };
        const auto positions = [&]
        {
            std::vector<torq::int64> where;

            for (auto& c : engine.session.getState()->tracks[0].clips)
                where.push_back (c.position);

            return where;
        };

        const auto before = positions();
        const auto steps = engine.session.getUndoDescription();
        mouse.drag ({ lockX (24000), bodyY }, { lockX (30000), bodyY });
        const auto draggedLocked = positions() == before && view.getSelectedClip() == fixed && view.areSelectedClipsLocked();
        mouse.click ({ lockX (70000), bodyY }, torq::ModifierKeys::shiftModifier);
        mouse.drag ({ lockX (70000), bodyY }, { lockX (80000), bodyY });
        view.nudge (true);
        const auto groupStayed = positions() == before && engine.session.getUndoDescription() == steps && ! view.areSelectedClipsLocked();
        check (draggedLocked && groupStayed,
               "locking: through the view a locked clip is selected but not dragged, and clips selected with one don't move or nudge");

        view.deleteSelectedClip();
        const auto deletedLoose = engine.session.getState()->tracks[0].clips.size() == 1 && engine.session.getUndoDescription() == "Delete Clip";
        mouse.click ({ lockX (24000), bodyY });
        view.setSelectedClipsLocked (false);
        Mouse::settle();
        const auto unlocked = engine.session.getUndoDescription() == "Unlock Clip" && ! view.areSelectedClipsLocked();
        mouse.drag ({ lockX (24000), bodyY }, { lockX (30000), bodyY });
        check (deletedLoose && unlocked && engine.session.getState()->tracks[0].clips[0].position > 0,
               "locking: deleting the selection leaves the locked clip; unlocked (an undo step) it drags again");
    }

    // Muted clips: muting from the view, still editable, and kept in session files.
    {
        SessionState quiet;
        quiet.sampleRate = rate;
        quiet.addTrack();
        const auto hushed = SessionEdits::addClip (quiet, 0, torq::File ("/tmp/hushed.wav"), silence (48000), 0);
        engine.session.reset (quiet, {});
        view.zoomToRange ({ 0, 96000 });
        Mouse::settle();
        const auto muteFrames = view.getVisibleFrames();
        const auto muteX = [&] (torq::int64 frame)
        {
            return (float) MultitrackView::headerWidth + (float) (((double) frame - muteFrames.getStart()) / (muteFrames.getLength() / timelineWidth));
        };

        mouse.click ({ muteX (24000), bodyY });
        view.setSelectedClipsMuted (true);
        Mouse::settle();
        const auto mutedNow = engine.session.getUndoDescription() == "Mute Clip" && view.areSelectedClipsMuted()
                              && engine.session.getState()->tracks[0].clips[0].muted;
        mouse.drag ({ muteX (24000), bodyY }, { muteX (30000), bodyY });
        const auto movedMuted = engine.session.getState()->tracks[0].clips[0].position > 0 && engine.session.getState()->tracks[0].clips[0].muted;

        const auto folder = torq::File::createTempFile ("muting");
        folder.createDirectory();
        const auto wav = folder.getChildFile ("hushed.wav");
        auto onDisk = *engine.session.getState();
        onDisk.tracks[0].clips[0].source = wav;
        SessionEdits::addClip (onDisk, 0, wav, silence (48000), 60000);
        const auto file = folder.getChildFile ("muting.tqsession");
        const auto wrote = AudioFileIO::save (*silence (48000), rate, wav, 24, engine.formatManager).isEmpty()
                           && SessionFile::save (onDisk, file).isEmpty();
        const auto loaded = SessionFile::load (file, engine.formatManager);
        folder.deleteRecursively();

        view.setSelectedClipsMuted (false);
        Mouse::settle();
        check (mutedNow && movedMuted && wrote && loaded.state.tracks[0].clips.size() == 2 && loaded.state.tracks[0].clips[0].muted
                   && ! loaded.state.tracks[0].clips[1].muted && engine.session.getUndoDescription() == "Unmute Clip"
                   && ! view.areSelectedClipsMuted() && view.getSelectedClip() == hushed,
               "clip mute: muting and unmuting from the view as undo steps, a muted clip still drags, and session files keep it");
    }

    // Clip colours: their own or the track's, chosen for the selection, and kept in session files.
    {
        SessionState painted;
        painted.sampleRate = rate;
        painted.addTrack();
        const auto first = SessionEdits::addClip (painted, 0, torq::File ("/tmp/first.wav"), silence (24000), 0);
        const auto second = SessionEdits::addClip (painted, 0, torq::File ("/tmp/second.wav"), silence (24000), 48000);
        const auto& paintedTrack = painted.tracks[0];
        const auto trackColour = TrackColours::of (paintedTrack.clips[0], paintedTrack, 0) == TrackColours::of (paintedTrack, 0);
        SessionEdits::setClipLocked (painted, first, true);
        const auto own = SessionEdits::setClipColour (painted, first, 3) && ! SessionEdits::setClipColour (painted, first, 3)
                         && TrackColours::of (painted.tracks[0].clips[0], painted.tracks[0], 0) == torq::Colour (TrackColours::palette[3].argb);
        auto outside = painted;
        SessionEdits::setClipColour (outside, first, 42);
        check (trackColour && own && outside.tracks[0].clips[0].colour == -1,
               "clip colours: a clip takes its track's colour until it has its own, locked or not; one outside the palette means the track's");

        engine.session.reset (painted, {});
        view.zoomToRange ({ 0, 96000 });
        Mouse::settle();
        const auto paintFrames = view.getVisibleFrames();
        const auto paintX = [&] (torq::int64 frame)
        {
            return (float) MultitrackView::headerWidth + (float) (((double) frame - paintFrames.getStart()) / (paintFrames.getLength() / timelineWidth));
        };

        mouse.click ({ paintX (12000), bodyY });
        mouse.click ({ paintX (60000), bodyY }, torq::ModifierKeys::shiftModifier);
        view.setSelectedClipsColour (6);
        Mouse::settle();
        const auto both = engine.session.getUndoDescription() == "Clip Colour" && engine.session.getState()->tracks[0].clips[0].colour == 6
                          && engine.session.getState()->tracks[0].clips[1].colour == 6;

        const auto folder = torq::File::createTempFile ("painting");
        folder.createDirectory();
        const auto wav = folder.getChildFile ("painted.wav");
        auto onDisk = *engine.session.getState();
        onDisk.tracks[0].clips[1].colour = -1;

        for (auto& c : onDisk.tracks[0].clips)
            c.source = wav;

        const auto file = folder.getChildFile ("painting.tqsession");
        const auto wrote = AudioFileIO::save (*silence (24000), rate, wav, 24, engine.formatManager).isEmpty()
                           && SessionFile::save (onDisk, file).isEmpty();
        const auto loaded = SessionFile::load (file, engine.formatManager);
        folder.deleteRecursively();
        check (both && second != 0 && wrote && loaded.state.tracks[0].clips.size() == 2 && loaded.state.tracks[0].clips[0].colour == 6
                   && loaded.state.tracks[0].clips[1].colour == -1,
               "clip colours: chosen for every selected clip as one undo step, and kept in session files");
    }

    // Duplicating a track from the view.
    {
        SessionState two;
        two.sampleRate = rate;
        two.addTrack().name = "Lead";
        two.addTrack().name = "Pad";
        SessionEdits::addClip (two, 0, torq::File ("/tmp/lead.wav"), silence (4800), 0);
        engine.session.reset (two, {});
        Mouse::settle();
        mouse.click ({ (float) MultitrackView::headerWidth + 500.0f, bodyY });   // an empty spot in the first lane
        const auto copyId = view.duplicateSelectedTrack();
        Mouse::settle();
        const auto st = engine.session.getState();
        check (copyId != 0 && st->tracks.size() == 3 && st->tracks[1].id == copyId && st->tracks[1].name == "Lead Copy"
                   && st->tracks[1].clips.size() == 1 && view.getSelectedTrack() == 1 && engine.session.getUndoDescription() == "Duplicate Track",
               "duplicate track: from the view as one undo step, with the copy selected");
    }

    // Hidden tracks: left out of the lanes, the rest closing up, and shown again.
    {
        SessionState three;
        three.sampleRate = rate;

        for (auto trackName : { "A", "B", "C" })
            three.addTrack().name = trackName;

        std::vector<torq::uint32> clipIds;

        for (int t = 0; t < 3; ++t)
            clipIds.push_back (SessionEdits::addClip (three, t, torq::File ("/tmp/hide.wav"), silence (96000), 0));

        engine.session.reset (three, {});
        view.zoomToRange ({ 0, 96000 });
        Mouse::settle();
        const auto hideFrames = view.getVisibleFrames();
        const auto hideX = (float) MultitrackView::headerWidth + (float) ((48000.0 - hideFrames.getStart()) / (hideFrames.getLength() / timelineWidth));
        const auto rowY = [] (int row) { return (float) (MultitrackView::rulerHeight + row * MultitrackView::trackHeight + 60); };
        const auto shownHeaders = [&]
        {
            auto count = 0;

            for (auto* area : view.getChildren())
                for (auto* child : area->getChildren())
                    count += child->getNumChildComponents() > 3 && child->isVisible() ? 1 : 0;

            return count;
        };

        mouse.click ({ hideX, rowY (1) });
        const auto bId = engine.session.getState()->tracks[1].id;
        const auto pickedB = view.getSelectedClip() == clipIds[1];
        view.setTrackHidden (bId, true);
        Mouse::settle();
        const auto hiddenStep = engine.session.getUndoDescription() == "Hide Track" && view.getSelectedClips().empty() && shownHeaders() == 2;
        mouse.click ({ hideX, rowY (1) });
        check (pickedB && hiddenStep && view.getSelectedClip() == clipIds[2] && view.getSelectedTrack() == 2,
               "hiding: a hidden track leaves the lanes and the selection, and the track below takes its row");

        view.showClip (clipIds[1]);
        Mouse::settle();
        const auto backByClip = ! engine.session.getState()->tracks[1].hidden && view.getSelectedClip() == clipIds[1] && shownHeaders() == 3;
        view.setTrackHidden (bId, true);
        view.setTrackHidden (engine.session.getState()->tracks[0].id, true);
        Mouse::settle();
        const auto allShown = view.showAllTracks() && engine.session.getUndoDescription() == "Show All Tracks" && ! view.showAllTracks();
        Mouse::settle();
        check (backByClip && allShown && shownHeaders() == 3,
               "hiding: going to a hidden track's clip shows the track again, and Show All Tracks shows them all as one undo step");

        SessionState bare;
        bare.addTrack().hidden = true;
        bare.addTrack();
        const auto file = torq::File::createTempFile (".tqsession");
        const auto error = SessionFile::save (bare, file);
        const auto loaded = SessionFile::load (file, engine.formatManager);
        file.deleteFile();
        check (error.isEmpty() && loaded.state.tracks.size() == 2 && loaded.state.tracks[0].hidden && ! loaded.state.tracks[1].hidden,
               "hiding: session files keep which tracks are hidden");
    }

    // Selecting a track's clips, or those after the cursor, never on hidden tracks.
    {
        SessionState grid;
        grid.sampleRate = rate;
        std::vector<std::vector<torq::uint32>> ids (3);

        for (int t = 0; t < 3; ++t)
        {
            grid.addTrack();

            for (torq::int64 at : { 0, 48000, 96000 })
                ids[(size_t) t].push_back (SessionEdits::addClip (grid, t, torq::File ("/tmp/grid.wav"), silence (24000), at));
        }

        grid.tracks[2].hidden = true;
        engine.session.reset (grid, {});
        view.zoomToRange ({ 0, 144000 });
        Mouse::settle();
        const auto selection = [&] { auto v = view.getSelectedClips(); std::sort (v.begin(), v.end()); return v; };
        const auto sorted = [] (std::vector<torq::uint32> v) { std::sort (v.begin(), v.end()); return v; };

        view.selectAllClips();
        const auto all = selection() == sorted ({ ids[0][0], ids[0][1], ids[0][2], ids[1][0], ids[1][1], ids[1][2] });
        mouse.click ({ (float) MultitrackView::headerWidth + 5.0f, (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight + 60) });
        const auto onTrack = view.selectClipsOnTrack() && selection() == sorted ({ ids[1][0], ids[1][1], ids[1][2] });
        view.setCursor (40000);
        view.selectClipsAfterCursor();
        const auto after = selection() == sorted ({ ids[0][1], ids[0][2], ids[1][1], ids[1][2] });
        check (all && onTrack && after,
               "selecting: all clips, a track's clips and the clips after the cursor, none of them on a hidden track");

        // Clips playing any part of the time range: [20000, 50000) catches the ends of the first
        // clips and the starts of the second; a range between clips, touching both, catches none.
        view.setTimeSelection ({ 20000, 50000 });
        const auto inRange = view.selectClipsInRange() && selection() == sorted ({ ids[0][0], ids[0][1], ids[1][0], ids[1][1] });
        view.setTimeSelection ({ 24000, 48000 });
        const auto between = view.selectClipsInRange() && view.getSelectedClips().empty();
        view.selectAllClips();
        view.setTimeSelection ({});
        const auto noRange = ! view.selectClipsInRange() && view.getSelectedClips().size() == 6;
        check (inRange && between && noRange,
               "selecting: the clips that play part of the time range, not those only touching it, none on a hidden track; nothing without a range");

        // Clips in the region at the cursor: the same clips as the range test, through a region.
        auto withRegion = *engine.session.getState();
        withRegion.markers = { { 20000, 30000, "Bridge" } };
        engine.session.apply (std::move (withRegion), "Region");
        view.setCursor (30000);
        const auto inRegion = view.selectClipsInRegion() && view.getTimeSelection() == torq::Range<torq::int64> (20000, 50000)
                              && selection() == sorted ({ ids[0][0], ids[0][1], ids[1][0], ids[1][1] });
        view.setCursor (60000);
        const auto outside = ! view.selectClipsInRegion() && view.getTimeSelection() == torq::Range<torq::int64> (20000, 50000);
        check (inRegion && outside, "selecting: the region at the cursor and the clips that play part of it; nothing outside a region");

        auto twoRegions = *engine.session.getState();
        twoRegions.markers = { { 20000, 30000, "Bridge" }, { 90000, 10000, "Outro" } };
        engine.session.apply (std::move (twoRegions), "Regions");
        view.setTimeSelection ({});
        view.setCursor (0);
        const auto first = view.selectAdjacentRegion (true) && view.getTimeSelection() == torq::Range<torq::int64> (20000, 50000);
        const auto second = view.selectAdjacentRegion (true) && view.getTimeSelection() == torq::Range<torq::int64> (90000, 100000);
        const auto noThird = ! view.selectAdjacentRegion (true) && view.getTimeSelection() == torq::Range<torq::int64> (90000, 100000);
        const auto back = view.selectAdjacentRegion (false) && view.getTimeSelection() == torq::Range<torq::int64> (20000, 50000);
        check (first && second && noThird && back, "selecting: next and previous region from the cursor, then from the selected region");
    }

    // Moving the selected clips to the cursor, keeping their spacing.
    {
        SessionState spaced;
        spaced.sampleRate = rate;
        spaced.addTrack();
        spaced.addTrack();
        const auto upper = SessionEdits::addClip (spaced, 0, torq::File ("/tmp/upper.wav"), silence (8000), 10000);
        const auto lower = SessionEdits::addClip (spaced, 1, torq::File ("/tmp/lower.wav"), silence (8000), 30000);
        engine.session.reset (spaced, {});
        Mouse::settle();
        const auto at = [&] (torq::uint32 id)
        {
            const auto where = engine.session.getState()->findClip (id);
            return std::pair (where->first, engine.session.getState()->tracks[(size_t) where->first].clips[(size_t) where->second].position);
        };

        view.selectAllClips();
        view.setCursor (50000);
        const auto moved = view.moveSelectedClipsToCursor() && at (upper) == std::pair (0, (torq::int64) 50000)
                           && at (lower) == std::pair (1, (torq::int64) 70000) && engine.session.getUndoDescription() == "Move Clips to Cursor";
        const auto again = ! view.moveSelectedClipsToCursor();
        Mouse::settle();
        view.setSelectedClipsLocked (true);
        Mouse::settle();
        view.setCursor (0);
        const auto refused = ! view.moveSelectedClipsToCursor() && at (upper).second == 50000;
        check (moved && again && refused,
               "move to cursor: the selected clips move together, the earliest to the cursor, as one undo step; not when there already or locked");
    }

    // Trimming the selected clips the cursor is in to the cursor.
    {
        SessionState spans;
        spans.sampleRate = rate;
        spans.addTrack();
        spans.addTrack();
        spans.addTrack();
        const auto a = SessionEdits::addClip (spans, 0, torq::File ("/tmp/a.wav"), silence (8000), 10000);   // [10000, 18000)
        const auto b = SessionEdits::addClip (spans, 1, torq::File ("/tmp/b.wav"), silence (8000), 12000);   // [12000, 20000)
        const auto c = SessionEdits::addClip (spans, 0, torq::File ("/tmp/c.wav"), silence (8000), 30000);   // past the cursor
        const auto d = SessionEdits::addClip (spans, 2, torq::File ("/tmp/d.wav"), silence (8000), 11000);   // locked
        SessionEdits::setClipLocked (spans, d, true);
        engine.session.reset (spans, {});
        Mouse::settle();
        const auto span = [&] (torq::uint32 id)
        {
            const auto& found = clip (id);
            return std::tuple (found.position, found.getEnd(), found.offset);
        };

        view.selectAllClips();
        view.setCursor (14000);
        const auto starts = view.trimSelectedClipsToCursor (true) == 2 && span (a) == std::tuple<torq::int64, torq::int64, torq::int64> (14000, 18000, 4000)
                            && span (b) == std::tuple<torq::int64, torq::int64, torq::int64> (14000, 20000, 2000)
                            && span (c) == std::tuple<torq::int64, torq::int64, torq::int64> (30000, 38000, 0)
                            && span (d) == std::tuple<torq::int64, torq::int64, torq::int64> (11000, 19000, 0)
                            && engine.session.getUndoDescription() == "Trim Start of Clips to Cursor";
        engine.session.undo();
        Mouse::settle();

        view.selectAllClips();
        view.setCursor (16000);
        const auto ends = view.trimSelectedClipsToCursor (false) == 2 && span (a) == std::tuple<torq::int64, torq::int64, torq::int64> (10000, 16000, 0)
                          && span (b) == std::tuple<torq::int64, torq::int64, torq::int64> (12000, 16000, 0)
                          && engine.session.getUndoDescription() == "Trim End of Clips to Cursor";
        engine.session.undo();
        Mouse::settle();

        // One clip alone; at a clip's edge, or outside every clip, nothing is trimmed and no step added.
        view.showClip (a);
        view.setCursor (15000);
        const auto one = view.trimSelectedClipsToCursor (true) == 1 && engine.session.getUndoDescription() == "Trim Start to Cursor";
        engine.session.undo();
        Mouse::settle();
        view.selectAllClips();
        view.setCursor (10000);
        const auto atEdge = view.trimSelectedClipsToCursor (true) == 0 && ! engine.session.canUndo();
        view.setCursor (25000);
        const auto outside = view.trimSelectedClipsToCursor (false) == 0 && ! engine.session.canUndo();
        check (starts && ends && one && atEdge && outside,
               "trim to cursor: the selected clips the cursor is in start or end there, as one undo step; not locked clips, nor clips it isn't inside");
    }

    // Duplicating the time range: a copy right after it, moving what follows on.
    {
        SessionState piece;
        piece.sampleRate = rate;
        piece.addTrack();
        piece.addTrack();
        SessionEdits::addClip (piece, 0, torq::File ("/tmp/hook.wav"), silence (8000), 10000);   // [10000, 18000)
        const auto later = SessionEdits::addClip (piece, 1, torq::File ("/tmp/later.wav"), silence (4000), 30000);
        piece.markers = { { 12000, 0, "Hook" } };
        engine.session.reset (piece, {});
        Mouse::settle();
        const auto pasteBefore = view.canPasteTime();
        const auto clipStarts = [&] (int lane)
        {
            std::vector<torq::int64> v;

            for (auto& c : engine.session.getState()->tracks[(size_t) lane].clips)
                v.push_back (c.position);

            std::sort (v.begin(), v.end());
            return v;
        };

        view.setTimeSelection ({ 8000, 20000 });
        const auto once = view.duplicateTimeSelection() && clipStarts (0) == std::vector<torq::int64> { 10000, 22000 }
                          && clip (later).position == 42000 && engine.session.getState()->markers.size() == 2
                          && engine.session.getState()->markers[1].start == 24000 && engine.session.getState()->markers[1].name == "Hook"
                          && view.getTimeSelection() == torq::Range<torq::int64> (20000, 32000) && view.getCursor() == 20000
                          && engine.session.getUndoDescription() == "Duplicate Time" && view.canPasteTime() == pasteBefore;
        const auto twice = view.duplicateTimeSelection() && clipStarts (0) == std::vector<torq::int64> { 10000, 22000, 34000 }
                           && clip (later).position == 54000;
        engine.session.undo();
        engine.session.undo();
        view.setTimeSelection ({});
        const auto without = ! view.duplicateTimeSelection() && clipStarts (0) == std::vector<torq::int64> { 10000 } && clip (later).position == 30000;
        check (once && twice && without,
               "duplicate time: the range's clips and markers repeated right after it, what follows moved on, the copy selected for the next; the copied time untouched");
    }

    // Moving the track selection up and down, past hidden tracks, the lane and its header scrolled into view.
    {
        SessionState many;
        many.sampleRate = rate;

        for (int i = 0; i < 6; ++i)
            many.addTrack();

        many.tracks[3].hidden = true;
        engine.session.reset (many, {});
        MultitrackView tall (engine);
        tall.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        tall.setVisible (true);
        Mouse::settle();

        std::vector<int> visited;

        while (tall.selectAdjacentTrack (true))
            visited.push_back (tall.getSelectedTrack());

        // The header at the top of the lanes is now the last track's: clicking it keeps that track.
        const auto top = torq::Point<int> (40, MultitrackView::rulerHeight + 10);
        auto* header = tall.getComponentAt (top);
        auto headerOk = false;

        if (header != nullptr && header != &tall)
        {
            const auto local = header->getLocalPoint (&tall, top).toFloat();
            const auto now = torq::Time::getCurrentTime();
            header->mouseDown ({ torq::Desktop::getInstance().getMainMouseSource(), local, torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier),
                                 torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                 torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                 torq::MouseInputSource::defaultTiltY, header, header, now, local, now, 1, false });
            headerOk = tall.getSelectedTrack() == 5;
        }

        std::vector<int> back;

        while (tall.selectAdjacentTrack (false))
            back.push_back (tall.getSelectedTrack());

        check (visited == std::vector<int> { 0, 1, 2, 4, 5 } && headerOk && back == std::vector<int> { 4, 2, 1, 0 },
               "track selection: down and up through the shown tracks, skipping a hidden one, its lane and header scrolled into view together");
    }

    // Clearing every solo or mute at once.
    {
        SessionState loud;
        loud.sampleRate = rate;
        loud.addTrack().solo = true;
        loud.addTrack().mute = true;
        loud.addBus().solo = true;
        auto& folder = loud.addFolder();
        folder.mute = true;
        folder.solo = true;
        engine.session.reset (loud, {});
        const auto tracks = [&] () -> const std::vector<SessionTrack>& { return engine.session.getState()->tracks; };

        const auto unsoloed = view.clearAllSolos() && ! engine.session.getState()->anySolo() && tracks()[1].mute && tracks()[3].mute
                              && engine.session.getUndoDescription() == "Unsolo All";
        const auto unmuted = view.clearAllMutes() && ! tracks()[1].mute && ! tracks()[3].mute && engine.session.getUndoDescription() == "Unmute All";
        const auto nothingLeft = ! view.clearAllSolos() && ! view.clearAllMutes() && engine.session.getUndoDescription() == "Unmute All";
        engine.session.undo();
        engine.session.undo();
        const auto back = tracks()[0].solo && tracks()[1].mute && tracks()[2].solo && tracks()[3].mute && tracks()[3].solo;
        check (unsoloed && unmuted && nothingLeft && back,
               "unsolo and unmute all: every track's, bus's and folder's solo or mute cleared as one undo step each; nothing when none is set");
    }

    // A region from the selected clips.
    {
        SessionState spread;
        spread.sampleRate = rate;
        spread.addTrack();
        spread.addTrack();
        const auto early = SessionEdits::addClip (spread, 0, torq::File ("/tmp/intro.wav"), silence (8000), 10000);
        SessionEdits::addClip (spread, 1, torq::File ("/tmp/pad.wav"), silence (30000), 14000);   // ends last, at 44000
        spread.markers = { { 5000, 0, "Count" } };
        engine.session.reset (spread, {});
        Mouse::settle();

        view.selectAllClips();
        const auto both = view.addRegionFromSelectedClips() && engine.session.getState()->markers.size() == 2
                          && engine.session.getState()->markers[1] == Marker { 10000, 34000, "Region 01" }
                          && engine.session.getUndoDescription() == "Add Region 01";
        view.showClip (early);
        const auto one = view.addRegionFromSelectedClips() && engine.session.getState()->markers.size() == 3
                         && engine.session.getState()->markers[1] == Marker { 10000, 8000, "intro" };
        view.setTimeSelection ({ 60000, 70000 });
        view.selectClipsInRange();
        view.setTimeSelection ({});
        const auto none = ! view.addRegionFromSelectedClips() && engine.session.getState()->markers.size() == 3;
        check (both && one && none,
               "region from clips: spans the selected clips, named after the clip when there is one, as an undo step; nothing with none selected");
    }

    // Selecting the next and previous clip along a track.
    {
        SessionState row;
        row.sampleRate = rate;
        row.addTrack();
        row.addTrack();
        const auto middle = SessionEdits::addClip (row, 0, torq::File ("/tmp/m.wav"), silence (4000), 30000);
        const auto first = SessionEdits::addClip (row, 0, torq::File ("/tmp/f.wav"), silence (4000), 10000);
        const auto last = SessionEdits::addClip (row, 0, torq::File ("/tmp/l.wav"), silence (4000), 50000);
        SessionEdits::addClip (row, 1, torq::File ("/tmp/o.wav"), silence (4000), 20000);
        engine.session.reset (row, {});
        Mouse::settle();

        view.showClip (first);
        std::vector<torq::uint32> visited;

        while (view.selectAdjacentClip (true))
            visited.push_back (view.getSelectedClip());

        const auto back = view.selectAdjacentClip (false) && view.getSelectedClip() == middle && view.getCursor() == 30000
                          && view.getSelectedClips().size() == 1;
        check (visited == std::vector<torq::uint32> { middle, last } && back,
               "next clip: steps along the selected clip's track in time order, stopping at the last; previous steps back, cursor at its start");

        // With no clip selected: from the cursor on the selected track.
        const auto none = [&]
        {
            view.setTimeSelection ({ 60000, 70000 });
            view.selectClipsInRange();
            view.setTimeSelection ({});
        };
        none();
        view.setCursor (25000);
        const auto after = view.getSelectedClip() == 0 && view.selectAdjacentClip (true) && view.getSelectedClip() == middle;
        none();
        view.setCursor (25000);
        const auto before = view.selectAdjacentClip (false) && view.getSelectedClip() == first;
        none();
        view.setCursor (60000);
        const auto nothing = ! view.selectAdjacentClip (true) && view.getSelectedClip() == 0;
        check (after && before && nothing,
               "next clip: with none selected, the first clip at or after the cursor on the selected track, or the last before it; nothing past the end");
    }

    // Closing the gaps on a track: in time order, around a locked clip, leaving overlaps.
    {
        SessionState gappy;
        gappy.sampleRate = rate;
        gappy.addTrack();
        gappy.addTrack();
        // Added out of order: 1000-2000, 5000-6000 (locked), 3000-4000, 8000-9000 overlapping 8500-9500.
        const auto b = SessionEdits::addClip (gappy, 0, torq::File ("/tmp/b.wav"), silence (1000), 5000);
        const auto a = SessionEdits::addClip (gappy, 0, torq::File ("/tmp/a.wav"), silence (1000), 1000);
        const auto c = SessionEdits::addClip (gappy, 0, torq::File ("/tmp/c.wav"), silence (1000), 8000);
        const auto d = SessionEdits::addClip (gappy, 0, torq::File ("/tmp/d.wav"), silence (1000), 8500);
        const auto e = SessionEdits::addClip (gappy, 0, torq::File ("/tmp/e.wav"), silence (1000), 3000);
        const auto other = SessionEdits::addClip (gappy, 1, torq::File ("/tmp/other.wav"), silence (1000), 7000);
        SessionEdits::setClipLocked (gappy, b, true);
        auto closed = gappy;
        const auto moved = SessionEdits::closeGaps (closed, 0);
        const auto pos = [&closed] (torq::uint32 id)
        {
            const auto where = closed.findClip (id);
            return closed.tracks[(size_t) where->first].clips[(size_t) where->second].position;
        };
        check (moved == 3 && pos (a) == 1000 && pos (e) == 2000 && pos (b) == 5000 && pos (c) == 6000 && pos (d) == 6500 && pos (other) == 7000
                   && SessionEdits::closeGaps (closed, 0) == 0 && SessionEdits::closeGaps (closed, 7) == 0,
               "close gaps: clips close up in time order from the first, around a locked one, keeping an overlap, other tracks untouched");

        engine.session.reset (gappy, {});
        Mouse::settle();
        mouse.click ({ (float) MultitrackView::headerWidth + 900.0f, bodyY });   // the first lane, past its clips
        const auto viaView = view.closeGapsOnSelectedTrack() && engine.session.getUndoDescription() == "Close Gaps"
                             && ! view.closeGapsOnSelectedTrack();
        check (viaView, "close gaps: on the selected track as one undo step, and nothing the second time");
    }

    // Zero crossings: a square wave changing sign every 50 frames, and a channel that keeps the
    // sum from ever crossing.
    {
        torq::AudioBuffer<float> square (2, 1000);

        for (int i = 0; i < 1000; ++i)
        {
            square.setSample (0, i, (i / 50) % 2 == 0 ? 0.5f : -0.5f);
            square.setSample (1, i, 0.0f);
        }

        auto lifted = square;

        for (int i = 0; i < 1000; ++i)
            lifted.setSample (1, i, 0.6f);

        SessionClip squareClip;
        squareClip.audio = AudioEdits::fromBuffer (std::move (square));
        squareClip.position = 1000;
        squareClip.offset = 100;   // session frame 1000 plays audio frame 100
        squareClip.length = 800;
        auto steady = squareClip;
        steady.audio = AudioEdits::fromBuffer (std::move (lifted));

        // Audio sign changes at 150, 200, 250...: session frames 1050, 1100, 1150.
        check (SessionEdits::zeroCrossingNear (squareClip, 1062, 240) == 1050 && SessionEdits::zeroCrossingNear (squareClip, 1080, 240) == 1100
                   && SessionEdits::zeroCrossingNear (squareClip, 1062, 5) == 1062 && SessionEdits::zeroCrossingNear (steady, 1062, 240) == 1062
                   && SessionEdits::zeroCrossingNear (squareClip, 905, 10) == 905,
               "zero crossings: the nearest one within reach, by the channels' sum, inside the audio, else the frame itself");

        SessionState crossing;
        crossing.sampleRate = rate;
        crossing.addTrack();
        squareClip.id = crossing.nextId++;
        crossing.tracks[0].clips.push_back (squareClip);
        engine.session.reset (crossing, {});
        view.zoomToRange ({ 900, 1900 });
        Mouse::settle();
        const auto zeroFrames = view.getVisibleFrames();
        mouse.click ({ (float) MultitrackView::headerWidth + (float) ((1300.0 - zeroFrames.getStart()) / (zeroFrames.getLength() / timelineWidth)), bodyY });
        view.setCursor (1062);
        view.setFindingZeroCrossings (true);
        view.splitSelectedClip();
        Mouse::settle();
        const auto atCrossing = engine.session.getState()->tracks[0].clips.size() == 2 && engine.session.getState()->tracks[0].clips[0].getEnd() == 1050;
        engine.session.undo();
        Mouse::settle();
        view.setFindingZeroCrossings (false);
        view.splitSelectedClip();
        Mouse::settle();
        check (atCrossing && engine.session.getState()->tracks[0].clips[0].getEnd() == 1062,
               "zero crossings: with the option on a split lands on the nearest crossing, without it at the cursor");
    }

    {
        // The overview strip spans the session (at least a minute) and scrolls the lanes, keeping the zoom.
        SessionState overviewed;
        overviewed.sampleRate = rate;
        overviewed.addTrack();
        SessionEdits::addClip (overviewed, 0, torq::File ("/tmp/o.wav"), silence (480000), 0);
        engine.session.reset (overviewed, {});
        view.zoomToRange ({ 0, 96000 });
        Mouse::settle();
        SessionOverview overview (engine, view);
        overview.setSize (600, SessionOverview::height);
        const auto span = view.getVisibleFrames().getLength();
        const auto press = [&] (float px, bool dragged)
        {
            const auto now = torq::Time::getCurrentTime();
            const torq::Point<float> at { px, 10.0f };
            const torq::MouseEvent e { torq::Desktop::getInstance().getMainMouseSource(), at, torq::ModifierKeys::leftButtonModifier,
                                       torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                       torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                       torq::MouseInputSource::defaultTiltY, &overview, &overview, now, at, now, 1, dragged };
            dragged ? overview.mouseDrag (e) : overview.mouseDown (e);
        };

        check (torq::exactlyEqual (overview.getTotalFrames(), rate * 60.0) && overview.frameAt (300.0f) == (torq::int64) (rate * 30.0)
                   && std::abs (overview.xFor (rate * 15.0) - 150.0f) < 0.001f,
               "overview: a ten-second session spans the one-minute floor across the strip");
        press (300.0f, false);
        const auto clicked = view.getVisibleFrames();
        press (590.0f, true);
        const auto dragged = view.getVisibleFrames();
        press (0.0f, true);
        const auto atStart = view.getVisibleFrames();
        check (std::abs (clicked.getStart() - (rate * 30.0 - span / 2.0)) < 1.0 && std::abs (clicked.getLength() - span) < 1.0e-6
                   && std::abs (dragged.getStart() - (rate * 59.0 - span / 2.0)) < 1.0 && torq::exactlyEqual (atStart.getStart(), 0.0),
               "overview: clicking centres the lanes there, dragging follows, the start stops at zero, the zoom stays");

        // The frame's right edge zooms the lanes out, its left edge staying put (TimeViewStrip).
        const auto edge = overview.getViewFrame().getRight();
        press (edge - 1.0f, false);
        press (edge + 59.0f, true);
        const auto zoomed = view.getVisibleFrames();
        check (std::abs (zoomed.getStart() - atStart.getStart()) < 1.0 && std::abs (zoomed.getEnd() - (atStart.getEnd() + rate * 6.0)) < rate * 0.2,
               "overview: dragging the frame's right edge zooms the lanes out by as much, the start staying put");
        view.showFrames (atStart);

        // A software image: Direct2D's, on Windows, holds what is drawn until the Graphics goes.
        torq::Image strip (torq::Image::ARGB, 600, SessionOverview::height, true, torq::SoftwareImageType());
        torq::Graphics g (strip);
        overview.paint (g);
        check (strip.getPixelAt (30, 4) != strip.getPixelAt (300, 4),
               "overview: the clip is drawn where it lies in the session (" + strip.getPixelAt (30, 4).toDisplayString (true) + " on it, "
                   + strip.getPixelAt (300, 4).toDisplayString (true) + " past it; "
                   + torq::String ((int) engine.session.getState()->tracks.size()) + " tracks)");
    }

    {
        // Time edits on the range, from the view: one undo step each.
        SessionState timed;
        timed.sampleRate = rate;
        timed.addTrack();
        timed.addTrack();
        SessionEdits::addClip (timed, 0, torq::File ("/tmp/t1.wav"), silence (96000), 0);
        SessionEdits::addClip (timed, 1, torq::File ("/tmp/t2.wav"), silence (96000), 48000);
        engine.session.reset (timed, {});
        Mouse::settle();
        view.setTimeSelection ({});
        const auto noRange = ! view.clearTimeSelection() && ! view.deleteTimeSelection() && ! view.insertTimeAtSelection();
        view.setTimeSelection ({ 24000, 72000 });
        const auto inserted = view.insertTimeAtSelection();
        const auto insertStep = engine.session.getUndoDescription();
        const auto insertedLength = engine.session.getState()->getLength();
        const auto rangeKept = view.getTimeSelection() == torq::Range<torq::int64> (24000, 72000);
        const auto deleted = view.deleteTimeSelection();
        const auto deleteStep = engine.session.getUndoDescription();
        check (noRange && inserted && insertStep == "Insert Time" && insertedLength == 144000 + 48000 && rangeKept
                   && deleted && deleteStep == "Delete Time" && engine.session.getState()->getLength() == 144000
                   && view.getTimeSelection().isEmpty() && view.getCursor() == 24000,
               "time edits: none without a range; insert time keeps the range over the new time, delete time leaves the cursor at its start");
        view.setTimeSelection ({ 24000, 72000 });
        const auto clearedRange = view.clearTimeSelection();
        check (clearedRange && engine.session.getUndoDescription() == "Clear Range" && engine.session.getState()->tracks[0].clips.size() == 2
                   && engine.session.getState()->getLength() == 144000,
               "time edits: clear range cuts every track across the range, as one step");

        engine.session.reset (timed, {});
        Mouse::settle();
        view.setTimeSelection ({ 24000, 72000 });
        const auto cutDone = view.cutTimeSelection();
        const auto cutStep = engine.session.getUndoDescription();
        const auto afterCut = engine.session.getState()->getLength();
        view.setCursor (0);
        const auto pasteDone = view.pasteTime();
        check (cutDone && cutStep == "Cut Time" && afterCut == 96000 && view.canPasteTime() && pasteDone
                   && engine.session.getUndoDescription() == "Paste Time" && engine.session.getState()->getLength() == 144000
                   && view.getTimeSelection() == torq::Range<torq::int64> (0, 48000) && view.getCursor() == 48000,
               "time edits: cut time takes the range out, paste time puts it in at the cursor, selected, with the cursor after it");

        // On the beat grid, nudging steps follow a tempo change: 90 a minute in threes from bar 2.
        auto changed = timed;
        SessionEdits::setTempoChange (changed, { 2, 90.0, 3 });
        engine.session.reset (changed, {});
        view.zoomToRange ({ 0, 480000 });
        view.setShowBars (true);
        Mouse::settle();
        const auto steps = std::vector<torq::int64> { view.gridStepFrom (300000, true), view.gridStepFrom (300000, false),
                                                      view.gridStepFrom (288000, false), view.gridStepFrom (192000, false) };
        torq::Image ruler (torq::Image::ARGB, view.getWidth(), view.getHeight(), true);
        {
            torq::Graphics g (ruler);
            view.paintEntireComponent (g, false);
        }
        const auto changeX = (int) std::lround ((double) MultitrackView::headerWidth + (192000.0 - view.getVisibleFrames().getStart())
                                                / (view.getVisibleFrames().getLength() / timelineWidth));
        auto marked = false;

        const auto markY = MultitrackView::loopStripHeight + 2;
        for (auto px = changeX - 1; px <= changeX + 1; ++px)
            marked = marked || (ruler.getPixelAt (px, markY).getRed() > 200 && ruler.getPixelAt (px, markY).getBlue() < 140);

        // Time with Bars: the time labels join the bar numbers in the ruler, so the ruler holds more
        // ink (pixels nearer the text colour than the surface; antialiasing leaves few exact ones).
        const auto textPixels = [] (const torq::Image& shot)
        {
            int count = 0;
            const auto nearer = [] (torq::Colour c, torq::Colour a, torq::Colour b)
            {
                const auto d = [c] (torq::Colour o) { return std::abs (c.getRed() - o.getRed()) + std::abs (c.getGreen() - o.getGreen()) + std::abs (c.getBlue() - o.getBlue()); };
                return d (a) < d (b);
            };

            for (int y = 0; y < MultitrackView::timeRulerHeight; ++y)
                for (int col = MultitrackView::headerWidth; col < shot.getWidth(); ++col)
                    if (nearer (shot.getPixelAt (col, y), Theme::text, Theme::surface))
                        ++count;

            return count;
        };
        view.setShowTimeWithBars (true);
        torq::Image both (torq::Image::ARGB, view.getWidth(), view.getHeight(), true);
        {
            torq::Graphics g (both);
            view.paintEntireComponent (g, false);
        }
        const auto timeToo = view.isShowingTimeWithBars() && textPixels (both) > textPixels (ruler);
        view.setShowTimeWithBars (false);

        view.setShowBars (false);
        check (steps == std::vector<torq::int64> { 320000, 288000, 256000, 168000 } && marked && timeToo,
               "tempo map: nudging steps by the beats either side of a tempo change, the ruler marks the change, and Time with Bars adds the time labels under the bars ("
                   + torq::String (textPixels (ruler)) + " to " + torq::String (textPixels (both)) + " text pixels)");

        // Quantizing: to the ruler's marks (two seconds apart here), or in bars and beats to the beats.
        SessionState loose;
        loose.sampleRate = rate;
        loose.addTrack();
        loose.addTrack();
        const auto early = SessionEdits::addClip (loose, 0, torq::File ("/tmp/q1.wav"), silence (10000), 30000);
        const auto middle = SessionEdits::addClip (loose, 1, torq::File ("/tmp/q2.wav"), silence (10000), 150000);
        const auto fixed = SessionEdits::addClip (loose, 0, torq::File ("/tmp/q3.wav"), silence (10000), 250000);
        SessionEdits::setClipLocked (loose, fixed, true);
        const auto startOf = [&] (torq::uint32 id) { return clip (id).position; };
        engine.session.reset (loose, {});
        view.zoomToRange ({ 0, 480000 });
        Mouse::settle();
        view.selectAllClips();
        const auto toSeconds = view.quantizeSelectedClips();
        Mouse::settle();
        const auto secondsStep = engine.session.getUndoDescription();
        const auto onSeconds = startOf (early) == 0 && startOf (middle) == 192000 && startOf (fixed) == 250000;
        engine.session.undo();
        view.setShowBars (true);
        Mouse::settle();
        const auto toBeats = view.quantizeSelectedClips();
        Mouse::settle();
        const auto onBeats = startOf (early) == 24000 && startOf (middle) == 144000 && startOf (fixed) == 250000;
        const auto again = view.quantizeSelectedClips();
        view.setSelectedClipsFadeShape (true, FadeShape::linear);
        Mouse::settle();
        const auto shaped = engine.session.getUndoDescription() == "Fade Out Shape" && clip (early).fadeOutShape == FadeShape::linear
                            && clip (middle).fadeOutShape == FadeShape::linear && clip (fixed).fadeOutShape == FadeShape::sCurve
                            && clip (early).fadeInShape == FadeShape::sCurve;
        view.setShowBars (false);
        check (toSeconds == 2 && secondsStep == "Quantize 2 Clips" && onSeconds && toBeats == 2 && onBeats && again == 0,
               "quantize: selected clips start on the nearest mark, of seconds or of beats; a locked clip stays; nothing left to move the second time");
        check (shaped, "fade shapes: set on the selected clips as one undo step, not on a locked one");

        // Dropped files land on the grid when snapping is on.
        torq::int64 droppedAt = -1;
        view.onFilesDropped = [&droppedAt] (const torq::StringArray&, int, torq::int64 frame) { droppedAt = frame; };
        const auto shownFrames = view.getVisibleFrames();
        const auto dropX = (int) std::lround ((double) MultitrackView::headerWidth + (96000.0 + 900.0 - shownFrames.getStart()) / (shownFrames.getLength() / timelineWidth));
        view.setSnapping (true);
        view.filesDropped ({ "/tmp/drop.wav" }, dropX, (int) bodyY);
        const auto snappedDrop = droppedAt;
        view.setSnapping (false);
        view.filesDropped ({ "/tmp/drop.wav" }, dropX, (int) bodyY);
        view.onFilesDropped = nullptr;
        view.setSnapping (true);
        check (snappedDrop == 96000 && droppedAt != 96000 && std::abs (droppedAt - 96900) < 600,
               "dropping files: with snapping on they land on the grid, without it where they are dropped");
    }

    {
        // Grouped clips: a click on one selects the group, and dragging it moves them all.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addTrack();
        const auto a = SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (48000), 0);
        const auto b = SessionEdits::addClip (s, 0, torq::File ("/tmp/b.wav"), silence (48000), 240000);
        const auto c = SessionEdits::addClip (s, 1, torq::File ("/tmp/c.wav"), silence (48000), 96000);
        engine.session.reset (s, {});
        view.zoomToFit();
        view.setSnapping (false);
        Mouse::settle();
        const auto shown = view.getVisibleFrames();
        const auto at = [&] (torq::int64 frame) { return (float) ((double) MultitrackView::headerWidth + ((double) frame - shown.getStart()) / (shown.getLength() / timelineWidth)); };

        mouse.click ({ at (24000), bodyY });
        mouse.click ({ at (264000), bodyY }, torq::ModifierKeys::shiftModifier);
        const auto couldGroup = view.canGroupSelectedClips();
        view.groupSelectedClips();
        Mouse::settle();
        const auto grouped = engine.session.getUndoDescription() == "Group Clips" && ! view.canGroupSelectedClips() && view.areSelectedClipsGrouped();

        auto withC = *engine.session.getState();
        SessionEdits::groupClips (withC, { a, b, c });
        engine.session.apply (withC, "Group Clips");
        Mouse::settle();
        mouse.click ({ at (150000), bodyY });   // empty lane: nothing selected
        const auto cleared = view.getSelectedClips().empty();
        mouse.click ({ at (24000), bodyY });
        const auto selected = view.getSelectedClips();
        const auto wholeGroup = std::set<torq::uint32> (selected.begin(), selected.end()) == std::set<torq::uint32> { a, b, c };

        mouse.drag ({ at (24000), bodyY }, { at (24000 + 48000), bodyY });
        Mouse::settle();
        const auto position = [&] (torq::uint32 id)
        {
            const auto& st = *engine.session.getState();
            const auto where = st.findClip (id);
            return st.tracks[(size_t) where->first].clips[(size_t) where->second].position;
        };
        const auto moved = position (a);
        const auto together = moved > 40000 && moved < 56000 && position (b) == 240000 + moved && position (c) == 96000 + moved
                              && engine.session.getState()->findClip (c)->first == 1;

        mouse.click ({ at (264000 + moved), bodyY }, torq::ModifierKeys::shiftModifier);   // shift-click: the whole group out
        const auto deselected = view.getSelectedClips().empty();
        mouse.click ({ at (24000 + moved), bodyY });
        view.ungroupSelectedClips();
        Mouse::settle();
        const auto ungroupStep = engine.session.getUndoDescription() == "Ungroup Clips";
        mouse.click ({ at (150000 + moved), bodyY });
        mouse.click ({ at (24000 + moved), bodyY });
        const auto alone = view.getSelectedClips() == std::vector<torq::uint32> { a };
        view.setSnapping (true);

        check (couldGroup && grouped && cleared && wholeGroup && deselected && ungroupStep && alone,
               "clip groups: grouping as an undo step, a click on one clip selecting its whole group across tracks, shift-click taking it out, and ungrouping");
        check (together, "clip groups: dragging one clip moves its whole group by the same amount, each on its own track (moved "
                             + torq::String (moved) + " frames)");
    }

    {
        // Clip gain lines: shown, a click on a clip's line adds a point at the line's value, a
        // drag moves it, Alt-click removes it; hidden, a click on the line selects the clip.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        const auto a = SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (240000), 48000);
        engine.session.reset (s, {});

        // A view of its own, with no track envelopes shown from earlier.
        MultitrackView gainView (engine);
        gainView.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        gainView.zoomToFit();
        gainView.setSnapping (false);
        Mouse gainMouse { gainView };
        Mouse::settle();
        const auto shown = gainView.getVisibleFrames();
        const auto at = [&] (torq::int64 frame) { return (float) ((double) MultitrackView::headerWidth + ((double) frame - shown.getStart()) / (shown.getLength() / timelineWidth)); };
        const auto linePoints = [&] { return engine.session.getState()->tracks[0].clips[0].gainEnvelope.points; };

        // 0 dB is half way down the body, below the 16-pixel title bar and 4 pixels in.
        const auto top = (float) MultitrackView::rulerHeight + 3.0f + 17.0f + 4.0f, bottom = (float) (MultitrackView::rulerHeight + MultitrackView::trackHeight) - 3.0f - 4.0f;
        const auto zeroY = (top + bottom) / 2.0f;
        gainMouse.click ({ at (96000), zeroY });
        const auto hiddenDoesNothing = linePoints().empty() && gainView.getSelectedClips() == std::vector<torq::uint32> { a };

        gainView.setShowClipGain (true);
        Mouse::settle();
        gainMouse.click ({ at (96000), zeroY });
        const auto added = linePoints().size() == 1 && std::abs (linePoints()[0].frame - 48000) < 600 && std::abs (linePoints()[0].value) < 0.5f
                           && engine.session.getUndoDescription() == "Add Clip Gain Point";
        const auto pointAt = linePoints().empty() ? (torq::int64) 48000 : linePoints()[0].frame;   // of the clip's audio
        gainMouse.drag ({ at (pointAt + 48000), zeroY }, { at (192000), bottom });
        const auto dragged = linePoints().size() == 1 && std::abs (linePoints()[0].frame - 144000) < 600
                             && torq::exactlyEqual (linePoints()[0].value, SessionClip::minGainDb)
                             && engine.session.getUndoDescription() == "Move Clip Gain Point";
        const auto gainPoint = torq::Point<float> (at ((linePoints().empty() ? (torq::int64) 144000 : linePoints()[0].frame) + 48000), bottom);
        const auto deletePointer = gainMouse.cursorAt (gainPoint, torq::ModifierKeys::altModifier) == MultitrackView::getDeletePointCursor();
        gainMouse.click (gainPoint, torq::ModifierKeys::altModifier);
        const auto removed = linePoints().empty() && engine.session.getUndoDescription() == "Delete Clip Gain Point";

        // The point dragged stayed selected as it moved, so Delete removes it.
        engine.session.undo();
        Mouse::settle();
        gainMouse.click (gainPoint);
        const auto selectedDeleted = gainView.getNumSelectedPoints() == 1 && gainView.getSelectedClips().empty()
                                  && gainView.deleteSelectedPoints() && linePoints().empty()
                                  && engine.session.getUndoDescription() == "Delete Clip Gain Point";
        Mouse::settle();

        check (hiddenDoesNothing && added && dragged && deletePointer && removed && selectedDeleted,
               "clip gain line: with the lines shown, clicking a clip's line adds a point, dragging moves it (by its clip's audio frames), "
               "with Option held the point shows the delete pointer and a click removes it, and a clicked point is selected for Delete");
    }

    {
        // Folders: Add Folder puts the selected track in a new folder above it; collapsed, the
        // folder's members leave the lanes and the selection, and going to one's clip opens it.
        SessionState three;
        three.sampleRate = rate;

        for (auto trackName : { "A", "B", "C" })
            three.addTrack().name = trackName;

        std::vector<torq::uint32> clipIds;

        for (int t = 0; t < 3; ++t)
            clipIds.push_back (SessionEdits::addClip (three, t, torq::File ("/tmp/folder.wav"), silence (96000), 0));

        engine.session.reset (three, {});
        MultitrackView folderView (engine);
        folderView.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 5 * MultitrackView::trackHeight + 12);
        folderView.setVisible (true);   // so a point finds the header under it
        folderView.zoomToRange ({ 0, 96000 });
        Mouse folderMouse { folderView };
        Mouse::settle();
        const auto frames = folderView.getVisibleFrames();
        const auto clipX = (float) MultitrackView::headerWidth + (float) ((48000.0 - frames.getStart()) / (frames.getLength() / timelineWidth));
        const auto rowY = [] (int row) { return (float) (MultitrackView::rulerHeight + row * MultitrackView::trackHeight + 60); };
        const auto shownHeaders = [&]
        {
            auto count = 0;

            for (auto* area : folderView.getChildren())
                for (auto* child : area->getChildren())
                    count += child->getNumChildComponents() > 3 && child->isVisible() ? 1 : 0;

            return count;
        };

        folderMouse.click ({ clipX, rowY (1) });
        const auto folderId = folderView.addFolder();
        Mouse::settle();
        const auto st = [&]() -> const SessionState& { return *engine.session.getState(); };
        const auto added = engine.session.getUndoDescription() == "Add Folder" && st().tracks.size() == 4 && st().tracks[1].id == folderId
                           && st().tracks[1].isFolder && st().tracks[1].name == "Folder 1" && st().tracks[2].name == "B"
                           && st().tracks[2].folderId == folderId && st().tracks[0].folderId == 0 && shownHeaders() == 4;

        folderMouse.click ({ clipX, rowY (2) });
        const auto pickedB = folderView.getSelectedClip() == clipIds[1];

        // A click on the folder header's triangle collapses it.
        auto* header = folderView.getComponentAt (torq::Point<int> (14, MultitrackView::rulerHeight + MultitrackView::trackHeight + 18));
        const auto now = torq::Time::getCurrentTime();
        const torq::MouseEvent press { torq::Desktop::getInstance().getMainMouseSource(), { 14.0f, 18.0f }, torq::ModifierKeys::leftButtonModifier,
                                       torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation, torq::MouseInputSource::defaultRotation,
                                       torq::MouseInputSource::defaultTiltX, torq::MouseInputSource::defaultTiltY, header, header, now, { 14.0f, 18.0f }, now, 1, false };

        if (header != nullptr)
            header->mouseDown (press);

        Mouse::settle();
        const auto collapsed = st().tracks[1].collapsed && engine.session.getUndoDescription() == "Collapse Folder" && shownHeaders() == 3
                               && folderView.getSelectedClips().empty();
        folderMouse.click ({ clipX, rowY (2) });
        const auto cTakesRow = folderView.getSelectedClip() == clipIds[2];

        folderView.showClip (clipIds[1]);
        Mouse::settle();
        const auto opened = ! st().tracks[1].collapsed && shownHeaders() == 4 && folderView.getSelectedClip() == clipIds[1];

        folderView.setTrackFolder (st().tracks[3].id, folderId);
        const auto moved = engine.session.getUndoDescription() == "Move to Folder" && st().tracks[3].folderId == folderId;
        folderView.setTrackFolder (st().tracks[3].id, 0);
        const auto out = engine.session.getUndoDescription() == "Take Out of Folder" && st().tracks[3].folderId == 0;

        check (added && pickedB, "folders: Add Folder puts the selected track in a new folder just above it, as an undo step");
        check (header != nullptr && collapsed && cTakesRow && opened,
               "folders: the triangle collapses a folder, its tracks leaving the lanes and the selection; going to one's clip expands it again");
        check (moved && out, "folders: putting a track in a folder and taking it out are undo steps");

        // Dropped on a folder's header, a track goes in it, just below it, from below or above.
        const auto aId = st().tracks[0].id, cId = st().tracks[3].id;
        const auto intoFolder = folderView.dropsIntoFolder (3, 1) && ! folderView.dropsIntoFolder (1, 3) && ! folderView.dropsIntoFolder (3, 2);
        folderView.dropTrack (3, 1);
        Mouse::settle();
        const auto fromBelow = engine.session.getUndoDescription() == "Move to Folder" && st().tracks[2].id == cId && st().tracks[2].folderId == folderId
                               && st().tracks[3].name == "B";
        folderView.dropTrack (0, 1);
        Mouse::settle();
        const auto fromAbove = st().tracks[0].id == folderId && st().tracks[1].id == aId && st().tracks[1].folderId == folderId
                               && folderView.getSelectedTrack() == 1;
        folderView.dropTrack (3, 2);
        Mouse::settle();
        const auto plainMove = engine.session.getUndoDescription() == "Move Track" && st().tracks[2].name == "B" && st().tracks[2].folderId == folderId;
        check (intoFolder && fromBelow && fromAbove && plainMove,
               "folders: a header dropped on a folder's puts its track in, just below the folder, as an undo step; dropped elsewhere it just moves");

        // Out by dragging: onto its own folder's header (just above it), or onto a track in no folder.
        const auto bId = st().tracks[2].id;
        const auto notBackIn = ! folderView.dropsIntoFolder (3, 0);
        folderView.dropTrack (1, 0);
        Mouse::settle();
        const auto outAbove = engine.session.getUndoDescription() == "Take Out of Folder" && st().tracks[0].id == aId && st().tracks[0].folderId == 0
                              && st().tracks[1].id == folderId;
        folderView.dropTrack (3, 0);
        Mouse::settle();
        const auto outOntoTrack = engine.session.getUndoDescription() == "Take Out of Folder" && st().tracks[0].id == cId && st().tracks[0].folderId == 0
                                  && st().tracks[1].id == aId && st().tracks[2].id == folderId && st().tracks[3].id == bId;
        folderView.dropTrack (0, 3);
        Mouse::settle();
        const auto inOntoTrack = engine.session.getUndoDescription() == "Move to Folder" && st().tracks[3].id == cId && st().tracks[3].folderId == folderId;
        check (notBackIn && outAbove && outOntoTrack && inOntoTrack,
               "folders: a track is dragged out of its folder onto the folder's header or a track in none, and into one onto any of its tracks");

        // Deleting a folder keeps its tracks, out of any folder, or takes them with it.
        folderView.deleteTrack (folderId);
        Mouse::settle();
        const auto kept = engine.session.getUndoDescription() == "Delete Folder" && st().tracks.size() == 3
                          && std::all_of (st().tracks.begin(), st().tracks.end(), [] (auto& t) { return t.folderId == 0 && ! t.isFolder; });
        engine.session.undo();
        Mouse::settle();
        folderView.deleteTrack (folderId, true);
        Mouse::settle();
        const auto withTracks = engine.session.getUndoDescription() == "Delete Folder and Its Tracks" && st().tracks.size() == 1 && st().tracks[0].id == aId;
        check (kept && withTracks, "folders: deleting a folder keeps its tracks out of it, or deletes them too, as an undo step");

        const auto around = folderView.addFolderAround (aId);
        Mouse::settle();
        check (st().tracks.size() == 2 && st().tracks[0].id == around && st().tracks[1].folderId == around && engine.session.getUndoDescription() == "Add Folder",
               "folders: Add Folder from a track's menu puts that track in the new folder");
    }

    {
        // Header meters: a track's level into the mix, read without taking the mixer's; an armed
        // track's input instead; none for a folder.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addTrack();
        s.addFolder();
        engine.session.reset (s, {});
        MultitrackView meterView (engine);
        meterView.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 4 * MultitrackView::trackHeight + 12);
        Mouse::settle();
        const auto& t = engine.session.getState()->tracks;
        auto& levels = engine.getPlayer().getLevels();

        for (int i = 0; i < 3; ++i)
        {
            levels.take (i, 0);
            levels.take (i, 1);
        }

        levels.raise (1, 0.5f, 0.25f);
        levels.raise (2, 0.9f, 0.9f);
        meterView.updateHeaderMeters();
        const auto shown = torq::exactlyEqual (meterView.getHeaderLevel (t[1].id, 0), 0.5f) && torq::exactlyEqual (meterView.getHeaderLevel (t[1].id, 1), 0.25f)
                           && torq::exactlyEqual (meterView.getHeaderLevel (t[0].id, 0), 0.0f) && torq::exactlyEqual (meterView.getHeaderLevel (t[2].id, 0), 0.0f)
                           && ! meterView.isHeaderShowingInput (t[1].id);
        const auto mixerStill = levels.take (1, 0) == std::pair (0.5f, 0.25f);
        meterView.updateHeaderMeters();
        const auto falls = std::abs (meterView.getHeaderLevel (t[1].id, 0) - 0.5f * 0.63f) < 1.0e-6f;

        meterView.setArmed (t[0].id, true);
        meterView.updateHeaderMeters();
        const auto input = meterView.isHeaderShowingInput (t[0].id) && ! meterView.isHeaderShowingInput (t[1].id);
        meterView.setArmed (t[0].id, false);
        levels.take (2, 0);

        check (shown && mixerStill && falls && input,
               "header meters: a track's level into the mix, the mixer still getting its own, falling back; an armed track's input; nothing for a folder");
    }

    {
        // Header meters' peak hold (1.5 s at 30 ticks a second, then falling) and clip light (on
        // at 0 dB until the meter is clicked).
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addTrack();
        engine.session.reset (s, {});
        MultitrackView holdView (engine);
        holdView.setSize (MultitrackView::headerWidth + timelineWidth + 12, MultitrackView::rulerHeight + 3 * MultitrackView::trackHeight + 12);
        holdView.setVisible (true);
        Mouse::settle();
        const auto first = engine.session.getState()->tracks[0].id, second = engine.session.getState()->tracks[1].id;
        auto& levels = engine.getPlayer().getLevels();

        for (int i = 0; i < 2; ++i)
            levels.take (i, 1);

        const auto tick = [&] (float left, float right)
        {
            levels.raise (0, left, right);
            holdView.updateHeaderMeters();
        };

        tick (0.5f, 0.25f);
        auto held = true;

        for (int i = 0; i < 45; ++i)
        {
            tick (0.0f, 0.0f);
            held = held && torq::exactlyEqual (holdView.getHeaderHold (first, 0), 0.5f) && torq::exactlyEqual (holdView.getHeaderHold (first, 1), 0.25f);
        }

        const auto levelThen = holdView.getHeaderLevel (first, 0);
        tick (0.0f, 0.0f);
        const auto released = holdView.getHeaderHold (first, 0) < 0.5f && holdView.getHeaderHold (first, 0) >= holdView.getHeaderLevel (first, 0)
                              && levelThen < 1.0e-3f;
        tick (0.4f, 0.0f);
        const auto higher = torq::exactlyEqual (holdView.getHeaderHold (first, 0), 0.4f);
        check (held && released && higher && ! holdView.hasHeaderClipped (first),
               "header meters: a peak holds for 45 ticks after the bar has fallen, then falls; a new peak above the falling hold takes over");

        tick (0.99f, 1.0f);
        const auto clipped = holdView.hasHeaderClipped (first) && ! holdView.hasHeaderClipped (second);

        for (int i = 0; i < 200; ++i)
            tick (0.0f, 0.0f);

        const auto stays = holdView.hasHeaderClipped (first) && holdView.getHeaderHold (first, 1) < 1.0e-3f;

        // Clicking the meter at the header's right edge puts the light out.
        const auto meterPoint = torq::Point<int> (MultitrackView::headerWidth - 6, MultitrackView::rulerHeight + 20);
        auto* header = holdView.getComponentAt (meterPoint);
        const auto local = header != nullptr ? header->getLocalPoint (&holdView, meterPoint).toFloat() : torq::Point<float>();

        if (header != nullptr)
        {
            const auto now = torq::Time::getCurrentTime();
            const torq::MouseEvent press { torq::Desktop::getInstance().getMainMouseSource(), local, torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier),
                                           torq::MouseInputSource::defaultPressure, torq::MouseInputSource::defaultOrientation,
                                           torq::MouseInputSource::defaultRotation, torq::MouseInputSource::defaultTiltX,
                                           torq::MouseInputSource::defaultTiltY, header, header, now, local, now, 1, false };
            header->mouseDown (press);
        }

        const auto clickedOut = header != nullptr && ! holdView.hasHeaderClipped (first);
        check (clipped && stays && clickedOut,
               "header meters: a peak at 0 dB lights the clip light on that track only, which stays lit after the bars fall, until the meter is clicked");

        // Adjusting a track's mix (volume) or its FX chain/parameters clears that track's clip
        // light automatically without wiping another clipped track's warning.
        MixerView clipMixer (engine);
        clipMixer.setSize (600, 300);
        Mouse::settle();

        auto pushBoth = [&] (float p0, float p1)
        {
            levels.raise (0, p0, p0);
            levels.raise (1, p1, p1);
            holdView.updateHeaderMeters();
            clipMixer.updateMeters();
        };

        pushBoth (1.1f, 1.1f);
        const auto bothClipped = holdView.hasHeaderClipped (first) && holdView.hasHeaderClipped (second)
                                 && clipMixer.hasStripClipped (first) && clipMixer.hasStripClipped (second);

        {
            auto next = *engine.session.getState();
            next.tracks[0].gainDb = -3.0f;
            engine.session.apply (std::move (next), "Adjust Volume");
            Mouse::settle();
        }
        const auto volClearedFirstOnly = ! holdView.hasHeaderClipped (first) && holdView.hasHeaderClipped (second)
                                         && ! clipMixer.hasStripClipped (first) && clipMixer.hasStripClipped (second);

        // Re-clip track 1, then simulate a live FX parameter edit on track 1 only.
        pushBoth (1.1f, 0.0f);
        const auto reClipped = holdView.hasHeaderClipped (first) && clipMixer.hasStripClipped (first);
        engine.session.markEffectsEdited (first);
        holdView.updateHeaderMeters();
        clipMixer.updateMeters();
        const auto fxClearedFirstOnly = ! holdView.hasHeaderClipped (first) && holdView.hasHeaderClipped (second)
                                        && ! clipMixer.hasStripClipped (first) && clipMixer.hasStripClipped (second);

        // Clear all helper clears remaining clips.
        holdView.clearHeaderClips();
        clipMixer.clearAllClips();
        const auto clearedAll = ! holdView.hasHeaderClipped (second) && ! clipMixer.hasStripClipped (second);

        check (bothClipped && volClearedFirstOnly && reClipped && fxClearedFirstOnly && clearedAll,
               "header & mixer meters: adjusting track volume or editing track FX clears that track's clip indicator while leaving other clipped tracks lit");

        // Live Limiter ceiling drop: no 5 ms lookahead burst leaks above the newly lowered ceiling.
        {
            BuiltInEffects::LimiterProcessor lim;
            lim.prepareToPlay (48000.0, 256);
            lim.setSettings ({ 0.0, 0.0, 50.0, 5.0, false });
            torq::AudioBuffer<float> buf (2, 256);
            torq::MidiBuffer midi;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i)
                    buf.setSample (ch, i, 0.9f);
            lim.processBlock (buf, midi); // fills 5 ms lookahead delay with 0.9f samples

            // Now drop ceiling sharply to -12 dBFS (~0.2512) and process the queued lookahead frames.
            lim.setSettings ({ 0.0, -12.0, 50.0, 5.0, false });
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 256; ++i)
                    buf.setSample (ch, i, 0.9f);
            lim.processBlock (buf, midi);
            const auto ceilingLin = (float) Dynamics::ceilingGain (-12.0);
            const auto maxOut = buf.getMagnitude (0, 256);
            check (maxOut <= ceilingLin + 1.0e-5f,
                   "limiter: lowering ceiling live clamps already-buffered lookahead audio to the new ceiling ("
                       + torq::String (maxOut, 4) + " <= " + torq::String (ceilingLin, 4) + ")");
        }

        levels.take (0, 0);
        levels.take (1, 0);
        levels.take (0, 1);
        levels.take (1, 1);
    }

    {
        // A frozen track: an icy wash over the lane where its frozen audio plays, past its clips.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (48000), 0);
        engine.session.reset (s, {});
        view.zoomToFit();
        Mouse::settle();
        const auto shown = view.getVisibleFrames();
        const auto px = (int) std::lround ((double) MultitrackView::headerWidth + (96000.0 - shown.getStart()) / (shown.getLength() / timelineWidth));
        const auto py = (int) bodyY;
        const auto live = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getPixelAt (px, py);
        SessionEdits::freezeTrack (s, s.tracks[0].id, torq::File ("/tmp/a Frozen.wav"), silence (144000));
        engine.session.apply (s, "Freeze Track");
        Mouse::settle();
        const auto frozen = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f).getPixelAt (px, py);
        check (frozen.getBlue() > live.getBlue() + 20 && frozen.getBlue() > frozen.getRed(),
               "freeze: the lane shows an icy wash past the clips, where the frozen audio plays (blue " + torq::String (live.getBlue())
                   + " to " + torq::String (frozen.getBlue()) + ")");
    }

    {
        // Option-dragging a clip's edge stretches it: one clip from 1 s to 3 s in a 10 s view.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        SessionEdits::addClip (s, 0, torq::File ("/tmp/a.wav"), silence (96000), 48000);
        SessionEdits::addClip (s, 0, torq::File ("/tmp/b.wav"), silence (48000), 432000);
        const auto id = s.tracks[0].clips[0].id;
        engine.session.reset (s, {});
        view.zoomToFit();
        Mouse::settle();
        const auto shown = view.getVisibleFrames();
        const auto perPixel = shown.getLength() / timelineWidth;
        const auto at = [&] (torq::int64 frame) { return (float) MultitrackView::headerWidth + (float) (((double) frame - shown.getStart()) / perPixel); };
        torq::uint32 askedClip = 0;
        double askedRatio = 0.0;
        bool askedKeepEnd = false;
        int asked = 0;
        view.onStretchClip = [&] (torq::uint32 clipId, double ratio, bool keepEnd) { askedClip = clipId; askedRatio = ratio; askedKeepEnd = keepEnd; ++asked; };
        const auto wasSnapping = view.isSnapping();
        view.setSnapping (false);
        const auto option = torq::ModifierKeys (torq::ModifierKeys::altModifier);

        // While dragging the end to 4 s: an outline there, nothing changed yet.
        const auto from = torq::Point<float> (at (144000) - 2.0f, bodyY), to = torq::Point<float> (at (192000) - 2.0f, bodyY);
        const auto held = option.withFlags (torq::ModifierKeys::leftButtonModifier);
        const auto steps = engine.session.getUndoDescription();
        view.mouseDown (mouse.event (from, from, held, false));
        view.mouseDrag (mouse.event (to, from, held, true));
        const auto during = view.getStretchPreview();
        const auto unchanged = engine.session.getState()->tracks[0].clips[0].length == 96000;
        view.mouseUp (mouse.event (to, from, option, true));
        Mouse::settle();
        const auto endAsked = asked == 1 && askedClip == id && ! askedKeepEnd && std::abs (askedRatio - 1.5) < 2.0 * perPixel / 96000.0;

        check (std::abs (during.getEnd() - 192000) <= (torq::int64) perPixel && during.getStart() == 48000 && unchanged && endAsked
                   && view.getStretchPreview().isEmpty() && engine.session.getUndoDescription() == steps,
               "stretch by dragging: Option-dragging a clip's end shows where it would end (" + torq::String ((double) during.getEnd() / rate, 3)
                   + " s) without changing it, and letting go asks to stretch it by " + torq::String (askedRatio, 4) + ", keeping its start");

        // From the start, back to 0 s (half as long again); past the most it can stretch (twice).
        mouse.drag ({ at (48000) + 2.0f, bodyY }, { at (0) + 2.0f, bodyY }, option);
        const auto startRatio = askedRatio;
        const auto startAsked = asked == 2 && askedKeepEnd && std::abs (startRatio - 1.5) < 2.0 * perPixel / 96000.0;
        mouse.drag ({ at (144000) - 2.0f, bodyY }, { at (480000), bodyY }, option);
        const auto capped = asked == 3 && torq::exactlyEqual (askedRatio, 2.0);
        view.mouseDown (mouse.event (from, from, held, false));
        view.mouseDrag (mouse.event (to, from, held, true));
        view.mouseDrag (mouse.event (from, from, held, true));
        view.mouseUp (mouse.event (from, from, option, true));
        Mouse::settle();
        const auto sameLengthIgnored = asked == 3;
        mouse.drag ({ at (144000) - 2.0f, bodyY }, { at (160000), bodyY });
        const auto plainTrims = asked == 3 && engine.session.getUndoDescription() == "Trim Clip";

        check (startAsked && capped && sameLengthIgnored && plainTrims,
               "stretch by dragging: from the start it keeps the end (to 0 s, by " + torq::String (startRatio, 4) + "), it goes no further "
               "than twice as long, a drag that ends where it began asks nothing, and without Option an edge still trims");

        // Applied from the start: stretched audio, the clip ending where it did.
        auto next = *engine.session.getState();
        const auto before = next.tracks[0].clips[0];
        const auto end = before.getEnd();
        const auto stretched = SessionEdits::stretchedAudio (before, 1.25, rate);
        const auto kept = SessionEdits::stretchClip (next, id, torq::File ("/tmp/a Stretched.wav"), stretched, true);
        const auto& after = next.tracks[0].clips[0];
        auto tooLong = next;
        const auto refused = ! SessionEdits::stretchClip (tooLong, id, torq::File(), silence (after.getEnd() + 1), true);
        check (kept && after.getEnd() == end && after.length == stretched->getNumFrames() && after.length == (torq::int64) std::llround (1.25 * (double) before.length)
                   && after.position == end - after.length && refused,
               "stretch by dragging: stretched from the start, the clip ends where it did, " + torq::String ((double) after.length / rate, 3)
                   + " s long; one that would start before 0 is refused");
        view.onStretchClip = nullptr;
        view.setSnapping (wasSnapping);
    }

    engine.session.reset ({}, {});
    Mouse::settle();
}
