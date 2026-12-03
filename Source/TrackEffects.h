#pragma once

#include <torq/TorqHeader.h>
#include <bitset>
#include "SessionMixer.h"

/** The plug-in effects on each session track, in order, keyed by track id.

    They live outside the session's undoable state: deleting a track keeps its chain, so undoing
    the delete brings the effects back. clear() drops them all for a new session.

    Plug-ins run at the session's rate on two channels. One with a sidechain input (a second input
    bus) is given the key the session feeds its slot there, or silence. The mixer reads each track ahead by its
    chain's latency, so tracks with and without effects stay in line.

    Each slot has an id that stays with its effect when the chain is reordered and is saved with
    it; envelopes on its parameters name it. Where a track has such envelopes, its chain runs in
    steps of automationStep frames, lined up with session time, and each parameter is set from
    its envelope at the start of each step, at the frame of the audio its effect is working on
    (earlier by the latency of the effects before it).

    A chain may start with an instrument (isInstrument): it is given the track's note clips as
    MIDI, at the session frame of the audio going through it, and the MIDI played live for the
    track this block (setLiveMidi), and what it plays is added to that audio; a reset turns every
    note off before the next block.

    Moves of the effects' parameters in their own windows are reported (onParameterTouched), so
    they can be written as automation. While a parameter is touched its envelope leaves it alone.

    On a 5.1 track each effect runs three times, on L R, on C LFE and on Ls Rs: the slot's own
    plug-in on the first pair, and two more of the same plug-in (made by makeCopy, given its state)
    on the others; on a 7.1 track four times (L R, C LFE, Lrs Rrs, Lss Rss), with three copies. The copies follow its parameters (set to the same values before each step) and
    are given its whole state again when refreshCopies is called for it, after its window closes;
    their latency is taken to be its. A pair whose copy couldn't be made plays silence. A built-in
    effect that can link channels (BuiltInEffect::processLinked: the compressor and the limiter)
    runs once on all six (or eight) instead, its gain from the loudest of them.

    Changes are made on the message thread; the mixer calls the SessionMixer::Inserts methods on
    the audio thread. A track whose chain is being changed plays silence for that block. */
