#include "SequenceMidi.h"
#include "NoteTools.h"

namespace SequenceMidi
{
namespace
{
    using SequenceFile::ticksPerBeat;

    /** Sharps (above 0) or flats (below) of a major or minor key's signature; nothing for other modes. */
    std::optional<std::pair<int, bool>> signatureOf (const torq::String& key)
    {
        const auto scale = NoteTools::parseKey (key);

        if (! scale.has_value() || (scale->mode != "major" && scale->mode != "minor"))
            return std::nullopt;

        const auto minor = scale->mode == "minor";
        const auto major = (scale->root + (minor ? 3 : 0)) % 12;   // a minor key's relative major
        auto sharps = (major * 7) % 12;                             // steps round the circle of fifths

        if (sharps > 6)
            sharps -= 12;

        return std::pair<int, bool> { sharps, minor };
    }

    torq::String keyOfSignature (int sharps, bool minor)
    {
        const auto major = ((sharps * 7) % 12 + 12) % 12;
        auto scale = NoteTools::parseKey (minor ? "C minor" : "C major");
        scale->root = minor ? (major + 9) % 12 : major;
        return scale->name();
    }

    /** The passes of a sequence's notes: calls `each` with every pass's start, in ticks from the
        sequence's start, while it is before the end. */
    void forEachPass (const SequenceFile::Sequence& q, const std::function<void (torq::int64 shift)>& each)
    {
        const auto period = q.loopLength > 0 ? q.loopLength : q.offset + q.length;

        if (q.length <= 0 || period <= 0)
            return;

        for (torq::int64 pass = 0; pass * period - q.offset < q.length; ++pass)
            each (pass * period - q.offset);
    }

    torq::int64 periodOf (const SequenceFile::Sequence& q)
    {
        return q.loopLength > 0 ? q.loopLength : q.offset + q.length;
    }
}

std::vector<SequenceFile::Note> playedNotes (const SequenceFile::Sequence& q)
{
    std::vector<SequenceFile::Note> out;
    const auto period = periodOf (q);

    forEachPass (q, [&] (torq::int64 shift)
    {
        for (auto& n : q.notes)
        {
            const auto start = n.start + shift;

            if (n.start >= period || start < 0 || start >= q.length)
                continue;

            auto played = n;
            played.start = start;
            played.length = torq::jmin (start + n.length, q.length) - start;
            out.push_back (played);
        }
    });

    std::stable_sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; });
    return out;
}

torq::MidiFile toMidiFile (const std::vector<SequenceFile::Sequence>& sequences)
{
    torq::MidiFile file;
    file.setTicksPerQuarterNote (ticksPerBeat);
    torq::int64 end = 0;

    for (auto& q : sequences)
        end = torq::jmax (end, q.length);

    torq::MidiMessageSequence conductor;

    if (! sequences.empty())
    {
        const auto& first = sequences.front();
        conductor.addEvent (torq::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / torq::jlimit (20.0, 400.0, first.writtenTempo))), 0.0);
        conductor.addEvent (torq::MidiMessage::timeSignatureMetaEvent (first.beatsPerBar, 4), 0.0);

        if (const auto signature = signatureOf (first.key))
            conductor.addEvent (torq::MidiMessage::keySignatureMetaEvent (signature->first, signature->second), 0.0);
    }

    conductor.addEvent (torq::MidiMessage::endOfTrack(), (double) end);
    file.addTrack (conductor);

    for (auto& q : sequences)
    {
        // Each tick's note-offs before its note-ons, so a note taking over from another of the
        // same pitch is read back as two notes.
        struct Event
        {
            torq::int64 tick;
            int order;   // 0 a controller, 1 a note-off, 2 a note-on
            torq::MidiMessage message;
        };

        std::vector<Event> events;

        for (auto& n : playedNotes (q))
        {
            const auto velocity = (torq::uint8) torq::jlimit (1, 127, (int) std::lround (n.velocity * 127.0f));
            events.push_back ({ n.start, 2, torq::MidiMessage::noteOn (q.channel, n.pitch, velocity) });
            events.push_back ({ n.start + n.length, 1, torq::MidiMessage::noteOff (q.channel, n.pitch) });
        }

        const auto period = periodOf (q);

        for (auto& lane : q.lanes)
            forEachPass (q, [&] (torq::int64 shift)
            {
                for (auto& p : lane.points)
                    if (const auto tick = p.tick + shift; p.tick < period && tick >= 0 && tick < q.length)
                        events.push_back ({ tick, 0, NoteClip::laneMessage (lane.controller, p.value, q.channel) });
            });

        std::stable_sort (events.begin(), events.end(), [] (auto& a, auto& b) { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });

        torq::MidiMessageSequence track;
        track.addEvent (torq::MidiMessage::textMetaEvent (3, q.name), 0.0);

        for (auto& e : events)
            track.addEvent (e.message, (double) e.tick);

        track.addEvent (torq::MidiMessage::endOfTrack(), (double) q.length);
        file.addTrack (track);
    }

    return file;
}

