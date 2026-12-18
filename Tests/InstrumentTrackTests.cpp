// Chains with an instrument are expected to be exact: mixes are compared bit for bit.
#pragma clang diagnostic ignored "-Wfloat-equal"

#include <torq/TorqHeader.h>
#include <thread>
#include "../Source/AudioFileIO.h"
#include "../Source/Session.h"
#include "../Source/SessionMixer.h"
#include "../Source/TrackEffects.h"
#include "../Source/OfflineRender.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/WaveSynth.h"
#include "../Source/AudioEngine.h"
#include "../Source/MidiInput.h"
#include "../Source/Instrument.h"
#include "../Source/MultitrackView.h"
#include "../Source/Sampler.h"
#include "../Source/SamplerTrack.h"
#include "../Source/SequenceFile.h"
#include "../Source/InstrumentKeys.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "InstrumentTrackTests.h"

namespace
{
    using TestUtils::check;
    using TestPlugins::ClickInstrument;
    using TestPlugins::GainPlugin;

    constexpr double rate = 48000.0;

    /** (frame, note on, pitch) for each event, in the order the clip gives them over blocks of this size. */
    using Event = std::tuple<torq::int64, bool, int>;

    std::vector<Event> eventsOf (const NoteClip& c, torq::int64 upTo, int blockSize)
    {
        std::vector<Event> out;
        torq::MidiBuffer midi;

        for (torq::int64 from = 0; from < upTo; from += blockSize)
        {
            midi.clear();
            c.addMidi (from, (int) torq::jmin ((torq::int64) blockSize, upTo - from), midi);

            for (const auto meta : midi)
                out.emplace_back (from + meta.samplePosition, meta.getMessage().isNoteOn(), meta.getMessage().getNoteNumber());
        }

        return out;
    }

    /** A stereo clip of one value, `frames` long. */
    AudioDocument::Snapshot constant (int frames, float value)
    {
        torq::AudioBuffer<float> b (2, frames);

        for (int ch = 0; ch < 2; ++ch)
            torq::FloatVectorOperations::fill (b.getWritePointer (ch), value, frames);

        std::vector<AudioSnapshot::Segment> segments { { std::make_shared<const AudioBlock> (std::move (b)), 0, frames } };
        return std::make_shared<const AudioSnapshot> (2, std::move (segments));
    }

    torq::AudioBuffer<float> play (const SessionState& s, torq::int64 start, int frames, int blockSize, SessionMixer::Inserts* inserts)
    {
        torq::AudioBuffer<float> out (2, frames);
        SessionMixer::Buffers buffers;
        buffers.reserve (blockSize);

        if (inserts != nullptr)
            SessionMixer::prime (s, start, buffers, *inserts);

        for (int p = 0; p < frames; p += blockSize)
            SessionMixer::render (s, start + p, out, p, torq::jmin (blockSize, frames - p), buffers, inserts);

        return out;
    }

    bool same (const torq::AudioBuffer<float>& a, const torq::AudioBuffer<float>& b)
    {
        if (a.getNumSamples() != b.getNumSamples())
            return false;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < a.getNumSamples(); ++i)
                if (a.getSample (ch, i) != b.getSample (ch, i))
                    return false;