class TrackEffects final : public SessionMixer::Inserts,
                           private torq::AsyncUpdater
{
public:
    /** A parameter moved in an effect's window: a gesture (a knob grabbed) beginning or ending,
        or a new value (0 to 1). */
    struct ParameterTouch
    {
        enum class Kind { begin, change, end };
        Kind kind = Kind::change;
        torq::uint32 trackId = 0, slotId = 0;
        torq::String parameterId;
        float value = 0.0f;
    };

    /** Called on the message thread for each touch, in order. Values the effects are given from
        envelopes are not reported. */
    std::function<void (const ParameterTouch&)> onParameterTouched;

    /** Called on the message thread after an effect or instrument was changed in its own window,
        so its state needs saving: a control grabbed in any plug-in; and in a built-in one, a value
        set from the message thread (a preset or a kit chosen) or its other state changed
        (BuiltInEffect::stateEdited). A saved state coming back (setStateInformation), values from
        envelopes and values set from the audio thread (MIDI controllers) are not edits. */
    std::function<void()> onEdited;

    /** Per-track counterpart to onEdited: called with each trackId whose effect or instrument
        was edited, so meters can clear stale clip indicators for that track. */
    std::function<void (torq::uint32 trackId)> onTrackEdited;

    /** While a parameter is touched, its envelope doesn't set it, so what the hand does wins. */
    void setTouched (torq::uint32 trackId, torq::uint32 slotId, const torq::String& parameterId, bool touched);

    /** Makes another instance of a plug-in, for a 5.1 or 7.1 track's copies (null if it can't). */
    std::function<std::unique_ptr<torq::AudioPluginInstance> (const torq::PluginDescription&)> makeCopy;

    /** Makes the copies for these tracks' effects (two on a 5.1 track, three on a 7.1 one, and for
        effects added to them later), and drops those of tracks no longer in the map. Returns the
        names of the effects that couldn't be copied. */
    torq::StringArray setWideChannels (const std::map<torq::uint32, int>&) override;

    /** Gives the copies of this plug-in (if it is a slot's on a 5.1 or 7.1 track) its whole state again. */
    void refreshCopies (const torq::AudioProcessor&);

    /** Sets a copy's parameters to the plug-in's (by index), where they differ. */
    static void followParameters (torq::AudioPluginInstance& original, torq::AudioPluginInstance& copy);

    /** How many copies the slot has: 2 on a 5.1 track, 3 on a 7.1 one, else 0. */
    int getNumCopies (torq::uint32 trackId, int slot) const;

    /** The largest block a plug-in is given; longer runs are split. */
    static constexpr int maxBlock = 1024;

    ~TrackEffects() override;

    /** Prepares every plug-in, and the ones added later, for this rate. */
    void prepare (double sampleRate);
    double getSampleRate() const noexcept               { return rate; }

    /** Removes every chain. */
    void clear();

    int getNumSlots (torq::uint32 trackId) const;
    torq::AudioPluginInstance* getPlugin (torq::uint32 trackId, int slot) const;
    bool isBypassed (torq::uint32 trackId, int slot) const;
    std::vector<torq::AudioPluginInstance*> getAllPlugins() const;

    /** Frames between parameter changes from envelopes. */
    static constexpr int automationStep = 64;

    /** Prepares the plug-in and adds it to the end of the track's chain (an instrument to its
        start, before any other), as slot slotId (a new id when 0). Returns the slot's id. */
    torq::uint32 add (torq::uint32 trackId, std::unique_ptr<torq::AudioPluginInstance>, torq::uint32 slotId = 0);

    /** True for an instrument: a plug-in that takes MIDI and describes itself as one. In a chain
        it is played by the track's note clips (its MIDI the notes at the session frame of the
        audio it is working on), its output added to the track's audio there, and on a 5.1 or 7.1
        track it plays into L and R alone, with no copies. It stays first in the chain: move()
        leaves it there. */
    static bool isInstrument (const torq::AudioPluginInstance&);
    /** True for a MIDI effect (arpeggiator, chord trigger, scale lock, note echo) that transforms
        MIDI before an instrument on the same track (or feeds another track via midiFromTrackId). */
    static bool isMidiFx (const torq::AudioPluginInstance&);

    /** Message thread: the tracks whose plug-ins' MIDI out another track plays (its
        midiFromTrackId). What their instruments put out each run is kept, at its session frames,
        until the track playing it takes it: in the same block when that track comes after its
        source in the mix (later in the list), otherwise at the start of its next run. */
    void setMidiSources (const std::set<torq::uint32>& trackIds);

    /** How many times a track's chain has been run silent because it was being changed. */
    torq::uint32 getLockedOutBlocks() const noexcept               { return lockedOut.load (std::memory_order_relaxed); }

    /** The lock a change to the chains holds the audio thread off with (for tests). */
    const torq::CriticalSection& getChangeLockForTests() const noexcept { return lock; }

    /** The instrument first in the track's chain, or null. */
    torq::AudioPluginInstance* getInstrument (torq::uint32 trackId) const;

    /** The id of the slot at this place in the track's chain, or 0. */
    torq::uint32 getSlotId (torq::uint32 trackId, int slot) const;

    /** The plug-in in the slot with this id on the track, or null. */
    torq::AudioPluginInstance* findSlot (torq::uint32 trackId, torq::uint32 slotId) const;

    /** A plug-in's parameters by ID: the plug-in format's own ID where it has one, otherwise the
        parameter's index. */
    static std::map<torq::String, torq::AudioProcessorParameter*> parametersById (torq::AudioPluginInstance&);

    /** Takes the plug-in out of the chain and hands it back (to be closed and deleted). */
    std::unique_ptr<torq::AudioPluginInstance> remove (torq::uint32 trackId, int slot);

    /** Prepares the new plug-in and swaps it into slot index in place (keeping exact chain order).
        Returns the replaced plug-in (or null if index was out of range and the new plug-in was appended). */
    std::unique_ptr<torq::AudioPluginInstance> replace (torq::uint32 trackId, int slot,
                                                        std::unique_ptr<torq::AudioPluginInstance>,
                                                        torq::uint32* newSlotIdOut = nullptr);

    void setBypassed (torq::uint32 trackId, int slot, bool);
    void move (torq::uint32 trackId, int from, int to);

    /** Frames by which the track's chain delays it: the sum over the plug-ins not bypassed. */
    int getChainLatency (torq::uint32 trackId) const;

    /** The track's chain as a rack-style EFFECTS element (each plug-in's description, state,
        bypass and slot id), or null when it has none. */
    std::unique_ptr<torq::XmlElement> createXml (torq::uint32 trackId) const;

    // SessionMixer::Inserts, for the audio thread
    void setLiveMidi (torq::uint32 trackId, const torq::MidiBuffer*) override;
    void setPreviewMidi (torq::uint32 trackId, const torq::MidiBuffer*) override;
    void setClipNotes (bool play) override   { clipNotes = play; }
    void setPatternSource (const SessionState* s, torq::uint32 patId) override { patternState = s; soloPatternId = patId; }
    void setTiming (const Metronome::TempoMap& map, bool playing) override;
    void setLoopInfo (torq::int64 from, torq::int64 to) override { loopStartFrame = from; loopEndFrame = to; }
    void endNotes() override                 { ++notesEnded; }
    /** Audio thread: never waits for the lock. While the chains are being changed or read, true
        (the track is silent for that block then, so its pan law doesn't matter). */
    bool hasInstrument (torq::uint32 trackId) override;
    bool isActive (torq::uint32 trackId) override;
    int getLatency (torq::uint32 trackId) override;
    void reset (torq::uint32 trackId) override;

    /** Audio thread: the track's instruments get an off for every note they were given and
        not yet ended, at the start of their next block, before that block's notes (unlike
        endNotes(), which starts none in it), and nothing else: releases ring on. Never waits
        for the lock. */
    void endHeldNotes (torq::uint32 trackId) override;
    int getLatencyBefore (torq::uint32 trackId, torq::uint32 slotId) override;
    void process (const SessionTrack&, torq::int64 frame, torq::AudioBuffer<float>&, int numFrames,
                  const std::vector<SessionMixer::KeyAudio>& keys) override;

    /** True when the plug-in has a sidechain input: a second input bus, turned on. */
    static bool takesSidechain (const torq::AudioPluginInstance&);

    /** True when the plug-in in this slot of the track has a sidechain input. */
    bool hasSidechain (torq::uint32 trackId, int slot) const;

private:
    /** Listens to one slot's parameters for touches. */
    struct Watcher final : public torq::AudioProcessorParameter::Listener,
                           public torq::AudioProcessorListener
    {
        Watcher (TrackEffects&, torq::AudioPluginInstance&, torq::uint32 trackId, torq::uint32 slotId,
                 const std::map<torq::String, torq::AudioProcessorParameter*>&);
        ~Watcher() override;

        void parameterValueChanged (int index, float value) override;
        void parameterGestureChanged (int index, bool starting) override;
        void audioProcessorParameterChanged (torq::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (torq::AudioProcessor*, const ChangeDetails&) override;
        void report (ParameterTouch::Kind, int index, float value);
        void edited();

        TrackEffects& owner;
        torq::AudioPluginInstance& plugin;
        const bool builtIn;
        torq::uint32 trackId, slotId;
        std::map<int, std::pair<torq::AudioProcessorParameter*, torq::String>> byIndex;
    };

    using Copies = std::array<std::unique_ptr<torq::AudioPluginInstance>, Surround::maxPlayedChannels / 2 - 1>;

    /** MIDI a track's instrument put out, waiting for the track that plays it (audio thread). */
    struct Routed
    {
        struct Event
        {
            torq::int64 frame = 0;
            int size = 0;
            torq::uint8 bytes[3] {};
        };

        std::vector<Event> events;          // room made on the message thread; never grown on the audio thread
        torq::int64 nextFrame = -1;         // where the source's last run ended
    };

    static constexpr size_t routedRoom = 4096;
    static constexpr torq::int64 routedLate = 8192;   // frames late after which kept MIDI is dropped

    struct Slot
    {
        std::unique_ptr<torq::AudioPluginInstance> plugin;
        Copies copies;                         // on a 5.1 track: for C LFE and Ls Rs (7.1: and Lss Rss)
        torq::uint32 id = 0;
        bool bypassed = false;
        bool thirdPartyEffect = false;        // non-built-in audio effect: flushed with silence on reset() if it ignores host reset
        std::atomic<bool> allOff { false };   // an instrument: every note off before its next block (after a reset)
        std::atomic<bool> heldOff { false };  // an instrument: an off for each held note only, its sound left to ring out
        int notesEnded = 0;                    // the audio thread's: the endNotes() it has acted on
        std::array<std::bitset<128>, 16> held; // the audio thread's: an instrument's notes on and not yet off, by channel
        torq::AudioBuffer<float> work;
        std::map<torq::String, torq::AudioProcessorParameter*> parameters;
        std::map<torq::String, float> modBase; // unmodulated parameter base values for track modulators
        std::unique_ptr<Watcher> watcher;      // after the plug-in, so it goes first
    };

    void handleAsyncUpdate() override;


    using Chain = std::vector<std::unique_ptr<Slot>>;

    void prepareSlot (Slot&) const;
    void prepareInstance (torq::AudioPluginInstance&) const;

    /** The plug-ins' play head: the session's tempo, time signature and place at the frame of the
        audio each is working on, and whether the session plays; 120 BPM in 4/4 before any block.
        Plain values, set on the audio thread before each plug-in runs, so a plug-in may read it
        from any thread. */
    struct SessionHead final : public torq::AudioPlayHead
    {
        torq::Optional<torq::AudioPlayHead::PositionInfo> getPosition() const override;
        void set (const Metronome::TempoMap&, torq::int64 frame, bool playing, torq::int64 loopFrom, torq::int64 loopTo) noexcept;

        std::atomic<torq::int64> frame { 0 };
        std::atomic<double> bpm { 120.0 }, beats { 0.0 }, barStart { 0.0 };
        std::atomic<double> loopStartBeats { 0.0 }, loopEndBeats { 0.0 };
        std::atomic<int> beatsPerBar { 4 };
        std::atomic<bool> playing { false }, looping { false };
    };

    mutable SessionHead head;
    std::optional<Metronome::TempoMap> timing;     // the block's, while it is mixed (audio thread)
    bool timingPlays = false;
    torq::int64 loopStartFrame = 0, loopEndFrame = 0;
    Copies copiesOf (Slot&, int count) const;
    int copiesFor (torq::uint32 trackId) const;   // under the lock
    void install (torq::uint32 trackId, Slot*, Copies);
    Chain* find (torq::uint32 trackId);
    const Chain* find (torq::uint32 trackId) const;
    int latencyOf (const Chain&) const;

    // The audio thread only tries `lock`, and plays silence for the block when it can't have it, so
    // only changes to the chains (and saving a plug-in's state) take it, holding `readers` too. The
    // message thread's other reads take `readers` alone: they can't stop a block, as the audio
    // thread doesn't change the chains.
    torq::CriticalSection lock;
    torq::CriticalSection readers;
    std::atomic<torq::uint32> lockedOut { 0 };
    std::map<torq::uint32, Chain> chains;
    double rate = 48000.0;
    torq::uint32 nextSlotId = 1;
    std::set<std::tuple<torq::uint32, torq::uint32, torq::String>> touched;   // guarded by lock
    std::map<torq::uint32, int> wide;   // 5.1 and 7.1 tracks, and their channels; guarded by lock
    std::map<torq::uint32, Routed> routes;   // by source track; guarded by lock
    std::map<torq::uint32, TrackModulators::Runtime> modRuntimes; // audio-thread envelope follower state per track

    torq::SpinLock touchesLock;
    std::vector<ParameterTouch> touches;   // waiting for the message thread
    std::vector<torq::uint32> editedTracks; // tracks with pending edits to report to onTrackEdited
    std::atomic<bool> editWaiting { false };   // an edit to tell onEdited of
    torq::MidiBuffer midi;

    // Live MIDI for one track's instrument this block (audio thread): the buffer, the track, and
    // how many of its frames the instrument has been given so far (a block mixed in runs).
    const torq::MidiBuffer* liveMidi = nullptr;
    torq::uint32 liveTrack = 0;
    int liveFrom = 0;

    // Live messages of blocks that found the chains locked (the message thread changing or
    // reading them), for `missedTrack`'s instrument (audio thread): given to it at the start of
    // its next block, so a note's off is not lost and the note left sounding.
    torq::MidiBuffer missedLive;
    torq::uint32 missedTrack = 0;

    // Sequence Library preview MIDI for one track's instrument this block (audio thread).
    const torq::MidiBuffer* previewMidi = nullptr;
    torq::uint32 previewTrack = 0;
    int previewFrom = 0;
    torq::MidiBuffer missedPreview;
    torq::uint32 missedPreviewTrack = 0;
    bool clipNotes = true;   // the audio thread's: false while the session is stopped (setClipNotes)
    int notesEnded = 0;      // the audio thread's: counts endNotes(), each instrument's slot catching up
    const SessionState* patternState = nullptr;   // audio thread's current session state for multi-channel patterns
    torq::uint32 soloPatternId = 0;               // 0 = SONG mode, non-zero = PAT mode looping that pattern
};