torq::String exportFile (const std::vector<SequenceFile::Sequence>& sequences, const torq::File& target)
{
    if (sequences.empty())
        return "There is nothing to export.";

    const auto midi = toMidiFile (sequences);
    torq::TemporaryFile temp (target);

    {
        torq::FileOutputStream out (temp.getFile());

        if (! out.openedOk() || ! midi.writeTo (out, 1))
            return "Couldn't write " + target.getFullPathName() + ".";
    }

    if (! temp.overwriteTargetFileWithTemporary())
        return "Couldn't write " + target.getFullPathName() + ".";

    return {};
}

namespace
{
    struct MidiTrackEvent
    {
        torq::int64 tick = 0;
        int order = 0; // 0 controller, 1 note-off, 2 note-on
        torq::MidiMessage message;
    };

    torq::String writeMidiAtomically (const torq::MidiFile& midi, const torq::File& target)
    {
        torq::TemporaryFile temp (target);
        {
            torq::FileOutputStream out (temp.getFile());
            if (! out.openedOk() || ! midi.writeTo (out, 1))
                return "Couldn't write " + target.getFullPathName() + ".";
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return "Couldn't write " + target.getFullPathName() + ".";
        return {};
    }

    void appendClipContentToEvents (const Metronome::TempoMap& map,
                                    torq::int64 clipPos,
                                    torq::int64 clipOffset,
                                    torq::int64 clipLength,
                                    torq::int64 clipLoopLength,
                                    int channel,
                                    const std::vector<ClipNote>& notes,
                                    const std::vector<ControllerLane>& lanes,
                                    std::vector<MidiTrackEvent>& events,
                                    torq::int64& maxTick)
    {
        if (clipLength <= 0)
            return;

        const auto period = clipLoopLength > 0 ? clipLoopLength : torq::jmax ((torq::int64) 1, clipOffset + clipLength);
        const auto visibleEnd = clipOffset + clipLength;
        const int ch = torq::jlimit (1, 16, channel);

        auto frameToTick = [&] (torq::int64 sessionFrame) -> torq::int64
        {
            return torq::jmax ((torq::int64) 0, (torq::int64) std::llround (map.beatPosition (torq::jmax ((torq::int64) 0, sessionFrame)) * (double) ticksPerBeat));
        };

        for (torq::int64 passStart = (clipOffset / period) * period; passStart < visibleEnd; passStart += period)
        {
            for (const auto& n : notes)
            {
                const auto absStart = passStart + n.start;
                if (absStart < clipOffset || absStart >= visibleEnd)
                    continue;
                const auto absEnd = torq::jmin (absStart + torq::jmax ((torq::int64) 1, n.length), visibleEnd);
                const auto startTick = frameToTick (clipPos + (absStart - clipOffset));
                const auto endTick = torq::jmax (startTick + 1, frameToTick (clipPos + (absEnd - clipOffset)));
                const auto vel = (torq::uint8) torq::jlimit (1, 127, (int) std::lround (n.velocity * 127.0f));
                events.push_back ({ startTick, 2, torq::MidiMessage::noteOn (ch, torq::jlimit (0, 127, n.pitch), vel) });
                events.push_back ({ endTick, 1, torq::MidiMessage::noteOff (ch, torq::jlimit (0, 127, n.pitch)) });
                maxTick = torq::jmax (maxTick, endTick);
            }

            for (const auto& lane : lanes)
            {
                for (const auto& pt : lane.envelope.points)
                {
                    const auto absFrame = passStart + pt.frame;
                    if (absFrame < clipOffset || absFrame >= visibleEnd)
                        continue;
                    const auto t = frameToTick (clipPos + (absFrame - clipOffset));
                    events.push_back ({ t, 0, NoteClip::laneMessage (lane.controller, pt.value, ch) });
                    maxTick = torq::jmax (maxTick, t);
                }
            }

            if (clipLoopLength <= 0)
                break;
        }
    }
}

torq::MidiFile sessionToMidiFile (const SessionState& s)
{
    torq::MidiFile file;
    file.setTicksPerQuarterNote (ticksPerBeat);
    const auto map = s.tempoMap();

    // Collect per-instrument-track events (both standalone clips and placed pattern clips).
    struct TrackOut
    {
        torq::String name;
        std::vector<MidiTrackEvent> events;
        torq::int64 endTick = 0;
    };

    std::vector<TrackOut> exportedTracks;
    torq::int64 sessionMaxTick = 0;

    for (const auto& tr : s.tracks)
    {
        if (! tr.takesNoteClips() || tr.mute)
            continue;

        TrackOut out;
        out.name = tr.name.isNotEmpty() ? tr.name : torq::String ("Track");

        // 1. Standalone note clips on this instrument track
        for (const auto& nc : tr.noteClips)
        {
            if (nc.muted || nc.isPattern())
                continue;
            appendClipContentToEvents (map, nc.position, nc.offset, nc.length, nc.loopLength,
                                       nc.channel, nc.notes, nc.lanes, out.events, out.endTick);
        }

        // 2. Placed linked pattern clips targeting this instrument track
        for (const auto& patTr : s.tracks)
        {
            if (patTr.mute)
                continue;
            for (const auto& pc : patTr.noteClips)
            {
                if (pc.muted || ! pc.isPattern())
                    continue;
                const auto* pat = s.findPattern (pc.patternId);
                if (pat == nullptr)
                    continue;
                const auto* ch = pat->findChannel (tr.id);
                if (ch == nullptr || ch->muted || (ch->notes.empty() && ch->lanes.empty()))
                    continue;

                const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (map));
                const auto loopLen = pc.loopLength > 0 ? pc.loopLength : patLen;
                appendClipContentToEvents (map, pc.position, pc.offset, pc.length, loopLen,
                                           ch->channel, ch->notes, ch->lanes, out.events, out.endTick);
            }
        }

        if (! out.events.empty())
        {
            sessionMaxTick = torq::jmax (sessionMaxTick, out.endTick);
            exportedTracks.push_back (std::move (out));
        }
    }

