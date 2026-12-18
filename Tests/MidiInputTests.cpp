#include <torq/TorqHeader.h>
#include "../Source/MidiInput.h"
#include "../Source/TrackEffects.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "MidiInputTests.h"

namespace
{
    using TestUtils::check;
    using TestPlugins::ClickInstrument;

    constexpr double rate = 48000.0;

    std::vector<std::pair<int, int>> onsIn (const torq::MidiBuffer& b)
    {
        std::vector<std::pair<int, int>> out;

        for (const auto meta : b)
            if (meta.getMessage().isNoteOn())
                out.emplace_back (meta.samplePosition, meta.getMessage().getNoteNumber());

        return out;
    }

    void testLive()
    {
        MidiIn::Live live;
        live.prepare (rate);
        const auto now = torq::Time::getMillisecondCounterHiRes() * 0.001;
        live.addMessage (torq::MidiMessage::noteOn (1, 60, 0.8f).withTimeStamp (now));
        live.addMessage (torq::MidiMessage::noteOn (1, 64, 0.8f).withTimeStamp (now + 0.001));
        live.addMessage (torq::MidiMessage::noteOff (1, 60).withTimeStamp (now + 0.002));

        torq::MidiBuffer block;
        const auto any = live.takeBlock (block, 4096);
        const auto ons = onsIn (block);
        const auto sounding = live.getSoundingFrames();
        torq::MidiBuffer empty;
        const auto none = live.takeBlock (empty, 4096);
        check (any && ons.size() == 2 && ons[0].second == 60 && ons[1].second == 64 && ons[0].first <= ons[1].first && block.getNumEvents() == 3
                   && sounding == (torq::int64) (MidiIn::Live::tailSeconds * rate) && ! none && empty.isEmpty()
                   && live.getSoundingFrames() == sounding - 4096,
               "live MIDI: queued messages come out of the next block in order, then nothing, and the instrument is kept running for the tail");

        // Changing the track while a note is held waits for its off, so the off reaches the instrument the on did.
        {
            MidiIn::Live routed;
            routed.prepare (rate);
            torq::MidiBuffer b;
            routed.setTrack (1);
            routed.addMessage (torq::MidiMessage::noteOn (1, 60, 0.8f));
            routed.takeBlock (b, 512);
            const auto onTo = routed.getPlayingTrack();
            routed.setTrack (2);
            routed.takeBlock (b, 512);
            const auto heldTo = routed.getPlayingTrack();
            routed.addMessage (torq::MidiMessage::noteOff (1, 60));
            routed.takeBlock (b, 512);
            const auto offTo = routed.getPlayingTrack();
            routed.takeBlock (b, 512);
            const auto afterTo = routed.getPlayingTrack();
            check (onTo == 1 && heldTo == 1 && offTo == 1 && afterTo == 2 && routed.getTrack() == 2,
                   "live MIDI: a new track takes over once the held note is off, which still goes to the track that played it");
        }

        // Fast taps inside one 512-sample block keep distinct sample offsets, track 0 never traps
        // a latched note, prepare(0.0) clamps safely, and keepSounding() does not prevent a lost
        // note-off from expiring after tailSeconds.
        {
            MidiIn::Live fast;
            fast.prepare (0.0);
            fast.keepSounding();
            const auto safeSounding = fast.getSoundingFrames() > 0;
            fast.prepare (rate);
            const auto t0 = 123456.25;
            fast.setTrack (0);
            fast.addMessage (torq::MidiMessage::noteOn (1, 60, 0.8f).withTimeStamp (t0));
            torq::MidiBuffer b;
            fast.takeBlock (b, 512);
            fast.setTrack (3);
            fast.addMessage (torq::MidiMessage::noteOn (1, 62, 0.8f).withTimeStamp (t0 + 0.02));
            fast.addMessage (torq::MidiMessage::noteOff (1, 62).withTimeStamp (t0 + 0.024));
            fast.takeBlock (b, 512);
            const auto escapedZero = fast.getPlayingTrack() == 3;
            int onPos = -1, offPos = -1;
            for (const auto meta : b)
            {
                if (meta.getMessage().isNoteOn()) onPos = meta.samplePosition;
                if (meta.getMessage().isNoteOff()) offPos = meta.samplePosition;
            }
            const auto separated = onPos >= 0 && offPos > onPos && offPos < 512;

            // Leave a note stuck on track 3 while keepSounding() runs every block (open instrument window).
            fast.addMessage (torq::MidiMessage::noteOn (1, 67, 0.8f).withTimeStamp (t0 + 0.05));
            fast.takeBlock (b, 512);
            fast.setTrack (4);
            fast.keepSounding();
            fast.takeBlock (b, 512);
            const auto stillHeldEarly = fast.getPlayingTrack() == 3;
            const auto totalBlocks = (int) ((MidiIn::Live::tailSeconds * rate) / 4096.0) + 2;
            for (int i = 0; i < totalBlocks; ++i)
            {
                fast.keepSounding();
                fast.takeBlock (b, 4096);
            }
            fast.takeBlock (b, 512);
            const auto expiredToFour = fast.getPlayingTrack() == 4 && fast.getSoundingFrames() > 0;

            check (safeSounding && escapedZero && separated && stillHeldEarly && expiredToFour,
                   "live MIDI: prepare clamps rate, track 0 does not latch, fast taps keep separate offsets, "
                   "and keepSounding() does not stop a stale note-on from releasing the track after the tail");
        }

        // A capture keeps a block's notes at their session frames; a note still held ends at the stop.
        live.startCapture();
        torq::MidiBuffer played;
        played.addEvent (torq::MidiMessage::noteOn (1, 60, 0.5f), 3);
        played.addEvent (torq::MidiMessage::noteOff (1, 60), 100);
        played.addEvent (torq::MidiMessage::noteOn (1, 64, 1.0f), 150);
        played.addEvent (torq::MidiMessage::controllerEvent (1, 1, 64), 20);
        played.addEvent (torq::MidiMessage::pitchWheel (1, 16383), 160);
        played.addEvent (torq::MidiMessage::controllerEvent (1, 1, 127), 170);
        live.captureBlock (played, 1000);
        const auto capture = live.stopCapture (2000);
        const auto& notes = capture.notes;
        const auto clip = MidiIn::clipOf (capture, 900);
        const auto* wheel = clip.findLane (1);
        const auto* bend = clip.findLane (ControllerLane::pitchBend);
        check (notes.size() == 2 && notes[0].pitch == 60 && notes[0].on == 1003 && notes[0].off == 1100 && std::abs (notes[0].velocity - 0.5f) < 0.01f
                   && notes[1].pitch == 64 && notes[1].on == 1150 && notes[1].off == 2000 && ! live.isCapturing()
                   && clip.position == 900 && clip.length == 1100 && clip.notes.size() == 2 && clip.notes[0] == ClipNote { 60, 103, 97, notes[0].velocity }
                   && clip.notes[1].start == 250 && clip.notes[1].length == 850 && MidiIn::clipOf ({}, 5).notes.empty()
                   && capture.controllers.size() == 3 && wheel != nullptr && wheel->envelope.points.size() == 2 && wheel->envelope.points[0].frame == 120
                   && std::abs (wheel->envelope.points[0].value - 64.0f / 127.0f) < 1.0e-5f && wheel->envelope.points[1] == AutomationPoint { 270, 1.0f }
                   && bend != nullptr && bend->envelope.points.size() == 1 && bend->envelope.points[0] == AutomationPoint { 260, 1.0f },
               "live MIDI: captured notes keep their session frames (a note still held ends at the stop), and make a clip from the record start, "
               "the wheel's and the bend's moves as lanes");

        // Blocks taken while not capturing are not kept; a note-off with nothing held is nothing.
        live.captureBlock (played, 5000);
        live.startCapture();
        torq::MidiBuffer offOnly;
        offOnly.addEvent (torq::MidiMessage::noteOff (1, 72), 0);
        live.captureBlock (offOnly, 0);
        const auto nothing = live.stopCapture (100);
        check (nothing.notes.empty() && nothing.controllers.empty(), "live MIDI: nothing is kept outside a capture, nor a note-off with no note on");
    }