        return true;
    }

    double rms (const torq::AudioBuffer<float>& b, int from, int n)
    {
        double sum = 0.0;

        for (int i = from; i < from + n; ++i)
            sum += (double) b.getSample (0, i) * b.getSample (0, i);

        return std::sqrt (sum / n);
    }

    void setPlain (torq::AudioPluginInstance& p, const torq::String& id, float plain)
    {
        for (auto* param : p.getParameters())
        {
            if (auto* f = dynamic_cast<torq::AudioParameterFloat*> (param); f != nullptr && f->paramID == id)
                BuiltInEffects::setExactly (*f, plain);
            else if (auto* c = dynamic_cast<torq::AudioParameterChoice*> (param); c != nullptr && c->paramID == id)
                *c = (int) plain;
        }
    }

    void testMidi()
    {
        // Three notes, the pattern repeating every 2,000 frames over a 5,000-frame clip from 1,000: three
        // passes, the last cut by the clip's end, and a note at the pattern's length never played.
        NoteClip c;
        c.position = 1000;
        c.length = 5000;
        c.loopLength = 2000;
        c.notes = { { 60, 0, 500, 0.5f }, { 64, 500, 500, 0.5f }, { 67, 1500, 1000, 0.5f }, { 72, 2000, 100, 0.5f } };

        const std::vector<Event> expected {
            { 1000, true, 60 }, { 1500, false, 60 }, { 1500, true, 64 }, { 2000, false, 64 }, { 2500, true, 67 },
            { 3000, true, 60 }, { 3500, false, 67 }, { 3500, false, 60 }, { 3500, true, 64 }, { 4000, false, 64 }, { 4500, true, 67 },
            { 5000, true, 60 }, { 5500, false, 67 }, { 5500, false, 60 }, { 5500, true, 64 }, { 6000, false, 64 } };

        const auto one = eventsOf (c, 7000, 1), odd = eventsOf (c, 7000, 997), big = eventsOf (c, 7000, 4096);
        check (one == expected && odd == one && big == one,
               "note clips: the MIDI over blocks of 1, 997 and 4,096 frames is the same 16 events: each pass's note-offs before its "
               "note-ons at one frame, the last pass's last note turned off at the clip's end, a note at the pattern's length left out");

        // A clip that doesn't repeat: one pass, and the note at 2,000 is inside the clip now.
        c.loopLength = 0;
        const auto once = eventsOf (c, 7000, 64);
        check (once.size() == 8 && once.front() == Event { 1000, true, 60 } && once.back() == Event { 3500, false, 67 }
                   && std::count (once.begin(), once.end(), Event { 3000, true, 72 }) == 1,
               "note clips: without a loop length the notes play once (8 events, the fourth note in, the last note off at 3,500)");

        // Velocity and pitch limits.
        NoteClip loud;
        loud.length = 100;
        loud.notes = { { 200, 0, 10, 3.0f } };
        torq::MidiBuffer midi;
        loud.addMidi (0, 100, midi);
        auto first = true;
        auto limited = false;

        for (const auto meta : midi)
            if (std::exchange (first, false))
                limited = meta.getMessage().getNoteNumber() == 127 && meta.getMessage().getFloatVelocity() >= 0.99f;

        check (limited, "note clips: a pitch or velocity out of range is kept to 127 and 1");

        // Lanes: a mod wheel rising over the clip and a pitch bend held at rest, sent at the clip's
        // start and at each 64-frame step where the rounded value changes, before the note there,
        // the same over blocks of 1, 997 and 4,096 frames; a repeating lane starts over each pass.
        NoteClip ride;
        ride.position = 1000;
        ride.length = 12800;
        ride.notes = { { 60, 0, 12800, 0.5f } };
        ride.lanes = { { 1, Envelope { { { 0, 0.0f }, { 12800, 1.0f } } } }, { ControllerLane::pitchBend, Envelope { { { 0, 0.5f } } } } };

        const auto events = [] (const NoteClip& clip, int blockSize)
        {
            std::vector<std::tuple<torq::int64, int, int>> out;   // (frame, controller or 128 for the bend, or -1 for a note on, value)
            torq::MidiBuffer buffer;

            for (torq::int64 from = 0; from < 16000; from += blockSize)
            {
                buffer.clear();
                clip.addMidi (from, (int) torq::jmin ((torq::int64) blockSize, 16000 - from), buffer);

                for (const auto meta : buffer)
                {
                    const auto m = meta.getMessage();

                    if (m.isController())
                        out.emplace_back (from + meta.samplePosition, m.getControllerNumber(), m.getControllerValue());
                    else if (m.isPitchWheel())
                        out.emplace_back (from + meta.samplePosition, 128, m.getPitchWheelValue());
                    else if (m.isNoteOn())
                        out.emplace_back (from + meta.samplePosition, -1, m.getNoteNumber());
                }
            }

            return out;
        };

        const auto byOne = events (ride, 1), byOdd = events (ride, 997), byBig = events (ride, 4096);
        int wheel = 0, bends = 0;
        bool rising = true, ordered = ! byOne.empty();
        int lastValue = -1;

        for (size_t i = 0; i < byOne.size(); ++i)
        {
            const auto [frame, controller, value] = byOne[i];

            if (controller == 1)
            {
                ++wheel;
                rising = rising && value > lastValue && (frame == 1000 || frame % 64 == 0);
                lastValue = value;
            }
            else if (controller == 128)
            {
                ++bends;
                ordered = ordered && value == 8192 && frame == 1000;
            }
            else if (controller == -1)
            {
                ordered = ordered && i == 2 && frame == 1000;   // after the wheel and the bend at the start
            }
        }

        check (byOne == byOdd && byOne == byBig && wheel == 128 && lastValue == 127 && rising && bends == 1 && ordered,
               "note clips: a lane's values go out at the clip's start and each 64-frame step where they change (the wheel's 128 values, rising), the "
               "bend at rest once, before the note at that frame, the same over blocks of 1, 997 and 4,096 frames");

        NoteClip loop = ride;
        loop.loopLength = 6400;
        const auto looped = events (loop, 64);
        auto passStarts = 0;

        for (auto& [frame, controller, value] : looped)
            if (controller == 1 && (frame == 1000 || frame == 7400) && value == 0)
                ++passStarts;

        check (passStarts == 2 && std::count_if (looped.begin(), looped.end(), [] (auto& e) { return std::get<1> (e) == 1; }) == 2 * 64,
               "note clips: a repeating clip's lane starts over with each pass");
    }

    void testEdits()
    {
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;
        const auto busId = s.addBus().id;
        const auto folderId = s.addFolder().id;
        const auto audioId = s.addTrack().id;

        NoteClip raw;
        raw.position = -5;
        raw.length = 0;
        raw.loopLength = 99;
        raw.notes = { { 200, -1, 0, 2.0f }, { -3, 10, 5, 0.0f } };
        raw.lanes = { { 300, Envelope { { { 50, 2.0f }, { 10, -1.0f } } } }, { 128, Envelope { { { 0, 0.5f } } } }, { 7, {} } };

        const auto id = SessionEdits::addNoteClip (s, trackId, raw);
        const auto onBus = SessionEdits::addNoteClip (s, busId, raw), onFolder = SessionEdits::addNoteClip (s, folderId, raw);
        const auto onAudio = SessionEdits::addNoteClip (s, audioId, raw);
        const auto where = s.findNoteClip (id);
        const auto* c = where.has_value() ? &s.tracks[(size_t) where->first].noteClips[(size_t) where->second] : nullptr;
        check (id != 0 && onBus == 0 && onFolder == 0 && onAudio == 0 && c != nullptr && c->name == "Notes" && c->position == 0 && c->length == 1
                   && c->loopLength == 1 && c->notes.size() == 2 && c->notes[0] == ClipNote { 127, 0, 1, 1.0f }
                   && c->notes[1].pitch == 0 && c->notes[1].start == 10 && c->notes[1].length == 5 && c->notes[1].velocity > 0.0f
                   && c->lanes.size() == 1 && c->lanes[0].controller == ControllerLane::pitchBend && c->lanes[0].envelope.points.size() == 2
                   && c->lanes[0].envelope.points[0] == AutomationPoint { 10, 0.0f } && c->lanes[0].envelope.points[1] == AutomationPoint { 50, 1.0f },
               "note clips: added to an instrument track (not a bus, a folder or an audio track) with its values kept to what plays (a lane's points in order and from 0 to 1, "
               "a second lane for the same controller and an empty one dropped)");

        NoteClip values;
        values.name = "Chord";
        values.position = 123456;   // not taken
        values.length = 48000;
        values.loopLength = 12000;
        values.notes = { { 60, 0, 6000, 0.5f }, { 64, 0, 6000, 0.5f } };
        values.colour = 3;
        check (SessionEdits::replaceNoteClip (s, id, values) && SessionEdits::moveNoteClip (s, id, 0, 700)
                   && s.tracks[0].noteClips[0].name == "Chord" && s.tracks[0].noteClips[0].position == 700 && s.tracks[0].noteClips[0].length == 48000
                   && s.tracks[0].noteClips[0].loopLength == 12000 && s.tracks[0].noteClips[0].notes == values.notes && s.tracks[0].noteClips[0].colour == 3
                   && s.tracks[0].noteClips[0].id == id && SessionEdits::moveNoteClip (s, id, 0, -9) && s.tracks[0].noteClips[0].position == 0
                   && s.getLength() == 48000 && ! SessionEdits::replaceNoteClip (s, 999999, values) && ! SessionEdits::moveNoteClip (s, 999999, 0, 0)
                   && SessionEdits::moveNoteClip (s, id, 1, 5) && s.tracks[0].noteClips.size() == 1 && s.tracks[0].noteClips[0].position == 5
                   && SessionEdits::moveNoteClip (s, id, 4, 9) && s.tracks.size() == 5 && s.tracks[4].isInstrument && s.tracks[4].noteClips.size() == 1 && s.tracks[0].noteClips.empty()
                   && SessionEdits::moveNoteClip (s, id, 0, 0) && s.tracks[0].noteClips.size() == 1,
               "note clips: replaced (keeping its id and place) and moved (not before 0; onto a bus only in time; past the last track onto a new one); "
               "the session's length counts it");

        check (SessionEdits::setNoteClipMuted (s, id, true) && ! SessionEdits::setNoteClipMuted (s, id, true) && s.tracks[0].noteClips[0].muted
                   && SessionEdits::setNoteClipMuted (s, id, false) && ! s.tracks[0].noteClips[0].muted,
               "note clips: muted and unmuted, a repeat refused");

        // Time edits: clips inside deleted time go, later ones move back, one across it is cut back;
        // inserted time splits a clip across it and moves the clips from it on.
        auto& track = s.tracks[0];
        track.noteClips.clear();
        NoteClip a;
        a.length = 1000;

        for (auto position : { 10000, 20000, 30000 })
        {
            a.position = position;
            SessionEdits::addNoteClip (s, trackId, a);
        }

        a.position = 5000;
        a.length = 10000;
        const auto across = SessionEdits::addNoteClip (s, trackId, a);
        const auto deleted = SessionEdits::deleteTime (s, 9500, 21000);
        const auto& after = s.tracks[0].noteClips;
        const auto at = [&after] (torq::int64 position) -> const NoteClip*
        {
            for (auto& clip : after)
                if (clip.position == position)
                    return &clip;

            return nullptr;
        };
        const auto cutBack = after.size() == 2 && at (18500) != nullptr && at (5000) != nullptr && at (5000)->id == across && at (5000)->length == 4500;
        const auto inserted = SessionEdits::insertTime (s, 6000, 1000);
        check (deleted && cutBack && inserted && after.size() == 3 && at (19500) != nullptr && at (5000) != nullptr && at (5000)->length == 1000
                   && at (7000) != nullptr && at (7000)->offset == 1000 && at (7000)->length == 3500,
               "note clips: deleting time removes the clips inside it, cuts back one across its edge and moves the later ones back; inserting "
               "time splits a clip across it (the second part keeping its notes in time) and moves the clips from it on");

        const auto copyId = SessionEdits::duplicateTrack (s, 0);
        check (copyId != 0 && s.tracks[1].noteClips.size() == 3 && s.tracks[1].noteClips[0].id != s.tracks[0].noteClips[0].id
                   && s.tracks[1].noteClips[0].position == s.tracks[0].noteClips[0].position && SessionEdits::removeNoteClip (s, s.tracks[1].noteClips[0].id)
                   && s.tracks[1].noteClips.size() == 2 && ! SessionEdits::removeNoteClip (s, 999999),
               "note clips: a duplicated track's copies have ids of their own; removed by id");
    }

    /** The events a clip gives in [from, to), as (session frame, on, pitch). */
    std::vector<Event> between (const NoteClip& c, torq::int64 from, torq::int64 to)
    {
        std::vector<Event> out;

        for (auto& e : eventsOf (c, to, 64))
            if (std::get<0> (e) >= from)
                out.push_back (e);

        return out;
    }

    void testClipEdits()
    {
        // A repeating clip trimmed at both ends, split and placed: the notes stay where they were in time.
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;
        NoteClip c;
        c.position = 10000;
        c.length = 8000;
        c.loopLength = 2000;
        c.notes = { { 60, 0, 500, 0.5f }, { 64, 1000, 500, 0.5f } };
        const auto id = SessionEdits::addNoteClip (s, trackId, c);
        const auto whole = eventsOf (s.tracks[0].noteClips[0], 20000, 64);

        auto trimmed = s;
        const auto trimOk = SessionEdits::trimNoteClip (trimmed, id, 11500, 16100);
        const auto& t = trimmed.tracks[0].noteClips[0];
        const auto kept = eventsOf (t, 20000, 64);
        std::vector<Event> expected;

        // What played from 11,500 on, the note at 11,000 (across the new start: its off at 11,500 too) left out, the last off at the new end.
        for (auto& e : whole)
            if (std::get<0> (e) >= 11500 && std::get<0> (e) < 16100 && e != Event { 11500, false, 64 })
                expected.push_back (e);

        expected.push_back ({ 16100, false, 60 });
        check (trimOk && t.position == 11500 && t.offset == 1500 && t.length == 4600 && t.loopLength == 2000 && t.getOrigin() == 10000 && kept == expected,
               "note clips: trimmed at both ends, the notes keep their place in time (the one across the new start left out, the one across the new end cut off there)");

        // Not trimmed before the origin; a trim back out plays the same as before.
        auto back = trimmed;
        check (SessionEdits::trimNoteClip (back, id, 0, 18000) && back.tracks[0].noteClips[0].position == 10000 && back.tracks[0].noteClips[0].offset == 0
                   && eventsOf (back.tracks[0].noteClips[0], 20000, 64) == whole,
               "note clips: trimmed back out (not before the notes' origin) it plays as it did");

        auto split = s;
        const auto splitOk = SessionEdits::splitNoteClip (split, id, 13300);
        const auto& left = split.tracks[0].noteClips[0];
        const auto& right = split.tracks[0].noteClips[1];
        auto both = eventsOf (left, 20000, 64);

        for (auto& e : eventsOf (right, 20000, 64))
            both.push_back (e);

        std::sort (both.begin(), both.end(), [] (const Event& a, const Event& b) { return std::get<0> (a) < std::get<0> (b); });
        auto sortedWhole = whole;
        std::sort (sortedWhole.begin(), sortedWhole.end(), [] (const Event& a, const Event& b) { return std::get<0> (a) < std::get<0> (b); });

        // Split inside a note: the left part turns it off at the split, the right part doesn't start it.
        std::vector<Event> expectedSplit;

        for (auto& e : sortedWhole)
            if (std::get<0> (e) != 13500)
                expectedSplit.push_back (e);

        expectedSplit.insert (std::find_if (expectedSplit.begin(), expectedSplit.end(), [] (const Event& e) { return std::get<0> (e) > 13300; }), { 13300, false, 64 });
        check (splitOk && split.tracks[0].noteClips.size() == 2 && left.position == 10000 && left.length == 3300 && right.position == 13300
                   && right.offset == 3300 && right.length == 4700 && right.id != left.id && both == expectedSplit
                   && ! SessionEdits::splitNoteClip (split, id, 10000) && ! SessionEdits::splitNoteClip (split, id, 13300),
               "note clips: split in two, the parts play what the whole did (a note across the split cut off there), not at an edge");

        const auto copyId = SessionEdits::placeNoteClip (s, 0, s.tracks[0].noteClips[0], 30000);
        const auto newTrack = SessionEdits::placeNoteClip (s, 5, s.tracks[0].noteClips[0], 0);
        check (copyId != 0 && s.tracks[0].noteClips.size() == 2 && s.tracks[0].noteClips[1].position == 30000 && s.tracks[0].noteClips[1].id == copyId
                   && s.tracks[0].noteClips[1].notes == c.notes && newTrack != 0 && s.tracks.size() == 2 && s.tracks[1].noteClips.size() == 1 && s.tracks[1].isInstrument,
               "note clips: a copy placed on the track, or on a new instrument track past the last");

        // Copied time carries the note clips cut to it; pasting puts them in at the cursor, in time.
        SessionState src;
        src.sampleRate = rate;
        const auto srcTrack = src.addInstrumentTrack().id;
        SessionEdits::addNoteClip (src, srcTrack, c);
        const auto time = SessionEdits::copyTime (src, 11500, 16100);
        SessionState dest;
        dest.sampleRate = rate;
        dest.addInstrumentTrack();
        const auto pasted = SessionEdits::pasteTime (dest, time, 40000);
        const auto& p = dest.tracks[0].noteClips;
        std::vector<Event> expectedPasted;

        for (auto& e : expected)
            expectedPasted.emplace_back (std::get<0> (e) + 40000 - 11500, std::get<1> (e), std::get<2> (e));

        check (time.tracks.size() == 1 && time.tracks[0].noteClips.size() == 1 && time.tracks[0].noteClips[0].position == 0 && time.tracks[0].noteClips[0].offset == 1500
                   && pasted && p.size() == 1 && p[0].position == 40000 && between (p[0], 40000, 60000) == expectedPasted,
               "note clips: copied time carries them cut to it, and pasted time plays them in time where it is put");
    }

    void testTrackKinds()
    {
        SessionState s;
        s.sampleRate = rate;
        const auto audioId = s.addTrack().id;
        const auto instId = s.addInstrumentTrack().id;
        NoteClip notes;
        notes.length = 1000;
        notes.notes = { { 60, 0, 1000, 0.8f } };

        // Each kind of clip goes on its kind of track: an audio clip meant for the instrument
        // track lands on a new audio track, a note clip meant for the audio track is refused or
        // placed on a new instrument track, and a move onto the wrong kind leaves the clip where it is.
        SessionEdits::addClip (s, 1, torq::File ("/takes/a.wav"), constant (1000, 0.5f), 0);
        const auto onNew = s.tracks.size() == 3 && ! s.tracks[2].isInstrument && s.tracks[2].clips.size() == 1 && s.tracks[1].clips.empty();
        const auto refused = SessionEdits::addNoteClip (s, audioId, notes) == 0 && s.tracks[0].noteClips.empty();
        const auto placed = SessionEdits::placeNoteClip (s, 0, notes, 0);
        const auto onNewInstrument = placed != 0 && s.tracks.size() == 4 && s.tracks[3].isInstrument && s.tracks[3].noteClips.size() == 1 && s.tracks[0].noteClips.empty();
        const auto clipId = s.tracks[2].clips[0].id;
        const auto stays = SessionEdits::moveClip (s, clipId, 1, 500) && s.tracks[2].clips.size() == 1 && s.tracks[2].clips[0].position == 500 && s.tracks[1].clips.empty();
        const auto noteStays = SessionEdits::moveNoteClip (s, placed, 0, 700) && s.tracks[3].noteClips.size() == 1 && s.tracks[3].noteClips[0].position == 700
                               && s.tracks[0].noteClips.empty();
        const auto pastEnd = SessionEdits::moveNoteClip (s, placed, 9, 0) && s.tracks.size() == 5 && s.tracks[4].isInstrument && s.tracks[4].noteClips.size() == 1
                             && s.tracks[3].noteClips.empty();
        check (onNew && refused && onNewInstrument && stays && noteStays && pastEnd,
               "track kinds: an audio clip meant for an instrument track goes on a new audio track, a note clip meant for an audio track is refused "
               "or placed on a new instrument track, a move onto the wrong kind leaves the clip where it is, and past the last track a note clip makes an instrument track");

        // A kind changes only on a track with no clips of its own kind, never a bus or a folder.
        const auto turned = SessionEdits::setTrackKind (s, audioId, true) && s.tracks[0].isInstrument && SessionEdits::setTrackKind (s, audioId, false) && ! s.tracks[0].isInstrument;
        const auto kept = ! SessionEdits::setTrackKind (s, s.tracks[2].id, true) && ! SessionEdits::setTrackKind (s, s.tracks[4].id, false)
                          && ! SessionEdits::setTrackKind (s, instId, true) && ! SessionEdits::setTrackKind (s, s.addBus().id, true)
                          && ! SessionEdits::setTrackKind (s, s.addFolder().id, true);
        check (turned && kept, "track kinds: a track with no clips of its own kind becomes the other kind, and back; one with clips, one already of that kind, a bus or a folder does not");

        // Copied time pastes audio clips onto audio tracks and note clips onto instrument tracks,
        // by index; a clip meant for the wrong kind is dropped.
        const auto time = SessionEdits::copyTime (s, 0, 1000);
        SessionState audioOnly, instrumentsOnly;
        audioOnly.sampleRate = instrumentsOnly.sampleRate = rate;

        for (int i = 0; i < 5; ++i)
        {
            audioOnly.addTrack();
            instrumentsOnly.addInstrumentTrack();
        }

        SessionEdits::pasteTime (audioOnly, time, 0);
        SessionEdits::pasteTime (instrumentsOnly, time, 0);
        check (audioOnly.tracks[2].clips.size() == 1 && audioOnly.tracks[4].noteClips.empty() && instrumentsOnly.tracks[2].clips.empty() && instrumentsOnly.tracks[4].noteClips.size() == 1,
               "track kinds: pasted time puts audio clips on audio tracks alone and note clips on instrument tracks alone");

        // Files keep the kind. One saved before tracks had kinds reads a track with an instrument
        // heading its chain, or with note clips and no audio clips, as an instrument track, and
        // clips on the wrong kind of track go to a track of their own after it, named like it.
        torq::AudioFormatManager formats;
        formats.registerBasicFormats();
        const auto wav = torq::File::createTempFile (".wav");
        AudioFileIO::save (*constant (1000, 0.25f), rate, wav, 24, formats);
        SessionState f;
        f.sampleRate = rate;
        f.addTrack().name = "Synth";            // an instrument heads its chain
        f.addTrack().name = "Both";             // an audio clip and a note clip
        f.addTrack().name = "Notes";            // note clips alone
        f.addInstrumentTrack().name = "Keys";
        f.addTrack().name = "Plain";
        SessionEdits::addClip (f, 1, wav, constant (1000, 0.25f), 0);

        for (auto index : { 1, 2 })   // straight in, past the edits' rule, as an old file could hold them
        {
            auto old = notes;
            old.id = f.nextId++;
            f.tracks[(size_t) index].noteClips.push_back (old);
        }

        SessionEdits::addNoteClip (f, f.tracks[3].id, notes);
        const auto synthId = f.tracks[0].id;
        const auto effectsFor = [synthId] (torq::uint32 id) -> std::unique_ptr<torq::XmlElement>
        {
            if (id != synthId)
                return nullptr;

            auto xml = std::make_unique<torq::XmlElement> ("EFFECTS");
            torq::PluginDescription d;
            d.name = "Old Synth";
            d.isInstrument = true;
            xml->createNewChildElement ("SLOT")->addChildElement (d.createXml().release());
            return xml;
        };

        const auto file = torq::File::createTempFile (".tqsession");
        const auto saved = SessionFile::save (f, file, effectsFor).isEmpty();
        const auto reloaded = SessionFile::load (file, formats);
        const auto names = [] (const SessionState& state)
        {
            torq::StringArray list;

            for (auto& t : state.tracks)
                list.add (t.name + (t.isInstrument ? " (inst)" : "") + " " + torq::String ((int) t.clips.size()) + "/" + torq::String ((int) t.noteClips.size()));

            return list.joinIntoString (", ");
        };
        const auto keptKinds = names (reloaded.state) == "Synth 0/0, Both 1/0, Both (inst) 0/1, Notes 0/0, Notes (inst) 0/1, Keys (inst) 0/1, Plain 0/0";

        auto xml = torq::XmlDocument::parse (file);

        for (auto* t : xml->getChildWithTagNameIterator ("TRACK"))
            t->removeAttribute ("instrument");

        xml->writeTo (file);
        const auto old = SessionFile::load (file, formats);
        const auto oldKinds = names (old.state) == "Synth (inst) 0/0, Both 1/0, Both (inst) 0/1, Notes (inst) 0/1, Keys (inst) 0/1, Plain 0/0";
        file.deleteFile();
        wav.deleteFile();
        check (saved && reloaded.error.isEmpty() && keptKinds && old.error.isEmpty() && oldKinds,
               "track kinds: a file keeps each track's kind, clips on the wrong kind going to a track of their own after it; a file from before kinds "
               "makes a track with an instrument in its chain, or note clips alone, an instrument track (" + names (reloaded.state) + "; " + names (old.state) + ")");
    }

    void testMergeAndStretch()
    {
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;

        // A repeating clip (a note at each pass's start, a lane) and a plain one after it.
        NoteClip a;
        a.name = "Riff";
        a.position = 1000;
        a.length = 48000;
        a.loopLength = 24000;
        a.notes = { { 60, 0, 6000, 0.5f } };
        a.lanes = { { 1, Envelope { { { 0, 0.2f }, { 12000, 0.8f } } } } };
        NoteClip b;
        b.position = 60000;
        b.offset = 500;
        b.length = 12000;
        b.notes = { { 64, 500, 3000, 0.25f }, { 67, 20000, 3000, 0.25f } };   // the second past the clip's end: not played
        b.lanes = { { 1, Envelope { { { 0, 0.9f } } } }, { 7, Envelope { { { 2500, 0.4f } } } } };
        const auto aId = SessionEdits::addNoteClip (s, trackId, a);
        const auto bId = SessionEdits::addNoteClip (s, trackId, b);
        auto& track = s.tracks[0];

        const auto flat = SessionEdits::flattenedNoteClip (track.noteClips[0]);
        const auto flattened = flat.offset == 0 && flat.loopLength == 0 && flat.position == 1000 && flat.length == 48000
                               && flat.notes == std::vector<ClipNote> { { 60, 0, 6000, 0.5f }, { 60, 24000, 6000, 0.5f } }
                               && flat.lanes.size() == 1 && flat.lanes[0].envelope.points == std::vector<AutomationPoint> { { 0, 0.2f }, { 12000, 0.8f }, { 24000, 0.2f }, { 36000, 0.8f } };

        // Merged: from a's start to b's end, a's passes written out, b's notes and lanes moved along
        // (its lane 1 starting at b's start with b's value, after a's points; its offset notes in time).
        SessionState other = s;
        const auto noMerge = ! SessionEdits::mergeNoteClips (other, aId, aId) && ! SessionEdits::mergeNoteClips (other, aId, 999999u);
        const auto merged = SessionEdits::mergeNoteClips (s, aId, bId);
        const auto* m = track.noteClips.size() == 1 ? &track.noteClips[0] : nullptr;
        const auto joined = merged && noMerge && m != nullptr && m->id == aId && m->name == "Riff" && m->position == 1000 && m->length == 71000 && m->offset == 0 && m->loopLength == 0
                            && m->notes == std::vector<ClipNote> { { 60, 0, 6000, 0.5f }, { 60, 24000, 6000, 0.5f }, { 64, 59000, 3000, 0.25f } }
                            && m->lanes.size() == 2 && m->lanes[0].controller == 1
                            && m->lanes[0].envelope.points == std::vector<AutomationPoint> { { 0, 0.2f }, { 12000, 0.8f }, { 24000, 0.2f }, { 36000, 0.8f }, { 59000, 0.9f } }
                            && m->lanes[1].controller == 7 && m->lanes[1].envelope.points == std::vector<AutomationPoint> { { 59000, 0.4f }, { 61000, 0.4f } };   // its value at b's start, then its point
        check (flattened && joined, "note clips: flattened, a repeating clip's passes are written out from its start; merged, two clips become one from the first start to the last end, "
                                    "playing what both did, the second clip's notes and lanes moved along (" + torq::String (m != nullptr ? (int) m->notes.size() : -1) + " notes)");

        // Stretched by 1.5 keeping the start: notes, lanes, loop and length scale; by 0.5 keeping
        // the end: the start moves up; a ratio out of range or not a number does nothing.
        SessionState st;
        st.sampleRate = rate;
        const auto stId = st.addInstrumentTrack().id;
        const auto id = SessionEdits::addNoteClip (st, stId, a);
        const auto grown = SessionEdits::stretchNoteClip (st, id, 1.5, false);
        const auto& g = st.tracks[0].noteClips[0];
        const auto scaled = grown && g.position == 1000 && g.length == 72000 && g.loopLength == 36000 && g.notes == std::vector<ClipNote> { { 60, 0, 9000, 0.5f } }
                            && g.lanes[0].envelope.points == std::vector<AutomationPoint> { { 0, 0.2f }, { 18000, 0.8f } };
        const auto shrunk = SessionEdits::stretchNoteClip (st, id, 0.5, true);
        const auto& h = st.tracks[0].noteClips[0];
        const auto fromEnd = shrunk && h.getEnd() == 73000 && h.length == 36000 && h.position == 37000 && h.loopLength == 18000 && h.notes[0].length == 4500;
        const auto refused = ! SessionEdits::stretchNoteClip (st, id, 0.0, false) && ! SessionEdits::stretchNoteClip (st, id, std::numeric_limits<double>::quiet_NaN(), false)
                             && ! SessionEdits::stretchNoteClip (st, 999999u, 2.0, false);
        check (scaled && fromEnd && refused, "note clips: stretched by a ratio, the notes, lanes, loop and length scale with it, keeping the start or the end; no ratio of 0 or not a number");
    }

    void testFile (torq::AudioFormatManager& formats)
    {
        SessionState s;
        s.sampleRate = rate;
        auto& t = s.addInstrumentTrack();
        NoteClip c;
        c.name = "Riff";
        c.position = 96000;
        c.offset = 3000;
        c.length = 48000;
        c.loopLength = 24000;
        c.notes = { { 60, 0, 6000, 0.5f }, { 67, 12000, 6000, 0.25f } };
        c.lanes = { { 74, Envelope { { { 0, 0.25f }, { 9000, 0.75f } } } }, { ControllerLane::pitchBend, Envelope { { { 100, 0.5f } } } } };
        c.muted = true;
        c.colour = 2;
        const auto id = SessionEdits::addNoteClip (s, t.id, c);

        const auto file = torq::File::createTempFile (".tqsession");
        const auto error = SessionFile::save (s, file);
        const auto loaded = SessionFile::load (file, formats);
        file.deleteFile();

        const auto* back = loaded.state.tracks.size() == 1 && loaded.state.tracks[0].noteClips.size() == 1 ? &loaded.state.tracks[0].noteClips[0] : nullptr;
        check (id != 0 && error.isEmpty() && loaded.error.isEmpty() && back != nullptr && back->name == "Riff" && back->position == 96000
                   && back->offset == 3000 && back->length == 48000 && back->loopLength == 24000 && back->notes == c.notes && back->lanes == c.lanes
                   && back->muted && back->colour == 2,
               "note clips: saved in the session file and read back (name, place, offset, length, loop, notes, lanes, mute, colour)");
    }

    /** A track with a constant stereo clip from 0 to 9,000 and a repeating note clip. */
    SessionState clicksSession (torq::uint32& trackId)
    {
        SessionState s;
        s.sampleRate = rate;
        auto& t = s.addInstrumentTrack();   // the audio clip below goes straight in beside the notes, past the kinds, so the chain's sum can be checked
        trackId = t.id;
        SessionClip clip;
        clip.id = s.nextId++;
        clip.audio = constant (9000, 0.25f);
        clip.length = 9000;
        t.clips.push_back (clip);

        NoteClip notes;
        notes.position = 2000;
        notes.length = 4000;
        notes.loopLength = 1000;
        notes.notes = { { 60, 0, 100, 0.5f }, { 64, 300, 100, 0.5f } };
        SessionEdits::addNoteClip (s, trackId, notes);
        return s;
    }

    void testChain()
    {
        torq::uint32 trackId = 0;
        auto s = clicksSession (trackId);

        // A gain after the instrument (added first, the instrument still goes in front): the clip's
        // audio and the clicks summed, then halved.
        TrackEffects effects;
        effects.prepare (rate);
        auto gain = std::make_unique<GainPlugin>();
        gain->gain->value = 0.25f;
        effects.add (trackId, std::move (gain));
        auto click = std::make_unique<ClickInstrument> (37);
        auto* clickPtr = click.get();
        const auto instrumentSlot = effects.add (trackId, std::move (click));
        effects.move (trackId, 0, 1);
        effects.move (trackId, 1, 0);

        check (effects.getInstrument (trackId) == clickPtr && effects.getPlugin (trackId, 0) == clickPtr && effects.getSlotId (trackId, 0) == instrumentSlot
                   && effects.getNumSlots (trackId) == 2 && effects.getChainLatency (trackId) == 37 && TrackEffects::isInstrument (*clickPtr),
               "instrument tracks: an instrument added after an effect goes first in the chain and stays there through moves");

        const auto out = play (s, 0, 9000, 64, &effects);
        const std::vector<int> clicks { 2000, 2300, 3000, 3300, 4000, 4300, 5000, 5300 };
        auto placed = true, quiet = true;

        for (auto at : clicks)
            placed = placed && out.getSample (0, at) == 0.625f && out.getSample (1, at) == 0.625f
                            && out.getSample (0, at - 1) == 0.125f && out.getSample (0, at + 1) == 0.125f;

        for (auto at : { 6000, 6300, 1000, 8000 })
            quiet = quiet && out.getSample (0, at) == 0.125f;

        check (placed && quiet && clickPtr->notes.size() == 8 && clickPtr->offs.size() == 8,
               "instrument tracks: each note's click lands on its session frame through the instrument's 37-frame latency, added to "
               "the clip's audio and halved by the gain after it; nothing past the clip's end");

        const auto odd = play (s, 0, 9000, 1000, &effects);
        const auto ones = play (s, 0, 9000, 64, &effects);
        check (same (out, odd) && same (out, ones), "instrument tracks: the mix is the same in blocks of 64 and 1,000 frames, and again from the start");

        // Panned hard left: the instrument's output follows the track's pan, after the chain, so
        // nothing plays on the right, and the left is as it was (a stereo source: balance).
        auto panned = s;
        panned.tracks[0].pan = -1.0f;
        const auto leftOnly = play (panned, 0, 9000, 64, &effects);
        auto silentRight = true, sameLeft = true;

        for (int i = 0; i < 9000; ++i)
        {
            silentRight = silentRight && leftOnly.getSample (1, i) == 0.0f;
            sameLeft = sameLeft && leftOnly.getSample (0, i) == out.getSample (0, i);
        }

        check (silentRight && sameLeft, "instrument tracks: panned hard left, the instrument's output and the clip play on the left alone; the pan comes after the chain");

        // A jump: the instrument hears every note off, and the clicks after the jump still land.
        clickPtr->allOff = 0;
        const auto later = play (s, 4000, 2000, 64, &effects);
        check (clickPtr->allOff >= 1 && later.getSample (0, 300) == 0.625f && later.getSample (0, 1300) == 0.625f && later.getSample (0, 299) == 0.125f,
               "instrument tracks: after a jump the instrument is told all notes off, and plays in time from there");

        // Muted notes play nothing; bypassing the instrument leaves the clip alone.
        auto muted = s;
        SessionEdits::setNoteClipMuted (muted, muted.tracks[0].noteClips[0].id, true);
        const auto silent = play (muted, 0, 9000, 64, &effects);
        effects.setBypassed (trackId, 0, true);
        const auto bypassed = play (s, 0, 9000, 64, &effects);
        effects.setBypassed (trackId, 0, false);
        check (silent.getSample (0, 2000) == 0.125f && bypassed.getSample (0, 2000) == 0.125f && effects.getChainLatency (trackId) == 37,
               "instrument tracks: a muted note clip and a bypassed instrument both leave the clip's audio alone");

        // On a 5.1 track the instrument needs no copies and plays into L and R alone.
        TrackEffects wide;
        wide.prepare (rate);
        wide.makeCopy = [] (const torq::PluginDescription&) -> std::unique_ptr<torq::AudioPluginInstance> { return nullptr; };
        wide.add (trackId, std::make_unique<ClickInstrument> (0));
        const auto failed = wide.setWideTracks ({ trackId });
        auto track = s.tracks[0];
        track.fiveOne = true;
        torq::AudioBuffer<float> six (6, 64);

        for (int ch = 0; ch < 6; ++ch)
            torq::FloatVectorOperations::fill (six.getWritePointer (ch), 0.5f, 64);

        wide.process (track, 2000, six, 64, {});
        check (failed.isEmpty() && six.getSample (0, 0) == 1.5f && six.getSample (1, 0) == 1.5f && six.getSample (0, 1) == 0.5f
                   && six.getSample (2, 0) == 0.5f && six.getSample (5, 0) == 0.5f,
               "instrument tracks: on a 5.1 track the instrument is not copied, and plays into L and R, the other channels untouched");
    }

    void testSynth (AudioEngine& engine)
    {
        torq::PluginDescription synthDescription;

        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.fileOrIdentifier == BuiltInEffects::basicSynthId)
                synthDescription = d;

        torq::String error;
        auto synth = engine.pluginFormatManager.createPluginInstance (synthDescription, rate, 512, error);

        if (synth == nullptr)
        {
            check (false, "instrument tracks: the basic synth could not be made: " + error);
            return;
        }

        // A bare sine from the synth on a track, one note over the first half second.
        setPlain (*synth, "osc1Position", 0.0f);
        setPlain (*synth, "osc1RandomPhase", 0.0f);
        setPlain (*synth, "filter1Type", 0.0f);
        setPlain (*synth, "ampLevel", 0.0f);
        setPlain (*synth, "env1Attack", 0.0f);
        setPlain (*synth, "env1Decay", 0.0f);
        setPlain (*synth, "env1Sustain", 100.0f);
        setPlain (*synth, "env1Release", 0.0f);

        SessionState s;
        s.sampleRate = rate;
        auto& t = s.addInstrumentTrack();
        const auto trackId = t.id;
        NoteClip notes;
        notes.length = 48000;
        notes.notes = { { 69, 0, 24000, 1.0f } };
        SessionEdits::addNoteClip (s, trackId, notes);

        TrackEffects effects;
        effects.prepare (rate);
        const auto slotId = effects.add (trackId, std::move (synth));

        const auto plain = play (s, 0, 48000, 512, &effects);
        const auto sounding = rms (plain, 2000, 20000), after = rms (plain, 30000, 18000);
        check (sounding > 0.3 && after < 1.0e-6,
               "instrument tracks: the basic synth on a track plays a note clip (RMS " + torq::String (sounding, 3) + " through the note, "
                   + torq::String (after, 9) + " after it)");

        // Its level automated down to the bottom of its range (-40 dB): a hundredth of the sound.
        auto automated = s;
        automated.tracks[0].effectEnvelopes.push_back ({ slotId, "ampLevel", Envelope { { { 0, 0.0f }, { 47999, 0.0f } } } });
        const auto low = play (automated, 0, 48000, 512, &effects);
        const auto ratio = rms (low, 2000, 20000) / sounding;
        check (std::abs (ratio - 0.01) < 0.0005,
               "instrument tracks: an envelope on the synth's level follows it like any effect parameter (ratio " + torq::String (ratio, 5) + " for -40 dB)");

        // Freezing renders the note clips (they are in the source), and a bounce or mixdown loads
        // the same chain afresh from its XML (the synth's state as the envelope left it), instrument
        // first, and mixes the same as the live chain does now.
        const auto live = play (s, 0, 48000, 512, &effects);
        const auto frozen = SessionEdits::frozenSource (s, trackId);
        const auto* frozenTrack = frozen.findTrack (trackId);
        std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> xml;
        xml[trackId] = effects.createXml (trackId);
        TrackEffects offline;
        const auto errors = OfflineRender::loadTrackEffects (xml, engine.pluginFormatManager, rate, offline);
        const auto again = play (s, 0, 48000, 512, &offline);
        check (frozenTrack != nullptr && frozenTrack->noteClips.size() == 1 && xml[trackId] != nullptr && errors.isEmpty()
                   && offline.getInstrument (trackId) != nullptr && same (live, again),
               "instrument tracks: what freezing renders keeps the note clips, and the chain a bounce or mixdown loads from the "
                   "session's XML has the instrument first and mixes the same, bit for bit");

        // An envelope drawn on the instrument's own level (its slot first in the chain, as the A
        // menu names it): -20 dB, then 0 dB from 12,032 (a step's start), in its range of -40 to +6 dB. Saved in a session file
        // with the chain, read back, its chain loaded afresh: the envelope is the same, the
        // instrument keeps its slot, and what plays follows the envelope.
        const auto instrumentSlot = effects.getSlotId (trackId, 0);
        constexpr auto minus20 = 20.0f / 46.0f, zero = 40.0f / 46.0f;
        const Envelope drawn { { { 0, minus20 }, { 12031, minus20 }, { 12032, zero }, { 47999, zero } } };
        auto drawnOn = s;
        const auto set = SessionEdits::setEnvelope (drawnOn, trackId, AutomationTarget::effect (instrumentSlot, "ampLevel"), drawn);
        const auto file = torq::File::createTempFile (".tqsession");
        const auto saveError = SessionFile::save (drawnOn, file, [&effects] (torq::uint32 id) { return effects.createXml (id); });
        const auto loaded = SessionFile::load (file, engine.formatManager);
        file.deleteFile();

        const auto* back = loaded.state.tracks.size() == 1 ? &loaded.state.tracks[0] : nullptr;
        std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> loadedXml;

        for (auto& [id, chain] : loaded.effects)
            if (chain != nullptr)
                loadedXml[id] = std::make_unique<torq::XmlElement> (*chain);

        TrackEffects reloaded;
        const auto reloadErrors = OfflineRender::loadTrackEffects (loadedXml, engine.pluginFormatManager, rate, reloaded);
        const auto backId = back != nullptr ? back->id : 0u;
        auto* reloadedSynth = reloaded.getInstrument (backId);
        check (instrumentSlot == slotId && set && saveError.isEmpty() && loaded.error.isEmpty() && back != nullptr
                   && back->effectEnvelopes == drawnOn.tracks[0].effectEnvelopes && back->envelope (AutomationTarget::effect (instrumentSlot, "ampLevel")) == drawn
                   && reloadErrors.isEmpty() && reloadedSynth != nullptr && reloaded.getSlotId (backId, 0) == instrumentSlot,
               "instrument tracks: an envelope drawn on the instrument's parameter comes back from the session file, its instrument in the same slot");

        if (back == nullptr || reloadedSynth == nullptr)
            return;

        auto* level = TrackEffects::parametersById (*reloadedSynth)["ampLevel"];
        const auto heard = play (loaded.state, 0, 48000, 512, &reloaded);
        const auto quiet = rms (heard, 2000, 8000), loud = rms (heard, 14000, 8000);
        const auto followed = level != nullptr && std::abs (level->getValue() - zero) < 1.0e-6f;
        const auto liveHeard = play (drawnOn, 0, 48000, 512, &effects);
        check (followed && std::abs (quiet / loud - 0.1) < 0.0005 && std::abs (loud - sounding) < 0.001 * sounding && same (heard, liveHeard),
               "instrument tracks: reloaded, the instrument follows its envelope as it plays (" + torq::String (quiet / loud, 5)
                   + " of the sound at -20 dB before 12,032, the full sound after, its level left at the envelope's end), the same as before saving, bit for bit");
    }

    // Notes played live (the on-screen keyboard, a MIDI input) with the session stopped: the
    // chosen track's instrument sounds them through the player straight away.
    void testLivePlay (AudioEngine& engine)
    {
        torq::PluginDescription synthDescription;

        for (auto& d : BuiltInEffects::getDescriptions())
            if (d.fileOrIdentifier == BuiltInEffects::basicSynthId)
                synthDescription = d;

        torq::String error;
        auto synth = engine.pluginFormatManager.createPluginInstance (synthDescription, rate, 512, error);

        if (synth == nullptr)
        {
            check (false, "instrument tracks: the basic synth could not be made: " + error);
            return;
        }

        setPlain (*synth, "osc1Position", 0.0f);
        setPlain (*synth, "filter1Type", 0.0f);
        setPlain (*synth, "ampLevel", 0.0f);
        setPlain (*synth, "env1Attack", 0.0f);
        setPlain (*synth, "env1Sustain", 100.0f);

        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;

        AudioDocument document;
        Session session;
        session.reset (s, {});
        TrackEffects effects;
        effects.prepare (rate);
        effects.add (trackId, std::move (synth));

        MidiIn::Live live;
        DocumentPlayerProcessor player (document, session, effects, &live);
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 512);
        live.setTrack (trackId);

        torq::AudioBuffer<float> block (2, 512);
        torq::MidiBuffer midi;

        const auto loudest = [&] (int blocks)
        {
            float peak = 0.0f;

            for (int i = 0; i < blocks; ++i)
            {
                player.processBlock (block, midi);
                peak = torq::jmax (peak, block.getMagnitude (0, 512));
            }

            return peak;
        };

        const auto before = loudest (4);
        live.addMessage (torq::MidiMessage::noteOn (1, 69, 1.0f));
        const auto held = loudest (20);

        check (before == 0.0f && held > 0.5f,
               "instrument tracks: a note played live with the session stopped sounds through the chosen track's instrument (peak "
                   + torq::String (held, 3) + ")");

        // Also verify a freshly prepared player (prepareToPlay before setMode, state applied after
        // add) sounds a brief mouse tap (noteOn + noteOff 4 ms apart) inside one 512-sample block
        // before play() has ever been called.
        {
            auto tapSynth = engine.pluginFormatManager.createPluginInstance (synthDescription, rate, 512, error);
            if (tapSynth != nullptr)
            {
                torq::MemoryBlock saved;
                if (auto* basic = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (tapSynth.get()))
                    basic->loadPatch ("Industrial Whistle");
                tapSynth->getStateInformation (saved);
                auto* rawSynth = tapSynth.get();

                SessionState ts;
                ts.sampleRate = rate;
                const auto tid = ts.addInstrumentTrack().id;
                AudioDocument td;
                Session tSession;
                tSession.reset (ts, {});
                TrackEffects tFx;
                tFx.prepare (44100.0);
                tFx.add (tid, std::move (tapSynth));
                rawSynth->setStateInformation (saved.getData(), (int) saved.getSize());
                tFx.prepare (44100.0);

                MidiIn::Live tLive;
                DocumentPlayerProcessor tPlayer (td, tSession, tFx, &tLive);
                tPlayer.prepareToPlay (44100.0, 512);
                tPlayer.setMode (DocumentPlayerProcessor::Mode::session);
                tLive.setTrack (tid);
                tLive.keepSounding();

                const double tNow = 150000.0;
                tLive.addMessage (torq::MidiMessage::noteOn (1, 60, 0.8f).withTimeStamp (tNow));
                tLive.addMessage (torq::MidiMessage::noteOff (1, 60).withTimeStamp (tNow + 0.004));

                float tapPeak = 0.0f;
                for (int i = 0; i < 6; ++i)
                {
                    tPlayer.processBlock (block, midi);
                    tapPeak = torq::jmax (tapPeak, block.getMagnitude (0, 512));
                }
                check (tapPeak > 0.01f,
                       "instrument tracks: a brief 4 ms tap before play() with uptime timestamps still sounds Torqwave Synth (peak "
                           + torq::String (tapPeak, 4) + ")");
            }
        }
    }

    void testLiveThroughLock()
    {
        // A note played live whose off comes while the message thread holds the chains (here a
        // slow state save, as a plug-in just loaded may make) still ends: the off is given late,
        // not lost.
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;

        AudioDocument document;
        Session session;
        session.reset (s, {});
        TrackEffects effects;
        effects.prepare (rate);
        auto owned = std::make_unique<ClickInstrument> (0);
        auto& click = *owned;
        effects.add (trackId, std::move (owned));

        MidiIn::Live live;
        DocumentPlayerProcessor player (document, session, effects, &live);
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 512);
        live.setTrack (trackId);

        torq::AudioBuffer<float> block (2, 512);
        torq::MidiBuffer midi;
        const auto play = [&] (int blocks) { for (int i = 0; i < blocks; ++i) player.processBlock (block, midi); };

        live.addMessage (torq::MidiMessage::noteOn (1, 64, 1.0f));
        play (2);

        std::atomic<bool> saving { false }, release { false };
        click.onSaveState = [&]
        {
            saving = true;

            while (! release)
                std::this_thread::yield();
        };
        std::thread saver ([&] { effects.createXml (trackId); });

        while (! saving)
            std::this_thread::yield();

        live.addMessage (torq::MidiMessage::noteOff (1, 64));
        play (3);
        const auto offWhileLocked = click.offs.size();
        release = true;
        saver.join();
        click.onSaveState = nullptr;
        play (2);

        check (click.notes.size() == 1 && offWhileLocked == 0 && click.offs.size() == 1 && click.offs[0].first == 64,
               "instrument tracks: a live note-off that comes while the chains are held reaches the instrument once they are free ("
                   + torq::String ((int) click.offs.size()) + " offs, " + torq::String ((int) offWhileLocked) + " while held, "
                   + torq::String ((int) click.notes.size()) + " ons)");
    }
}