    // Track 0: Conductor (initial tempo, time sig, tempo changes, markers)
    torq::MidiMessageSequence conductor;
    conductor.addEvent (torq::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / torq::jlimit (20.0, 400.0, s.tempo))), 0.0);
    conductor.addEvent (torq::MidiMessage::timeSignatureMetaEvent (torq::jlimit (1, 32, s.beatsPerBar), 4), 0.0);

    for (const auto& tc : s.tempoChanges)
    {
        const double tick = (double) (map.barStartBeat (tc.bar) * ticksPerBeat);
        conductor.addEvent (torq::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / torq::jlimit (20.0, 400.0, tc.tempo))), tick);
        conductor.addEvent (torq::MidiMessage::timeSignatureMetaEvent (torq::jlimit (1, 32, tc.beatsPerBar), 4), tick);
        sessionMaxTick = torq::jmax (sessionMaxTick, (torq::int64) std::llround (tick));
    }

    for (const auto& m : s.markers)
    {
        if (m.name.isEmpty())
            continue;
        const double tick = std::max (0.0, map.beatPosition (m.start) * (double) ticksPerBeat);
        conductor.addEvent (torq::MidiMessage::textMetaEvent (6, m.name), tick);
        sessionMaxTick = torq::jmax (sessionMaxTick, (torq::int64) std::llround (tick));
    }

    conductor.addEvent (torq::MidiMessage::endOfTrack(), (double) sessionMaxTick);
    file.addTrack (conductor);

    for (auto& tr : exportedTracks)
    {
        std::stable_sort (tr.events.begin(), tr.events.end(), [] (const MidiTrackEvent& a, const MidiTrackEvent& b)
        {
            return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
        });

        torq::MidiMessageSequence seq;
        seq.addEvent (torq::MidiMessage::textMetaEvent (3, tr.name), 0.0);
        for (const auto& e : tr.events)
            seq.addEvent (e.message, (double) e.tick);
        seq.addEvent (torq::MidiMessage::endOfTrack(), (double) tr.endTick);
        file.addTrack (seq);
    }

    return file;
}

