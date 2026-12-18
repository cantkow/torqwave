#pragma once

#include <torq/TorqHeader.h>
#include "InstrumentKeys.h"
#include <bitset>
#include "Session.h"

/** MIDI coming in live (from the MIDI inputs the audio settings turn on, the on-screen keyboard,
    and the piano roll's keys and notes), played by the instrument of the track being worked on and
    recorded into a note clip; and Standard MIDI Files read into note clips. */
namespace MidiIn
{
    /** A note played live, in session frames: on, and off (or the capture's end). */
    struct CapturedNote
    {
        int pitch = 60;
        torq::int64 on = 0, off = 0;
        float velocity = 0.8f;
    };

    /** A controller moved live, in session frames: a CC (0 to 127) or the pitch bend
        (ControllerLane::pitchBend), its value from 0 to 1. */
    struct CapturedController
    {
        int controller = 1;
        torq::int64 frame = 0;
        float value = 0.0f;
    };

    /** What a capture kept: the notes and the controller moves. */
    struct Capture
    {
        std::vector<CapturedNote> notes;
        std::vector<CapturedController> controllers;
    };

    /** The live messages: given from any thread with their time (a device callback, the keyboard
        on the message thread), taken block by block on the audio thread in time order, each at
        the frame its time falls in. A capture keeps the note-ons and -offs of the blocks taken
        while it is on, at their session frames, for a clip. */
    class Live
    {
    public:
        Live();

        /** The device sample rate the blocks are at. Call before any block (the audio device opening). */
        void prepare (double sampleRate);

        /** A message from a device (timestamped by it) or the keyboard (now). */
        void addMessage (const torq::MidiMessage&);

        /** How many notes have come in, and the last one's pitch (-1 before any): for learning a note. */
        torq::uint32 getNotesIn() const noexcept              { return notesIn.load (std::memory_order_relaxed); }
        int getLastNoteIn() const noexcept                    { return lastNoteIn.load (std::memory_order_relaxed); }

        /** The track whose instrument plays the messages (0: none). The blocks taken go on to it
            once no note is held, so a note's off reaches the instrument its on did. */
        void setTrack (torq::uint32 trackId) noexcept        { track = trackId; }
        torq::uint32 getTrack() const noexcept                { return track; }

        /** The track the last block taken was for: the one set, or while a note was held the one before. */
        torq::uint32 getPlayingTrack() const noexcept         { return playing; }

        /** Audio thread: this block's messages, at frames from 0. True when there were any. */
        bool takeBlock (torq::MidiBuffer& into, int numFrames);

        /** Audio thread: frames the instrument should keep running for after a message (a release
            ringing on), counted down by each block taken: more than 0 while something may sound. */
        torq::int64 getSoundingFrames() const noexcept        { return sounding; }

        /** Keeps the instruments running for the tail from now, as a message would: for sound an
            instrument makes on its own (its window's keys clicked) while the session is stopped. */
        void keepSounding() noexcept                          { sounding = (torq::int64) (tailSeconds * rate); }

        /** Starts keeping the notes and controller moves taken from now on; stopCapture gives
            them, notes still held ended at `endFrame`, and forgets them. A block's messages are
            kept when it is played at a session frame (captureBlock); blocks taken while stopped
            are not. */
        void startCapture();
        bool isCapturing() const noexcept                     { return capturing; }
        Capture stopCapture (torq::int64 endFrame);

        /** Audio thread, while capturing: the notes of a block taken, played from this session frame. */
        void captureBlock (const torq::MidiBuffer&, torq::int64 blockFrame);

        /** How long an instrument is kept running after the last message, in seconds. */
        static constexpr double tailSeconds = 10.0;

        /** Retrospective record: the notes and controller moves of every block taken in the last
            retroSeconds are kept, whether the session plays or not, for Capture MIDI. Audio
            thread, every block: sessionFrame is where the block plays in the session, or -1 when
            the session isn't playing (or plays at another rate than the device). */
        static constexpr double retroSeconds = 60.0;
        void rememberBlock (const torq::MidiBuffer&, int numFrames, torq::int64 sessionFrame);

        /** What was kept, and forgets it. Played while the session played: those notes, at their
            session frames. Otherwise the notes played while stopped, their frames counted at the
            device's rate from the first note (0). Notes still held end at the last message. */
        struct Recent
        {
            Capture capture;
            bool whilePlaying = false;
            double rate = 48000.0;         // the device's, for frames played while stopped
        };

        Recent takeRecent();

    private:
        torq::MidiMessageCollector collector;
        double rate = 48000.0;
        std::atomic<torq::uint32> track { 0 }, playing { 0 }, notesIn { 0 };
        std::atomic<int> lastNoteIn { -1 };
        std::bitset<128> sounded;                         // the audio thread's: pitches taken on and not yet off
        torq::int64 noteQuietFrames = 0;                  // the audio thread's: frames since the last note event
        std::atomic<bool> capturing { false };
        std::atomic<torq::int64> sounding { 0 };

        torq::SpinLock captureLock;
        std::vector<CapturedNote> captured;              // under the lock: notes ended
        std::vector<CapturedController> controllers;     // under the lock
        std::array<torq::int64, 128> held;               // under the lock: each pitch's on frame, or -1
        std::array<float, 128> heldVelocity;