namespace
{
    void testStoppedClipNotes()
    {
        // Stopped, the session mixes the frames at the cursor block after block; a note clip's
        // note starting there must not start again each block (it never ended: a stuck note).
        // Only what is played live reaches the instrument.
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;
        NoteClip clip;
        clip.length = (torq::int64) rate;
        clip.notes = { { 60, 0, (torq::int64) (rate / 2), 0.8f } };
        SessionEdits::addNoteClip (s, trackId, clip);

        AudioDocument document;
        Session session;
        session.reset (s, {});
        TrackEffects effects;
        effects.prepare (rate);
        auto owned = std::make_unique<ClickInstrument> (0);
        auto& click = *owned;
        effects.add (trackId, std::move (owned));

        MidiIn::Live live;
        DocumentPlayerProcessor player (document, session, effects, &live);
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 512);
        live.setTrack (trackId);

        torq::AudioBuffer<float> block (2, 512);
        torq::MidiBuffer midi;
        live.addMessage (torq::MidiMessage::noteOn (1, 64, 1.0f));

        for (int i = 0; i < 20; ++i)
            player.processBlock (block, midi);

        live.addMessage (torq::MidiMessage::noteOff (1, 64));

        for (int i = 0; i < 4; ++i)
            player.processBlock (block, midi);