torq::String exportSession (const SessionState& s, const torq::File& target)
{
    const auto midi = sessionToMidiFile (s);
    if (midi.getNumTracks() <= 1)
        return "This session has no unmuted MIDI notes or controller lanes to export.";
    return writeMidiAtomically (midi, target);
}

torq::MidiFile patternToMidiFile (const SessionState& s, torq::uint32 patternId)
{
    torq::MidiFile file;
    file.setTicksPerQuarterNote (ticksPerBeat);
    const auto* pat = s.findPattern (patternId);
    if (pat == nullptr)
        return file;

    const auto map = s.tempoMap();
    const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (map));
    const auto patEndTick = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (map.beatPosition (patLen) * (double) ticksPerBeat));

    torq::MidiMessageSequence conductor;
    if (pat->name.isNotEmpty())
        conductor.addEvent (torq::MidiMessage::textMetaEvent (3, pat->name), 0.0);
    conductor.addEvent (torq::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / torq::jlimit (20.0, 400.0, s.tempo))), 0.0);
    conductor.addEvent (torq::MidiMessage::timeSignatureMetaEvent (torq::jlimit (1, 32, s.beatsPerBar), 4), 0.0);
    conductor.addEvent (torq::MidiMessage::endOfTrack(), (double) patEndTick);
    file.addTrack (conductor);

    for (const auto& ch : pat->channels)
    {
        if (ch.muted || (ch.notes.empty() && ch.lanes.empty()))
            continue;

        std::vector<MidiTrackEvent> events;
        torq::int64 maxTick = patEndTick;
        appendClipContentToEvents (map, 0, 0, patLen, 0, ch.channel, ch.notes, ch.lanes, events, maxTick);
        if (events.empty())
            continue;

        std::stable_sort (events.begin(), events.end(), [] (const MidiTrackEvent& a, const MidiTrackEvent& b)
        {
            return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
        });

        const auto* tr = s.findTrack (ch.trackId);
        const torq::String name = tr != nullptr && tr->name.isNotEmpty() ? tr->name : pat->name;

        torq::MidiMessageSequence seq;
        seq.addEvent (torq::MidiMessage::textMetaEvent (3, name), 0.0);
        for (const auto& e : events)
            seq.addEvent (e.message, (double) e.tick);
        seq.addEvent (torq::MidiMessage::endOfTrack(), (double) maxTick);
        file.addTrack (seq);
    }

    return file;
}

torq::String exportPattern (const SessionState& s, torq::uint32 patternId, const torq::File& target)
{
    const auto midi = patternToMidiFile (s, patternId);
    if (midi.getNumTracks() <= 1)
        return "This pattern has no unmuted notes or controller lanes to export.";
    return writeMidiAtomically (midi, target);
}