    void testImport()
    {
        // Two tracks: one named, with two notes; one of nothing but a name. At 120 BPM (the
        // default) a quarter note is half a second.
        torq::MidiFile file;
        file.setTicksPerQuarterNote (960);
        torq::MidiMessageSequence lead, empty;
        lead.addEvent (torq::MidiMessage::textMetaEvent (3, "Lead"), 0.0);
        lead.addEvent (torq::MidiMessage::noteOn (1, 60, 0.75f), 0.0);
        lead.addEvent (torq::MidiMessage::noteOff (1, 60), 960.0);
        lead.addEvent (torq::MidiMessage::noteOn (1, 67, 1.0f), 1920.0);
        lead.addEvent (torq::MidiMessage::noteOff (1, 67), 2400.0);
        lead.addEvent (torq::MidiMessage::endOfTrack(), 2400.0);
        empty.addEvent (torq::MidiMessage::textMetaEvent (3, "Nothing"), 0.0);
        empty.addEvent (torq::MidiMessage::endOfTrack(), 10.0);
        file.addTrack (lead);
        file.addTrack (empty);

        torq::MemoryOutputStream out;
        file.writeTo (out);
        torq::MemoryInputStream in (out.getData(), out.getDataSize(), false);
        const auto imported = MidiIn::importFile (in, rate);
        const auto* clip = imported.clips.size() == 1 ? &imported.clips[0] : nullptr;
        check (imported.error.isEmpty() && clip != nullptr && clip->name == "Lead" && clip->notes.size() == 2 && clip->length == 60000
                   && clip->notes[0].pitch == 60 && clip->notes[0].start == 0 && clip->notes[0].length == 24000
                   && clip->notes[1].pitch == 67 && clip->notes[1].start == 48000 && clip->notes[1].length == 12000
                   && std::abs (clip->notes[0].velocity - 0.75f) < 0.01f,
               "MIDI files: a file's tracks with notes become note clips named by the track, at the session rate through the tempo (a quarter note 24,000 frames at 120)");

        torq::MemoryInputStream junk ("not midi at all", 14, false);
        torq::MidiFile nothing;
        nothing.addTrack (empty);
        torq::MemoryOutputStream noNotes;
        nothing.writeTo (noNotes);
        torq::MemoryInputStream noNotesIn (noNotes.getData(), noNotes.getDataSize(), false);
        check (MidiIn::importFile (junk, rate).error.isNotEmpty() && MidiIn::importFile (noNotesIn, rate).error.isNotEmpty()
                   && MidiIn::importFile (torq::File ("/no/such/file.mid"), rate).error.isNotEmpty(),
               "MIDI files: what isn't one, one with no notes, and a missing file are refused with a reason");
    }