        const auto clipStarts = std::count_if (click.notes.begin(), click.notes.end(), [] (auto& n) { return n.first == 60; });
        const auto liveStarts = std::count_if (click.notes.begin(), click.notes.end(), [] (auto& n) { return n.first == 64; });
        check (clipStarts == 0 && liveStarts == 1 && click.offs.size() == 1,
               "instrument tracks: stopped, a note clip's note at the cursor is not played (" + torq::String ((int) clipStarts)
                   + " starts of it over 24 blocks), and a note played live is, once, and ends");
    }

    void testStopEndsNotes()
    {
        // Playback stopped in the middle of a clip's note: the note's off never comes, so the
        // instrument is told every note off the next time it runs (here at once, as with its
        // window open).
        SessionState s;
        s.sampleRate = rate;
        const auto trackId = s.addInstrumentTrack().id;
        NoteClip clip;
        clip.length = (torq::int64) (4 * rate);
        clip.notes = { { 60, 0, (torq::int64) (4 * rate), 0.8f } };
        SessionEdits::addNoteClip (s, trackId, clip);

        AudioDocument document;
        Session session;
        session.reset (s, {});
        TrackEffects effects;
        effects.prepare (rate);
        auto owned = std::make_unique<ClickInstrument> (0);
        auto& click = *owned;
        effects.add (trackId, std::move (owned));

        MidiIn::Live live;
        DocumentPlayerProcessor player (document, session, effects, &live);
        player.setMode (DocumentPlayerProcessor::Mode::session);
        player.prepareToPlay (rate, 512);
        torq::AudioBuffer<float> block (2, 512);
        torq::MidiBuffer midi;
        const auto run = [&] (int blocks) { for (int i = 0; i < blocks; ++i) player.processBlock (block, midi); };

        player.play (0, -1);
        run (10);
        const auto started = click.notes.size() == 1 && click.offs.empty();
        const auto offsWhilePlaying = click.allOff;
        player.pause();
        live.keepSounding();
        run (2);

        // Its own off, for the many instruments that ignore All Notes Off, and All Notes Off.
        check (started && click.allOff > offsWhilePlaying && click.offs.size() == 1 && click.offs[0].first == 60,
               "instrument tracks: stopping playback in the middle of a clip's note sends the instrument that note's off ("
                   + torq::String ((int) click.offs.size()) + ") and every note off, so the note does not go on sounding");

        // With the editor in front (an instrument's window open over it, a sound dragged to it from the Files panel)
        // a note played to the instrument is still heard.
        player.setMode (DocumentPlayerProcessor::Mode::document);
        live.setTrack (trackId);
        run (1000);     // the tail of what was sounding runs out (ten seconds)
        const auto notesBefore = click.notes.size();
        live.addMessage (torq::MidiMessage::noteOn (1, 64, 0.8f));
        float heard = 0.0f;

        for (int i = 0; i < 4; ++i)
        {
            player.processBlock (block, midi);
            heard = torq::jmax (heard, block.getMagnitude (0, block.getNumSamples()));
        }

        const auto played = click.notes.size() == notesBefore + 1 && click.notes.back().first == 64;
        live.addMessage (torq::MidiMessage::noteOff (1, 64));
        run (2);
        const auto letGo = ! click.offs.empty() && click.offs.back().first == 64;

        check (played && heard > 0.0f && letGo,
               "instrument tracks: with the editor in front and nothing playing, a note played to an instrument reaches it and is heard (peak " + torq::String (heard, 2)
                   + "), and so does its off");
    }

    void testLoopEndsHeldNotes()
    {
        // Transport looping across both mid-block wraps and exact block-boundary wraps
        // (e.g. a 96,000-frame 1-bar loop at 512 samples/block wraps mid-block on pass 1
        // and right on the block boundary on pass 2; at 256 samples/block every wrap is
        // block-aligned): a note whose off lands right at loopEnd must still receive its
        // note-off on every wrap so held notes never stick across passes.
        auto verifyLoopBlockSize = [] (int blockSize)
        {
            constexpr torq::int64 loopLen = 96000;
            SessionState s;
            s.sampleRate = rate;
            const auto trackId = s.addInstrumentTrack().id;
            NoteClip clip;
            clip.position = 0;
            clip.length = loopLen;
            clip.notes = { { 57, 0, 6000, 0.8f }, { 53, 90000, 6000, 0.8f } };
            SessionEdits::addNoteClip (s, trackId, clip);

            AudioDocument document;
            Session session;
            session.reset (s, {});
            TrackEffects effects;
            effects.prepare (rate);
            auto owned = std::make_unique<ClickInstrument> (0);
            auto& click = *owned;
            effects.add (trackId, std::move (owned));

            DocumentPlayerProcessor player (document, session, effects);
            player.setMode (DocumentPlayerProcessor::Mode::session);
            player.prepareToPlay (rate, blockSize);
            player.setLoop (0, loopLen);
            player.play (0, -1);

            torq::AudioBuffer<float> block (2, blockSize);
            torq::MidiBuffer midi;
            constexpr int passes = 4;
            const int totalBlocks = (int) ((loopLen * passes) / blockSize) + 2;

            for (int i = 0; i < totalBlocks; ++i)
                player.processBlock (block, midi);

            // Each of the 4 passes plays note 57 (at 0) and note 53 (at 90,000), plus
            // pass 5 starts note 57 in the extra tail blocks; every wrap (passes 0->1,
            // 1->2, 2->3, 3->4) must have ended note 53 right at the pass boundary.
            int off53 = 0, on57 = 0, on53 = 0;

            for (const auto& [pitch, at] : click.notes)
            {
                torq::ignoreUnused (at);
                if (pitch == 57) ++on57;
                if (pitch == 53) ++on53;
            }

            for (const auto& [pitch, at] : click.offs)
            {
                torq::ignoreUnused (at);
                if (pitch == 53) ++off53;
            }

            return on53 == passes && off53 == passes && on57 == passes + 1;
        };

        check (verifyLoopBlockSize (512) && verifyLoopBlockSize (256),
               "instrument tracks: transport loop wraps end notes held into loopEnd on both mid-block (512) and exact block-boundary (256) wraps");

        // Arrangement chain jump landing right on a block boundary must also end held notes.
        {
            SessionState s;
            s.sampleRate = rate;
            const auto trackId = s.addInstrumentTrack().id;
            NoteClip clip;
            clip.position = 0;
            clip.length = 4096;
            clip.notes = { { 60, 0, 1024, 0.8f }, { 64, 2048, 512, 0.8f } };
            SessionEdits::addNoteClip (s, trackId, clip);

            const auto secA = s.nextId++;
            const auto secB = s.nextId++;
            s.sections = { { secA, "A", 0, 1024, -1 }, { secB, "B", 2048, 1024, -1 } };
            s.arrangement = { secA, secB };
            s.playArrangement = true;

            AudioDocument document;
            Session session;
            session.reset (s, {});
            TrackEffects effects;
            effects.prepare (rate);
            auto owned = std::make_unique<ClickInstrument> (0);
            auto& click = *owned;
            effects.add (trackId, std::move (owned));

            DocumentPlayerProcessor player (document, session, effects);
            player.setMode (DocumentPlayerProcessor::Mode::session);
            player.prepareToPlay (rate, 512);
            player.play (0, -1);

            torq::AudioBuffer<float> block (2, 512);
            torq::MidiBuffer midi;
            for (int i = 0; i < 4; ++i)
                player.processBlock (block, midi);

            const auto ended60 = std::any_of (click.offs.begin(), click.offs.end(), [] (auto& e) { return e.first == 60; });
            const auto played64 = std::any_of (click.notes.begin(), click.notes.end(), [] (auto& e) { return e.first == 64; });
            check (ended60 && played64,
                   "instrument tracks: arrangement chain jump on a block boundary ends notes held into section end");
        }

        // Stepped automation on an instrument track with a non-64-aligned block start must not shift MIDI timing.
        {
            SessionState s;
            s.sampleRate = rate;
            const auto trackId = s.addInstrumentTrack().id;
            NoteClip clip;
            clip.position = 0;
            clip.length = 2048;
            clip.notes = { { 60, 20, 100, 0.8f } };
            SessionEdits::addNoteClip (s, trackId, clip);

            TrackEffects effects;
            effects.prepare (rate);
            auto owned = std::make_unique<ClickInstrument> (0);
            auto& click = *owned;
            const auto slotId = effects.add (trackId, std::move (owned));

            TrackModulator mod;
            mod.enabled = true;
            mod.targetSlotId = slotId;
            mod.targetParameterId = "0";
            s.tracks[0].modulators.push_back (mod);

            torq::AudioBuffer<float> buf (2, 128);
            buf.clear();
            effects.process (s.tracks[0], 20, buf, 128, {});

            check (click.notes.size() == 1 && click.notes[0].first == 60 && click.notes[0].second == 0,
                   "instrument tracks: stepped modulation/automation on a non-64-aligned block keeps MIDI note timing exact");
        }
    }

    void testAddInstrumentTrack (AudioEngine& engine)
    {
        // The instruments the app offers: the built-in synth first, named with where it is from;
        // Add Instrument Track makes a track named after one, selects it and gives it the instrument.
        BuiltInEffects::addTo (engine.knownPlugins);
        const auto known = Instrument::known (engine.knownPlugins);
        const auto builtInFirst = ! known.isEmpty() && known[0].fileOrIdentifier == BuiltInEffects::basicSynthId
                                  && Instrument::title (known[0]) == "Torqwave Synth (built in)"
                                  && std::all_of (known.begin(), known.end(), [] (auto& d) { return d.isInstrument; });

        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        engine.session.reset (s, {});
        MultitrackView view (engine);
        view.setBounds (0, 0, 800, 300);
        view.addInstrumentTrack (known[0]);
        const auto state = engine.session.getState();
        const auto trackId = state->tracks.size() == 2 ? state->tracks[1].id : 0u;

        // The view hears of the new track by a change message, and the instrument is made asynchronously.
        const auto selected = TestUtils::runUntil ([&] { return view.getSelectedTrack() == 1; }, 5000);
        const auto added = state->tracks.size() == 2 && state->tracks[1].name == "Torqwave Synth" && state->tracks[1].isInstrument && selected;
        const auto loaded = TestUtils::runUntil ([&] { return engine.getTrackEffects().getInstrument (trackId) != nullptr; }, 10000);

        // A right-click on a lane away from the clips: adding tracks anywhere, notes on an
        // instrument track's lane alone; Add Track adds one.
        const auto itemsAt = [&view] (torq::Point<int> p)
        {
            torq::StringArray names;
            auto menu = view.laneMenuAt (p);

            for (torq::PopupMenu::MenuItemIterator it (menu); it.next();)
                if (! it.getItem().isSeparator)
                    names.add (it.getItem().text);

            return names;
        };
        const auto x = MultitrackView::headerWidth + 100, laneMiddle = view.getLaneHeight() / 2;
        const auto onAudio = itemsAt ({ x, MultitrackView::rulerHeight + laneMiddle });
        const auto onInstrument = itemsAt ({ x, MultitrackView::rulerHeight + view.getLaneHeight() + laneMiddle });
        const auto below = itemsAt ({ x, MultitrackView::rulerHeight + 2 * view.getLaneHeight() + laneMiddle });
        const auto adds = [] (const torq::StringArray& n) { return n.contains ("Add Track") && n.contains ("Add Instrument Track") && n.contains ("Add Bus")
                                                                   && n.contains ("Paste Here") && n.contains ("Select All Clips"); };
        auto addTrack = view.laneMenuAt ({ x, MultitrackView::rulerHeight + laneMiddle });

        for (torq::PopupMenu::MenuItemIterator it (addTrack); it.next();)
            if (it.getItem().text == "Add Track" && it.getItem().action != nullptr)
                it.getItem().action();

        const auto tracksAfter = engine.session.getState()->tracks.size();

        // The track list's empty space below the headers is the view's, so its right-click opens that menu.
        view.setSize (800, 900);
        view.setVisible (true);
        const auto belowHeaders = view.getComponentAt (torq::Point<int> (20, 700)) == &view;
        check (adds (onAudio) && adds (onInstrument) && adds (below)
                   && onInstrument.contains ("Add Notes Here...") && onInstrument.contains ("Add Trigger Here")
                   && ! onAudio.contains ("Add Notes Here...") && ! below.contains ("Add Trigger Here") && tracksAfter == 3 && belowHeaders,
               "multitrack: a right-click on the lanes offers Add Track, Add Instrument Track and Add Bus, Paste and Select All, with notes "
               "and a trigger on an instrument track's lane alone, and below the track headers; Add Track adds one (" + onInstrument.joinIntoString (", ") + ")");

        view.removeTrackInstrument (trackId);
        // The menu: a few scanned instruments of one format flat with their format and maker in the
        // name; many, or a few in more than one format, in submenus a format and a maker; the
        // built-in always first and plain.
        const auto fake = [] (const torq::String& name, const torq::String& format, const torq::String& maker)
        {
            torq::PluginDescription d;
            d.name = name;
            d.pluginFormatName = format;
            d.manufacturerName = maker;
            d.isInstrument = true;
            d.fileOrIdentifier = format + ":" + maker + ":" + name;
            return d;
        };
        torq::Array<torq::PluginDescription> few { known[0], fake ("Zed", "VST3", "Acme"), fake ("Alpha", "VST3", "Beta Labs") };
        torq::Array<torq::PluginDescription> mixed { known[0], fake ("Zed", "VST3", "Acme"), fake ("Alpha", "AudioUnit", "Beta Labs") };
        torq::PopupMenu fewMenu, mixedMenu, manyMenu;
        torq::PluginDescription chosen;
        Instrument::addMenu (fewMenu, few, [&chosen] (const torq::PluginDescription& d) { chosen = d; });
        torq::StringArray fewTexts;
        auto fewSubmenus = 0;

        for (torq::PopupMenu::MenuItemIterator it (fewMenu); it.next();)
        {
            fewTexts.add (it.getItem().text);
            fewSubmenus += it.getItem().subMenu != nullptr ? 1 : 0;
        }

        Instrument::addMenu (mixedMenu, mixed, [&chosen] (const torq::PluginDescription& d) { chosen = d; });
        torq::StringArray mixedTexts;

        for (torq::PopupMenu::MenuItemIterator it (mixedMenu); it.next();)
            mixedTexts.add (it.getItem().text + (it.getItem().subMenu != nullptr ? " >" : ""));

        auto many = mixed;

        for (int i = 0; i < Instrument::groupFrom; ++i)
            many.add (fake ("Synth " + torq::String (i), i % 2 == 0 ? "VST3" : "AudioUnit", i % 3 == 0 ? "Acme" : "Beta Labs"));

        Instrument::addMenu (manyMenu, many, [&chosen] (const torq::PluginDescription& d) { chosen = d; });
        torq::StringArray manyTexts;

        for (torq::PopupMenu::MenuItemIterator it (manyMenu); it.next();)
            manyTexts.add (it.getItem().text + (it.getItem().subMenu != nullptr ? " >" : ""));

        const auto flat = fewTexts.size() == 3 && fewTexts[0] == "Torqwave Synth (built in)" && fewTexts[1] == "Zed (VST3, Acme)" && fewTexts[2] == "Alpha (VST3, Beta Labs)" && fewSubmenus == 0;
        const auto grouped = manyTexts.size() == 3 && manyTexts[0] == "Torqwave Synth (built in)" && manyTexts[1] == "Audio Units >" && manyTexts[2] == "VST3 >";
        const auto byFormat = mixedTexts == torq::StringArray { "Torqwave Synth (built in)", "Audio Units >", "VST3 >" };
        check (flat && grouped && byFormat, "instrument tracks: the instrument menu lists a few scanned instruments of one format flat with their format and maker, and many, "
                                            "or a few in two formats, under a submenu a format and a maker, the built-in always first ("
                                            + fewTexts.joinIntoString (", ") + " / " + mixedTexts.joinIntoString (", ") + " / " + manyTexts.joinIntoString (", ") + ")");

        check (builtInFirst && added && loaded && engine.getTrackEffects().getInstrument (trackId) == nullptr,
               "instrument tracks: the known instruments start with the Torqwave Synth (built in); Add Instrument Track adds a track named after "
               "it, selected, with the instrument first in its chain, and Remove Instrument takes it out"
                   + torq::String (builtInFirst ? "" : " [known]") + (added ? "" : " [added]") + (loaded ? "" : " [loaded]"));
        engine.clearTrackEffects();
    }
}