Imported read (const torq::MidiFile& original, const torq::String& fileName)
{
    Imported out;
    auto midi = original;
    const auto format = midi.getTimeFormat();

    // The first tempo, time signature and key anywhere in the file.
    double tempo = 120.0;
    int beatsPerBar = 4;
    torq::String key;
    bool hasTempo = false, hasSignature = false, hasKey = false;

    for (int t = 0; t < midi.getNumTracks(); ++t)
        for (auto* event : *midi.getTrack (t))
        {
            const auto& m = event->message;

            if (m.isTempoMetaEvent() && ! hasTempo && m.getTempoSecondsPerQuarterNote() > 0.0)
            {
                tempo = torq::jlimit (20.0, 400.0, 60.0 / m.getTempoSecondsPerQuarterNote());
                hasTempo = true;
            }
            else if (m.isTimeSignatureMetaEvent() && ! hasSignature)
            {
                int numerator = 4, denominator = 4;
                m.getTimeSignatureInfo (numerator, denominator);
                beatsPerBar = torq::jlimit (1, 32, denominator > 0 ? (int) std::lround (numerator * 4.0 / denominator) : 4);
                hasSignature = true;
            }
            else if (m.isKeySignatureMetaEvent() && ! hasKey)
            {
                key = keyOfSignature (m.getKeySignatureNumberOfSharpsOrFlats(), ! m.isKeySignatureMajorKey());
                hasKey = true;
            }
        }

    // Ticks a beat, or for a file timed in SMPTE frames, through seconds at its first tempo.
    if (format <= 0)
        midi.convertTimestampTicksToSeconds();

    const auto tickOf = [format, tempo] (double stamp)
    {
        return format > 0 ? (torq::int64) std::llround (stamp * ticksPerBeat / format)
                          : (torq::int64) std::llround (stamp * tempo / 60.0 * ticksPerBeat);
    };

    int withNotes = 0;

    for (int t = 0; t < midi.getNumTracks(); ++t)
        for (auto* event : *midi.getTrack (t))
            if (event->message.isNoteOn())
            {
                ++withNotes;
                break;
            }

    int number = 0;

    for (int t = 0; t < midi.getNumTracks(); ++t)
    {
        auto track = *midi.getTrack (t);
        track.updateMatchedPairs();
        SequenceFile::Sequence q;
        q.writtenTempo = tempo;
        q.beatsPerBar = beatsPerBar;
        q.key = key;
        torq::String trackName;
        torq::int64 last = 0;
        int channel = 0;
        std::map<int, SequenceFile::Lane> lanes;

        for (auto* event : track)
        {
            const auto& m = event->message;
            const auto tick = torq::jmax ((torq::int64) 0, tickOf (m.getTimeStamp()));

            if (m.isTrackNameEvent() && trackName.isEmpty())
                trackName = torq::String (m.getTextFromTextMetaEvent()).trim();

            if (m.isController() || m.isPitchWheel())
            {
                const auto controller = m.isPitchWheel() ? ControllerLane::pitchBend : m.getControllerNumber();
                auto& lane = lanes[controller];
                lane.controller = controller;
                lane.points.push_back ({ tick, m.isPitchWheel() ? (float) m.getPitchWheelValue() / 16383.0f : (float) m.getControllerValue() / 127.0f });
                last = torq::jmax (last, tick);
            }

            if (! m.isNoteOn() || event->noteOffObject == nullptr)
                continue;

            const auto off = torq::jmax (tick + 1, tickOf (event->noteOffObject->message.getTimeStamp()));
            q.notes.push_back ({ m.getNoteNumber(), tick, off - tick, m.getFloatVelocity() });
            last = torq::jmax (last, off);

            if (channel == 0)
                channel = m.getChannel();
        }

        if (q.notes.empty())
            continue;

        ++number;
        const auto base = torq::File::createLegalFileName (fileName).upToLastOccurrenceOf (".", false, false);
        q.name = trackName.isNotEmpty() ? trackName : withNotes > 1 ? base + " " + torq::String (number) : base;
        q.channel = torq::jlimit (1, 16, channel);

        const auto bar = (torq::int64) ticksPerBeat * beatsPerBar;
        q.length = torq::jmax ((torq::int64) 1, (last + bar - 1) / bar) * bar;

        for (auto& [controller, lane] : lanes)
            q.lanes.push_back (std::move (lane));

        std::stable_sort (q.notes.begin(), q.notes.end(), [] (auto& a, auto& b) { return a.start < b.start; });
        out.sequences.push_back (std::move (q));
    }

    if (out.sequences.empty())
        out.error = "no notes in it.";

    return out;
}

Imported importFile (const torq::File& file)
{
    torq::FileInputStream in (file);
    torq::MidiFile midi;

    if (! in.openedOk())
        return { {}, "Could not read " + file.getFileName() + "." };

    if (! midi.readFrom (in, true))
        return { {}, file.getFileName() + " is not a Standard MIDI File." };

    auto imported = read (midi, file.getFileName());

    if (imported.error.isNotEmpty())
        imported.error = file.getFileName() + ": " + imported.error;

    return imported;
}
}