    void testKeyboard()
    {
        MidiIn::Live live;
        live.prepare (rate);
        MidiIn::KeyboardPanel panel (live);
        panel.setSize (600, 100);
        torq::MidiBuffer block;
        live.takeBlock (block, 1024);   // nothing yet
        const auto quiet = block.isEmpty();

        // The keyboard's state is what the mouse and keys drive: a note on it reaches the live input.
        panel.getState().noteOn (1, 60, 0.8f);
        panel.getState().noteOff (1, 60, 0.0f);
        live.takeBlock (block, 1024);
        const auto ons = onsIn (block);
        check (quiet && ons.size() == 1 && ons[0].second == 60 && block.getNumEvents() == 2,
               "keyboard: a key pressed on the on-screen keyboard reaches the live input as its note on and off");
    }

    void testChain()
    {
        // The live messages reach the instrument of the track they are for, at their frames,
        // through a block mixed in two runs; another track's instrument hears nothing.
        TrackEffects effects;
        effects.prepare (rate);
        auto click = std::make_unique<ClickInstrument> (0);
        auto* clickPtr = click.get();
        auto other = std::make_unique<ClickInstrument> (0);
        auto* otherPtr = other.get();
        effects.add (7, std::move (click));
        effects.add (8, std::move (other));

        SessionTrack track, second;
        track.id = 7;
        second.id = 8;
        torq::MidiBuffer live;
        live.addEvent (torq::MidiMessage::noteOn (1, 60, 0.9f), 10);
        live.addEvent (torq::MidiMessage::noteOn (1, 62, 0.9f), 700);
        live.addEvent (torq::MidiMessage::noteOff (1, 60), 900);
        effects.setLiveMidi (7, &live);

        torq::AudioBuffer<float> a (2, 512), b (2, 512), c (2, 512);
        a.clear(); b.clear(); c.clear();
        effects.process (track, 0, a, 512, {});
        effects.process (track, 512, b, 512, {});
        effects.process (second, 0, c, 512, {});

        check (a.getSample (0, 10) == 1.0f && b.getSample (0, 700 - 512) == 1.0f && clickPtr->notes.size() == 2 && clickPtr->offs.size() == 1
                   && clickPtr->offs[0].second == 900 && otherPtr->notes.empty() && c.getSample (0, 10) == 0.0f,
               "live MIDI: the track's instrument plays the block's messages at their frames across two runs; another track's hears nothing");

        // The next block without messages: nothing more.
        effects.setLiveMidi (7, nullptr);
        a.clear();
        effects.process (track, 1024, a, 512, {});
        check (clickPtr->notes.size() == 2 && a.getSample (0, 10) == 0.0f, "live MIDI: a block without messages plays nothing new");
    }
}

void runMidiInputTests()
{
    std::cout << "MIDI input:" << std::endl;
    testLive();
    testImport();
    testKeyboard();
    testChain();
}