namespace
{
    /** The musical timebase: clips on a musical track keep their bars and beats through tempo
        edits, a note clip's notes, lanes, loop and length scaled with its bars; a track in time
        keeps its clips where they are. */
    void testMusicalTimebase()
    {
        // At 120 a minute (a beat 24000 frames, a bar 96000): an audio track in time, an
        // instrument track (musical, as new ones are) with a clip over bar 2 (notes at its start
        // and halfway, a lane point halfway, repeating every bar), and an audio track made
        // musical with a clip at bar 2.
        SessionState s;
        s.sampleRate = rate;
        s.addTrack();
        s.addInstrumentTrack();
        s.addTrack();
        const auto wav = torq::File ("/tmp/beat.wav");
        SessionEdits::addClip (s, 0, wav, constant (48000, 0.25f), 96000);
        NoteClip pattern;
        pattern.length = 96000;
        pattern.loopLength = 96000;
        pattern.notes = { { 60, 0, 24000, 0.8f }, { 64, 48000, 24000, 0.8f } };
        pattern.lanes = { { 1, Envelope { { { 48000, 0.5f } } } } };
        SessionEdits::placeNoteClip (s, 1, pattern, 96000);
        SessionEdits::addClip (s, 2, wav, constant (48000, 0.25f), 96000);
        const auto made = s.tracks[1].musical && ! s.tracks[0].musical && ! s.tracks[2].musical
                          && SessionEdits::setTrackMusical (s, s.tracks[2].id, true) && ! SessionEdits::setTrackMusical (s, s.tracks[2].id, true);

        // The tempo halved: bar 2 starts at 192000. The musical tracks' clips move there, the
        // note clip's notes, lane, loop and length doubled, the audio clip as long as it was;
        // the track in time keeps its clip at 96000. Refused: the same again, or out of range.
        auto half = s;
        const auto changed = SessionEdits::setTempo (half, 60.0, 4) && ! SessionEdits::setTempo (half, 60.0, 4) && ! SessionEdits::setTempo (half, 10.0, 4);
        const auto& n = half.tracks[1].noteClips[0];
        const auto followed = n.position == 192000 && n.length == 192000 && n.loopLength == 192000
                              && n.notes == std::vector<ClipNote> { { 60, 0, 48000, 0.8f }, { 64, 96000, 48000, 0.8f } }
                              && n.lanes.size() == 1 && n.lanes[0].envelope.points == std::vector<AutomationPoint> { { 96000, 0.5f } }
                              && half.tracks[2].clips[0].position == 192000 && half.tracks[2].clips[0].length == 48000
                              && half.tracks[0].clips[0].position == 96000;
        check (made && changed && followed,
               "musical timebase: new instrument tracks are musical, audio tracks in time (one made musical, once); the tempo halved moves a musical track's clips to their bars, "
               "doubling a note clip's notes, lane, loop and length and keeping an audio clip's length, while a track in time keeps its clips where they were");

        // A tempo change at the clip's bar to 240 a minute: the note clip still starts where its
        // bar does and spans the bar, now half as long; the change removed, it is as it was.
        auto later = s;
        const auto faster = SessionEdits::setTempoChange (later, { 1, 240.0, 4 });
        const auto& n2 = later.tracks[1].noteClips[0];
        const auto squeezed = faster && n2.position == 96000 && n2.length == 48000 && n2.loopLength == 48000
                              && n2.notes == std::vector<ClipNote> { { 60, 0, 12000, 0.8f }, { 64, 24000, 12000, 0.8f } }
                              && n2.lanes[0].envelope.points == std::vector<AutomationPoint> { { 24000, 0.5f } }
                              && later.tracks[2].clips[0].position == 96000 && later.tracks[2].clips[0].length == 48000;
        const auto removed = SessionEdits::removeTempoChange (later, 1);
        const auto& n3 = later.tracks[1].noteClips[0];
        check (squeezed && removed && n3.position == 96000 && n3.length == 96000 && n3.loopLength == 96000 && n3.notes == pattern.notes
                   && n3.lanes[0].envelope.points == std::vector<AutomationPoint> { { 48000, 0.5f } },
               "musical timebase: a tempo change at a note clip's bar squeezes it to the bar's new length, notes and lane with it, and removing the change puts it back");

        // Never a bus or a folder. The timebase is kept in the session file; a file from before
        // it loads every track in time.
        auto withBus = s;
        withBus.addBus();
        withBus.addFolder();
        const auto refused = ! SessionEdits::setTrackMusical (withBus, withBus.tracks[3].id, true) && ! SessionEdits::setTrackMusical (withBus, withBus.tracks[4].id, true);
        torq::AudioFormatManager formats;
        formats.registerBasicFormats();
        const auto file = torq::File::createTempFile (".tqsession");
        const auto saved = SessionFile::save (s, file).isEmpty();
        const auto reloaded = SessionFile::load (file, formats);
        auto xml = torq::XmlDocument::parse (file);

        for (auto* t : xml->getChildWithTagNameIterator ("TRACK"))
            t->removeAttribute ("musical");

        xml->writeTo (file);
        const auto old = SessionFile::load (file, formats);
        file.deleteFile();
        check (refused && saved && reloaded.error.isEmpty() && reloaded.state.tracks.size() == 3
                   && ! reloaded.state.tracks[0].musical && reloaded.state.tracks[1].musical && reloaded.state.tracks[2].musical
                   && old.error.isEmpty() && old.state.tracks.size() == 3 && ! old.state.tracks[1].musical && ! old.state.tracks[2].musical,
               "musical timebase: never a bus or a folder; kept in the session file, and a file from before it loads every track in time");
    }
}