        struct Remembered
        {
            torq::int64 clock = 0, sessionFrame = -1;
            torq::uint8 bytes[3] {};
        };

        static constexpr size_t rememberedSize = 16384;
        std::vector<Remembered> remembered;              // under the lock: a ring, oldest at rememberedNext once full
        size_t rememberedNext = 0, rememberedCount = 0;
        std::atomic<torq::int64> clock { 0 };            // device frames taken
    };

    /** Loops a NoteClip as live MIDI into one session track's instrument on the audio thread
        (used by Sequence Library preview on the selected instrument track). Kept separate from
        Live so auditioned sequences never record or pollute Capture MIDI. Switching tracks,
        replacing the sequence, or stopping emits note-offs for every held note on the previous
        track and keeps the session running for the release tail while stopped. */
    class PreviewLoop
    {
    public:
        void prepare (double sampleRate);

        /** Message thread: start looping `clip` on `trackId`, optionally waiting `delayFrames`
            before the first note (for bar sync while the session plays). trackId == 0 or an
            empty clip stops. */
        void start (torq::uint32 trackId, NoteClip clip, torq::int64 delayFrames = 0);

        /** Message thread: stop looping and send note-offs for any held notes. */
        void stop();

        bool isActive() const noexcept                { return active.load (std::memory_order_relaxed); }
        torq::uint32 getTrack() const noexcept        { return currentTrack.load (std::memory_order_relaxed); }

        /** Audio thread: true while playing or while a release tail is still ringing out. */
        bool isSounding() const noexcept              { return active.load (std::memory_order_relaxed) || tailFrames.load (std::memory_order_relaxed) > 0; }

        /** Audio thread: fills `into` with this block's MIDI events (sample positions [0, numFrames))
            and sets `outTrackId` to the track that should receive them (0 if none). */
        bool takeBlock (torq::MidiBuffer& into, torq::uint32& outTrackId, int numFrames);

    private:
        struct Program
        {
            torq::uint32 trackId = 0;
            std::shared_ptr<const NoteClip> clip;
            torq::int64 position = 0;                 // negative while waiting for delayFrames
            bool playing = false;
        };

        bool anyHeld() const noexcept;
        void emitAllHeldOff (torq::MidiBuffer& into, int samplePos);
        void trackHeld (const torq::MidiBuffer& buf);

        torq::SpinLock lock;
        std::atomic<double> rate { 48000.0 };
        std::atomic<bool> active { false };
        std::atomic<torq::uint32> currentTrack { 0 };
        std::atomic<torq::int64> tailFrames { 0 };

        // Shared under `lock`: message thread writes pending*, audio thread consumes and parks old clips in retired.
        bool pendingStop = false;
        bool hasPendingStart = false;
        Program pendingStart;
        std::shared_ptr<const NoteClip> retired;

        // Audio-thread only:
        Program prog;
        torq::uint32 soundingTrack = 0;
        std::array<std::bitset<128>, 16> held {};
        torq::MidiBuffer scratch;
    };

    /** A clip of a capture: at the first note's frame (or `from`, when earlier and not before
        0), as long as the last note's end or controller move, each note at its frames from there
        and each controller's moves as a lane. No notes give a clip of no notes and no length
        (nothing to add). */
    NoteClip clipOf (const Capture&, torq::int64 from);

    /** Capture MIDI's clip of what a live input kept (Live::takeRecent), named "Captured": played
        while the session played, where it was played; played while stopped, from `cursor`, its
        frames brought from the device's rate to the session's. */
    NoteClip clipOfRecent (const Live::Recent&, torq::int64 cursor, double sessionRate);

    /** A Standard MIDI File's tracks as note clips, one for each track with notes, each named by
        the track's name (or "Track n"), its notes at frames of the session rate from the file's
        start (through the file's tempo map), at position 0, as long as its last note. An error
        for a file that can't be read, or has no notes. */
    struct Imported
    {
        std::vector<NoteClip> clips;
        torq::String error;
    };

    Imported importFile (const torq::File&, double sampleRate);
    Imported importFile (torq::InputStream&, double sampleRate);

    /** The on-screen keyboard: seven octaves of keys to click, and the computer's keys as a piano
        (InstrumentKeys::Strip: the Q row or the A row, Z and X the octave, C and V the velocity),
        its messages given to the live input. While it is showing, the computer's keys play
        from any of Torqwave's windows (MainComponent hands them to `keys()`). */
    class KeyboardPanel final : public torq::Component
    {
    public:
        explicit KeyboardPanel (Live&);
        ~KeyboardPanel() override;

        void setStatus (const torq::String&);

        /** The keys' state: what the mouse and the computer's keys press, and what notes played
            into it (noteOn, noteOff) are sent on to the live input. */
        torq::MidiKeyboardState& getState() noexcept   { return strip.getState(); }

        InstrumentKeys::Strip& keys() noexcept         { return strip; }

        void resized() override;
        void paint (torq::Graphics&) override;

    private:
        InstrumentKeys::Strip strip;
        torq::Label status;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyboardPanel)
    };
}