namespace
{
    /** Notes across clips: transposed (kept to 0 to 127), given a velocity or scaled (kept to
        1 to 127), and quantized to lines of the session (never before the clip's timeline start). */
    void testNoteFunctions()
    {
        SessionState s;
        s.sampleRate = rate;
        s.addInstrumentTrack();
        NoteClip pattern;
        pattern.length = 48000;
        pattern.notes = { { 60, 0, 24000, 0.8f }, { 120, 6500, 12000, 0.5f }, { 64, 11000, 24000, 1.0f } };
        const auto id = SessionEdits::placeNoteClip (s, 0, pattern, 96000);
        const auto notes = [&] { return s.tracks[0].noteClips[0].notes; };
        const auto pitches = [&] { torq::String t; for (auto& n : notes()) t << n.pitch << " "; return t.trim(); };

        const auto up = SessionEdits::transposeNotes (s, { id }, 12) == 1 && pitches() == "72 127 76";
        const auto still = SessionEdits::transposeNotes (s, { id }, 0) == 0 && SessionEdits::transposeNotes (s, { 999 }, 5) == 0;
        const auto down = SessionEdits::transposeNotes (s, { id }, -80) == 1 && pitches() == "0 47 0";
        check (up && still && down, "notes across clips: transposed by semitones, each pitch kept to 0 to 127 (" + pitches() + "); nothing by 0 or for no such clip");

        const auto velocities = [&] { torq::String t; for (auto& n : notes()) t << torq::roundToInt (n.velocity * 127.0f) << " "; return t.trim(); };
        const auto set = SessionEdits::setNotesVelocity (s, { id }, 100, 1.0) == 1 && velocities() == "100 100 100";
        const auto scaled = SessionEdits::setNotesVelocity (s, { id }, 0, 0.5) == 1 && velocities() == "50 50 50";
        const auto clamped = SessionEdits::setNotesVelocity (s, { id }, 0, 4.0) == 1 && velocities() == "127 127 127"
                             && SessionEdits::setNotesVelocity (s, { id }, 0, 0.001) == 1 && velocities() == "1 1 1";
        check (set && scaled && clamped, "notes across clips: velocity set to a value, or scaled, kept to 1 to 127 (" + velocities() + ")");

        // Lines every 6000 session frames: a note at 6500 of a clip at 96000 goes to 6000, one at
        // 11000 to 12000; a line before the timeline's start is not crossed.
        const auto lines = [] (torq::int64 frame) { return (torq::int64) std::llround ((double) frame / 6000.0) * 6000; };
        const auto quantized = SessionEdits::quantizeNotes (s, { id }, lines) == 1;
        const auto starts = [&] { torq::String t; for (auto& n : notes()) t << n.start << " "; return t.trim(); };
        const auto onLines = starts() == "0 6000 12000" && SessionEdits::quantizeNotes (s, { id }, lines) == 0;
        SessionEdits::moveNoteClip (s, id, 0, 2000);   // the clip's origin at 2000: a note at 0 (frame 2000) rounds to 0, kept at the start
        const auto kept = SessionEdits::quantizeNotes (s, { id }, lines) == 1 && starts() == "0 4000 10000";
        check (quantized && onLines && kept, "notes across clips: quantized to the nearest session line (" + starts() + "), a note never before the clip's timeline start");
    }
    torq::File writeFloatWav (const torq::File& file, const torq::AudioBuffer<float>& audio)
    {
        file.deleteFile();
        std::unique_ptr<torq::OutputStream> stream = std::make_unique<torq::FileOutputStream> (file);
        auto writer = torq::WavAudioFormat().createWriterFor (stream, torq::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (audio.getNumChannels()).withBitsPerSample (32)
                                                                          .withSampleFormat (torq::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer != nullptr)
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());

        return file;
    }

    std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> chainFor (torq::uint32 trackId, const torq::XmlElement& effects)
    {
        std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> xml;
        xml[trackId] = std::make_unique<torq::XmlElement> (effects);
        return xml;
    }

    /** Torqwave Sampler on a session's track: a clip sliced onto it, the chain loaded afresh, the tempo, Generate from Instrument, a sequence's voice. */
    void testSampler (AudioEngine& engine)
    {
        const auto folder = torq::File::createTempFile ("samplertrack");
        folder.createDirectory();

        // Two seconds of hits: bursts of a falling tone, left and right a little different, at uneven times.
        constexpr int loopFrames = 96000;
        torq::AudioBuffer<float> loop (2, loopFrames);
        loop.clear();

        for (const auto [when, hz, level] : { std::tuple { 0.0, 90.0, 0.8 }, std::tuple { 0.25, 1800.0, 0.3 }, std::tuple { 0.5, 220.0, 0.6 }, std::tuple { 0.75, 2400.0, 0.3 },
                                              std::tuple { 1.0, 90.0, 0.8 }, std::tuple { 1.19, 90.0, 0.5 }, std::tuple { 1.5, 220.0, 0.6 }, std::tuple { 1.75, 2000.0, 0.35 } })
            for (int i = 0; i < 9000; ++i)
            {
                const auto t = i / rate;
                const auto x = level * std::exp (-t * 28.0) * std::sin (torq::MathConstants<double>::twoPi * hz * t * (1.0 + 0.3 * std::exp (-t * 60.0)));
                const auto at = (int) (when * rate) + i;
                loop.addSample (0, at, (float) x);
                loop.addSample (1, at, (float) (0.8 * x));
            }

        const auto loopFile = writeFloatWav (folder.getChildFile ("Hits.wav"), loop);
        const auto loaded = AudioFileIO::load (loopFile, engine.formatManager);

        SessionState s;
        s.sampleRate = rate;
        auto& audioTrack = s.addTrack();
        SessionClip clip;
        clip.id = 9001;
        clip.name = "Hits";
        clip.source = loopFile;
        clip.audio = loaded.snapshot;
        clip.position = 24000;
        clip.length = loopFrames;
        audioTrack.clips.push_back (clip);
        constexpr int total = 24000 + loopFrames + 24000;
        const auto asAudio = play (s, 0, total, 512, nullptr);

        // Slice to Sampler Track, its chain loaded as the app loads it: the session sounds as it did.
        torq::String error;
        const auto sound = SamplerTrack::soundOf (s, 9001, error);
        const auto made = sound.has_value() ? SamplerTrack::make (*sound, true) : SamplerTrack::Made();

        if (made.effects == nullptr)
        {
            check (false, "sampler on a track: a clip is made into a sampler (" + error + made.error + ")");
            folder.deleteRecursively();
            return;
        }

        auto sliced = s;
        const auto placed = SamplerTrack::place (sliced, made, clip.position, 9001);
        TrackEffects chain;
        const auto loadErrors = OfflineRender::loadTrackEffects (chainFor (placed.trackId, *made.effects), engine.pluginFormatManager, rate, chain);
        const auto asNotes = play (sliced, 0, total, 512, &chain);
        const auto* notes = sliced.findTrack (placed.trackId) != nullptr && sliced.findTrack (placed.trackId)->noteClips.size() == 1 ? &sliced.findTrack (placed.trackId)->noteClips[0] : nullptr;
        auto apart = 0.0f;
        int slices = 0;

        if (notes != nullptr)
        {
            std::vector<torq::int64> cuts { notes->position + notes->length };

            for (auto& n : notes->notes)
                cuts.push_back (notes->position + n.start);

            slices = (int) notes->notes.size();

            for (int i = 0; i < total; ++i)
                if (std::none_of (cuts.begin(), cuts.end(), [i] (torq::int64 cut) { return std::abs ((torq::int64) i - cut) < 72; }))
                    apart = torq::jmax (apart, std::abs (asNotes.getSample (0, i) - asAudio.getSample (0, i)), std::abs (asNotes.getSample (1, i) - asAudio.getSample (1, i)));
        }

        check (loadErrors.isEmpty() && chain.getInstrument (placed.trackId) != nullptr && slices == 8 && apart < 1.0e-5f && rms (asAudio, 24000, 4000) > 0.05,
               "sampler on a track: a clip of eight hits sliced to a sampler track plays, from its " + torq::String (slices) + " notes with the audio clip muted, what the clip played: within "
                   + torq::String (torq::Decibels::gainToDecibels (apart), 1) + " dB away from the cuts (1.5 ms either side of each)");

        // The chain a freeze, bounce or mixdown loads afresh from the session's XML mixes the same, at any block size.
        {
            const auto xml = chain.createXml (placed.trackId);
            TrackEffects fresh, small;
            const auto errors = OfflineRender::loadTrackEffects (chainFor (placed.trackId, *xml), engine.pluginFormatManager, rate, fresh)
                                + OfflineRender::loadTrackEffects (chainFor (placed.trackId, *xml), engine.pluginFormatManager, rate, small);
            const auto frozen = SessionEdits::frozenSource (sliced, placed.trackId);
            check (errors.isEmpty() && same (asNotes, play (sliced, 0, total, 512, &fresh)) && same (asNotes, play (sliced, 0, total, 100, &small))
                       && frozen.findTrack (placed.trackId) != nullptr && frozen.findTrack (placed.trackId)->noteClips.size() == 1,
                   "sampler on a track: the chain a freeze, bounce or mixdown loads afresh from the session mixes the same as the one playing, bit for bit, in blocks of 512 and of 100");

            // Generate from Instrument: the sampler from its state, a slice's key played.
            torq::PluginDescription description;

            for (auto& d : BuiltInEffects::getDescriptions())
                if (d.fileOrIdentifier == BuiltInEffects::samplerId)
                    description = d;

            torq::MemoryBlock state;
            chain.getInstrument (placed.trackId)->getStateInformation (state);
            torq::AudioBuffer<float> generated;
            const auto renderError = Instrument::render (engine.pluginFormatManager, description, state, Instrument::together ({ 36 }, 0.2, 0.5, 1.0f), rate, 2, generated);
            auto firstSlice = generated.getNumSamples() == 24000;

            for (int i = 100; firstSlice && i < 8000; ++i)
                firstSlice = std::abs (generated.getSample (0, i) - loop.getSample (0, i)) < 1.0e-5f;

            check (renderError.isEmpty() && firstSlice && InstrumentKeys::kindFor (*chain.getInstrument (placed.trackId)) == InstrumentKeys::Kind::kit,
                   "sampler on a track: Generate from Instrument, given the sampler's state, plays the first slice from C2 as it is in the file; Audition plays a sliced sampler a kit's beat");

            // A sequence saved with the sampler as its voice brings it back, samples and all.
            auto q = SequenceFile::fromClip (sliced, placed.clipId, chain.createXml (placed.trackId));
            const auto file = folder.getChildFile ("Hits.tqseq");
            const auto saveError = q.has_value() ? SequenceFile::save (*q, file) : torq::String ("no sequence");
            torq::String loadError;
            const auto back = SequenceFile::load (file, loadError);
            SessionState other;
            other.sampleRate = rate;
            const auto dropped = back.has_value() ? SequenceFile::place (other, *back, -1, 0, false) : SequenceFile::Placed();
            TrackEffects voice;
            const auto voiceErrors = dropped.effects != nullptr ? OfflineRender::loadTrackEffects (chainFor (dropped.trackId, *dropped.effects), engine.pluginFormatManager, rate, voice)
                                                                : torq::String ("no voice");
            auto* voiced = dynamic_cast<BuiltInEffects::SamplerProcessor*> (voice.getInstrument (dropped.trackId));

            check (saveError.isEmpty() && loadError.isEmpty() && voiceErrors.isEmpty() && voiced != nullptr && voiced->getZones().size() == 8 && voiced->getZones()[0].sample != nullptr
                       && voiced->getSlicing().on && rms (play (other, 0, loopFrames, 512, &voice), 0, 4000) > 0.05,
                   "sampler on a track: a sequence saved with the sampler as its voice, dropped into another session, brings the sampler back with its eight slices and their sample, and plays");
        }

        // Its LFO in note values follows the session's tempo.
        {
            torq::AudioBuffer<float> steady (1, 5 * 48000);
            torq::FloatVectorOperations::fill (steady.getWritePointer (0), 0.5f, steady.getNumSamples());
            const auto steadyFile = writeFloatWav (folder.getChildFile ("Steady.wav"), steady);
            auto sampler = std::make_unique<BuiltInEffects::SamplerProcessor>();
            Sampler::Zone z;
            z.sample = Sampler::sharedSample (steadyFile, error);
            z.file = steadyFile;
            sampler->setZones ({ z });
            setPlain (*sampler, "lfoLevel", 100.0f);
            setPlain (*sampler, "lfoSync", 4.0f);      // 1/4
            setPlain (*sampler, "velocity", 0.0f);

            SessionState t;
            t.sampleRate = rate;
            const auto trackId = t.addInstrumentTrack().id;
            NoteClip held;
            held.length = 4 * 48000;
            held.notes = { { 60, 0, 4 * 48000 - 100, 1.0f } };
            SessionEdits::addNoteClip (t, trackId, held);
            TrackEffects effects;
            effects.prepare (rate);
            const auto slotId = effects.add (trackId, std::move (sampler));

            auto dips = [] (const torq::AudioBuffer<float>& out)
            {
                const auto* x = out.getReadPointer (0);
                auto low = 1.0e9f, high = 0.0f;

                for (int i = 1000; i < out.getNumSamples() - 1000; ++i)
                {
                    low = torq::jmin (low, x[i]);
                    high = torq::jmax (high, x[i]);
                }

                const auto middle = 0.5f * (low + high);
                int count = 0;

                for (int i = 1001; i < out.getNumSamples() - 1000; ++i)
                    count += x[i - 1] >= middle && x[i] < middle ? 1 : 0;

                return count;
            };

            t.tempo = 120.0;
            const auto at120 = dips (play (t, 0, 4 * 48000, 512, &effects));
            t.tempo = 90.0;
            const auto at90 = dips (play (t, 0, 4 * 48000, 512, &effects));

            // And a parameter of it follows an envelope, as any instrument's does: its level 20 dB down.
            t.tempo = 120.0;
            const auto full = rms (play (t, 0, 48000, 512, &effects), 2000, 40000);
            constexpr auto down = 22.0f / 54.0f;      // -26 dB in its range of -48 to +6: 20 dB under the -6 it comes at
            t.tracks[0].effectEnvelopes.push_back ({ slotId, "level", Envelope { { { 0, down }, { 4 * 48000, down } } } });
            const auto quiet = rms (play (t, 0, 48000, 512, &effects), 2000, 40000);

            check (at120 == 8 && at90 == 6 && std::abs (torq::Decibels::gainToDecibels (quiet / full) + 20.0) < 0.2,
                   "sampler on a track: its LFO at 1/4 dips the level " + torq::String (at120) + " times in four seconds at the session's 120 BPM and " + torq::String (at90)
                       + " at 90; an envelope on its Level 20 dB down plays " + torq::String (torq::Decibels::gainToDecibels (quiet / full), 1) + " dB");
        }

        folder.deleteRecursively();
    }
}

bool writeSessionReference (AudioEngine& engine, const torq::File& folder, bool writeFixtures)
{
    // Sessions with Torqwave Synth on their tracks, kept as fixtures (Tests/Fixtures/SynthSessions)
    // written once by the 0.22.0 engine, so a later build plays the files that one saved and can
    // never write them afresh and pass against itself: factory and Complex patches and
    // a hand-set one, automation on the synth's level, cutoff, macros, an LFO's rate and an FM
    // depth, and note clips with mod-wheel, CC 74 and pitch-bend lanes. Each session is loaded,
    // its chains made afresh as a bounce makes them, and played for six seconds; the hash of each
    // goes to hashes.txt in the folder. A fixture missing is a failure; --write-session-fixtures
    // writes them, and only where none is.
    folder.createDirectory();
    const auto fixtures = torq::File::getCurrentWorkingDirectory().getChildFile ("Tests/Fixtures/SynthSessions");
    torq::PluginDescription synthDescription;

    for (auto& d : BuiltInEffects::getDescriptions())
        if (d.fileOrIdentifier == BuiltInEffects::basicSynthId)
            synthDescription = d;

    struct Part
    {
        torq::String patch;                                            // a factory or Complex patch, or empty to set by hand
        std::vector<std::pair<torq::String, float>> settings;          // plain values set after it
        std::vector<ClipNote> notes;
        std::vector<std::pair<torq::String, Envelope>> automation;     // parameter, its envelope (0 to 1)
        std::vector<ControllerLane> lanes;
    };

    const auto phrase = [] (std::vector<int> keys, torq::int64 step, torq::int64 hold, float velocity)
    {
        std::vector<ClipNote> n;
        torq::int64 at = 0;

        for (auto k : keys)
        {
            n.push_back ({ k, at, hold, velocity });
            velocity = torq::jlimit (0.2f, 1.0f, velocity * 0.87f + 0.11f);
            at += step;
        }

        return n;
    };

    const auto ramp = [] (float a, float b) { return Envelope { { { 0, a }, { 144000, b }, { 287999, a } } }; };

    const auto part = [] (const char* patch, std::vector<ClipNote> notes) { Part p; p.patch = patch; p.notes = std::move (notes); return p; };
    std::vector<std::vector<Part>> sessions (3);

    // One track: a factory bass, its level, cutoff and first macro automated.
    sessions[0].push_back (part ("Iron Motion", phrase ({ 33, 33, 45, 33, 36, 33, 43, 31, 33, 33, 45, 40 }, 12000, 9000, 0.9f)));
    sessions[0].back().automation = { { "ampLevel", ramp (0.75f, 0.9f) }, { "filter1Cutoff", ramp (0.3f, 0.7f) }, { "macro1", ramp (0.0f, 1.0f) } };

    // Three tracks: two Complex patches with macros, an LFO's rate and CC 74 moving, and a nine-oscillator
    // synth set by hand (FM From, unison, a slot) with its FM depth automated, the wheel and the bend moving.
    sessions[1].push_back (part ("Rivet Engine", phrase ({ 33, 36, 33, 31, 33, 40, 33, 38 }, 18000, 15000, 1.0f)));
    sessions[1].back().automation = { { "macro2", ramp (0.0f, 1.0f) }, { "macro4", ramp (0.5f, 0.0f) } };
    sessions[1].push_back (part ("Caustic Lattice", phrase ({ 45, 45, 57, 45, 48, 45, 55, 43 }, 18000, 12000, 0.8f)));
    sessions[1].back().automation = { { "macro1", ramp (0.2f, 0.9f) }, { "lfo1Rate", ramp (0.4f, 0.6f) } };
    sessions[1].back().lanes = { ControllerLane { 74, Envelope { { { 0, 0.2f }, { 200000, 1.0f } } } } };
    sessions[1].push_back (part ("", { { 57, 0, 96000, 0.7f }, { 60, 0, 96000, 0.6f }, { 64, 0, 96000, 0.8f }, { 55, 120000, 120000, 1.0f }, { 62, 120000, 120000, 0.5f } }));
    sessions[1].back().settings = { { "osc2On", 1.0f }, { "osc2Table", 4.0f }, { "osc2Pitch", 7.0f }, { "osc4On", 1.0f }, { "osc4Table", 2.0f }, { "osc4Warp", 5.0f },
                                    { "osc4FmFrom", 6.0f }, { "osc4WarpAmount", 40.0f }, { "osc6Table", 4.0f }, { "osc9On", 1.0f }, { "osc9Unison", 4.0f },
                                    { "osc9UnisonDetune", 30.0f }, { "mod1Source", (float) WaveSynth::lfo1 },
                                    { "mod1Destination", (float) (WaveSynth::destinationIds().indexOf ("osc4WarpAmount") + 1) },
                                    { "mod1Amount", 35.0f }, { "lfo1Rate", 3.0f }, { "env1Attack", 200.0f }, { "env1Release", 900.0f } };
    sessions[1].back().automation = { { "osc4WarpAmount", ramp (0.1f, 0.8f) } };
    sessions[1].back().lanes = { ControllerLane { 1, Envelope { { { 0, 0.0f }, { 240000, 1.0f } } } },
                                 ControllerLane { ControllerLane::pitchBend, Envelope { { { 0, 0.5f }, { 100000, 0.5f }, { 140000, 0.8f }, { 200000, 0.5f } } } } };

    // One track: a Complex pad held as a chord, a macro automated and the wheel coming down.
    sessions[2].push_back (part ("Ozone Nave", { { 57, 0, 200000, 0.6f }, { 60, 0, 200000, 0.9f }, { 64, 0, 200000, 0.4f } }));
    sessions[2].back().automation = { { "macro3", ramp (0.0f, 1.0f) } };
    sessions[2].back().lanes = { ControllerLane { 1, Envelope { { { 0, 0.5f }, { 280000, 0.0f } } } } };

    torq::StringArray lines;

    for (size_t n = 0; n < sessions.size(); ++n)
    {
        const auto file = fixtures.getChildFile ("session-" + torq::String ((int) n) + ".tqsession");

        if (file.existsAsFile() == writeFixtures)
        {
            std::cout << "FAILED " << file.getFileName() << (writeFixtures ? ": a fixture is there already; it is never written afresh" : ": the fixture is missing") << std::endl;
            return false;
        }

        if (writeFixtures)
        {
            fixtures.createDirectory();

            SessionState s;
            s.sampleRate = rate;
            TrackEffects effects;
            effects.prepare (rate);

            for (auto& piece : sessions[n])
            {
                torq::String error;
                auto instance = engine.pluginFormatManager.createPluginInstance (synthDescription, rate, 512, error);
                auto* synth = dynamic_cast<BuiltInEffects::BasicSynthProcessor*> (instance.get());

                if (synth == nullptr || (piece.patch.isNotEmpty() && ! synth->loadPatch (piece.patch)))
                {
                    std::cout << "FAILED session " << n << ": " << (synth == nullptr ? error : "no patch " + piece.patch) << std::endl;
                    return false;
                }

                for (auto& [id, value] : piece.settings)
                    setPlain (*synth, id, value);

                auto& t = s.addInstrumentTrack();
                const auto trackId = t.id;
                NoteClip clip;
                clip.length = 288000;
                clip.notes = piece.notes;
                clip.lanes = piece.lanes;
                SessionEdits::addNoteClip (s, trackId, clip);
                const auto slot = effects.add (trackId, std::move (instance));

                for (auto& [id, envelope] : piece.automation)
                    SessionEdits::setEnvelope (s, trackId, AutomationTarget::effect (slot, id), envelope);
            }

            if (const auto error = SessionFile::save (s, file, [&effects] (torq::uint32 id) { return effects.createXml (id); }); error.isNotEmpty())
            {
                std::cout << "FAILED session " << n << ": " << error << std::endl;
                return false;
            }
        }

        const auto loaded = SessionFile::load (file, engine.formatManager);
        std::map<torq::uint32, std::unique_ptr<torq::XmlElement>> xml;

        for (auto& [id, chain] : loaded.effects)
            if (chain != nullptr)
                xml[id] = std::make_unique<torq::XmlElement> (*chain);

        TrackEffects chains;
        const auto errors = OfflineRender::loadTrackEffects (xml, engine.pluginFormatManager, rate, chains);
        const auto out = play (loaded.state, 0, 288000, 512, &chains);
        torq::uint64 hash = 1469598103934665603ull;

        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                torq::uint32 bits;
                const auto sample = out.getSample (ch, i);
                std::memcpy (&bits, &sample, sizeof (bits));
                hash = (hash ^ bits) * 1099511628211ull;
            }

        lines.add (file.getFileName() + "|" + torq::String ((int) loaded.state.tracks.size()) + " tracks|" + (loaded.error + errors).trim()
                   + "|rms " + torq::String (rms (out, 0, out.getNumSamples()), 5) + "|" + torq::String::toHexString ((torq::int64) hash));
    }

    folder.getChildFile ("hashes.txt").replaceWithText (lines.joinIntoString ("\n") + "\n");
    std::cout << lines.joinIntoString ("\n") << std::endl;
    return true;
}

void runInstrumentTrackTests (AudioEngine& engine)
{
    testMidi();
    testEdits();
    testClipEdits();
    testTrackKinds();
    testMergeAndStretch();
    testFile (engine.formatManager);
    testChain();
    testSynth (engine);
    testLivePlay (engine);
    testLiveThroughLock();
    testStoppedClipNotes();
    testStopEndsNotes();
    testLoopEndsHeldNotes();
    testAddInstrumentTrack (engine);
    testMusicalTimebase();
    testNoteFunctions();
    testSampler (engine);
}

void runSamplerTrackTests (AudioEngine& engine)
{
    testSampler (engine);
}
