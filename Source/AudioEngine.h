#pragma once

#include <torq/TorqHeader.h>
#include "Scrubber.h"
#include "AudioDocument.h"
#include "AudioFileIO.h"
#include "Recorder.h"
#include "Session.h"
#include "TrackEffects.h"
#include "MidiInput.h"
#include "MidiOut.h"

//==============================================================================
/** Reads the document's current snapshot for playback. Picks up edits on the fly. */
class DocumentSource final : public torq::PositionableAudioSource
{
public:
    explicit DocumentSource (AudioDocument& doc) : document (doc) {}

    /** Frames from this one onwards play as silence (-1 = play to the end). */
    void setStopFrame (torq::int64 frame)                     { stopFrame = frame; }

    /** Plays [start, end) over and over once it gets there (end <= start: no loop). */
    void setLoop (torq::int64 start, torq::int64 end)         { loopStart = start; loopEnd = end; }
    std::pair<torq::int64, torq::int64> getLoop() const noexcept { return { loopStart.load(), loopEnd.load() }; }

    /** Frames of silence played on past the end, so effects after the player with latency empty
        out (DocumentPlayerProcessor::setOutputLatency). */
    void setTail (torq::int64 frames)                         { tail = frames; }

    /** A file with more than two channels: -1 folds 5.1 down to the first two channels (others play
        their first two); otherwise its channels after the first two go to the buffer's channels from
        this one on, one each, up to Surround::maxPlayedChannels in all. */
    void setSeparateOutputs (int firstChannel)                { separateFirst = firstChannel; }

    /** Plays this audio in place of the document's until set to nullptr (a rendered effect
        preview: the document with part of it processed). Message thread. */
    void setStandIn (AudioDocument::Snapshot);
    bool hasStandIn() const noexcept                          { return standInSet.load(); }

    void prepareToPlay (int blockSize, double) override;
    void releaseResources() override                          {}
    void getNextAudioBlock (const torq::AudioSourceChannelInfo&) override;

    void setNextReadPosition (torq::int64 frame) override    { position = frame; }
    torq::int64 getNextReadPosition() const override         { return position; }
    torq::int64 getTotalLength() const override;
    bool isLooping() const override                           { return false; }

private:
    AudioDocument& document;
    AudioDocument::Snapshot snapshot;      // audio thread's own reference
    torq::uint32 snapshotVersion = 0;
    torq::SpinLock standInLock;
    AudioDocument::Snapshot standIn;       // guarded by the lock
    std::atomic<torq::uint32> standInVersion { 0 };
    std::atomic<bool> standInSet { false };
    torq::uint32 takenStandIn = 0;         // audio thread: the stand-in version taken
    AudioDocument::Snapshot heldStandIn;   // audio thread's own reference to it
    AudioDocument::Snapshot played;        // audio thread: what this block plays
    std::atomic<torq::int64> position { 0 }, stopFrame { -1 }, loopStart { 0 }, loopEnd { 0 }, tail { 0 };
    std::atomic<int> separateFirst { -1 };
    torq::AudioBuffer<float> wide;         // a file past stereo is read through this

    void readRun (torq::AudioBuffer<float>&, int destStart, torq::int64 start, int numFrames);
    void readWide (torq::AudioBuffer<float>&, int destStart, torq::int64 start, int numFrames);
};

//==============================================================================
/** Mixes the session for playback, through each track's effects. Picks up edits on the fly. */
class SessionSource final : public torq::PositionableAudioSource
{
public:
    static constexpr int scrubChunk = 4096;   // frames of the mix rendered at a time for scrubbing
    static constexpr int scrubWarmUp = 4096;  // frames run through the effects before a window scrubbed backwards or jumped to

    SessionSource (Session& s, SessionMixer::Inserts& i, MidiIn::PreviewLoop* preview = nullptr)
        : session (s), inserts (i), previewMidi (preview) {}

    /** Frames from this one onwards play as silence (-1 = play to the end). */
    void setStopFrame (torq::int64 frame)                     { stopFrame = frame; }

    /** Plays [start, end) over and over once it gets there (end <= start: no loop). */
    void setLoop (torq::int64 start, torq::int64 end)         { loopStart = start; loopEnd = end; }

    /** PAT / SONG mode: 0 = SONG mode (plays full arrangement + placed pattern clips);
        non-zero = PAT mode (loops only that SessionPattern through all real session instruments). */
    void setSoloPattern (torq::uint32 patternId) noexcept
    {
        if (soloPatternId.exchange (patternId) != patternId)
            patternPosition = 0;
    }
    torq::uint32 getSoloPattern() const noexcept               { return soloPatternId.load(); }
    torq::int64 getPatternPlayheadFrame() const noexcept       { return patternPosition.load(); }
    torq::int64 getPatternLengthFrames() const noexcept        { return patternLength.load(); }
    void resetPatternPlayhead() noexcept                       { patternPosition = 0; }

    /** Frames of silence played on past the end (see DocumentSource::setTail). */
    void setTail (torq::int64 frames)                         { tail = frames; }

    /** Input monitoring, on the audio thread before each block: this cycle's input, its channels
        going to the tracks the layout says (none: off). It is kept in order, so however the
        transport's resampler splits its reads, the input plays through as one stream. */
    void feedLive (const SessionMixer::Live& layout, const torq::AudioBuffer<float>& input, int numFrames);

    /** While stopped: the live input alone (the clips silent) through the session at the cursor. */
    void renderLive (const torq::AudioSourceChannelInfo&);

    /** While stopped, with no live input: the clips silent through the session at the cursor, so
        an instrument played live sounds. */
    void renderIdle (const torq::AudioSourceChannelInfo&);

    /** Marks playback continuity broken (e.g., on Stop) so the next Play always primes and resets
        all instruments, effects, and PDC buffers even if resuming at the same frame. Audio thread. */
    void invalidate() noexcept                                { nextFrame = -1; }

    /** Scrubbing the stopped session: adds the scrubber's sound of the mix to the first two channels
        of the buffer's first numFrames. The mix is the clips through their tracks' volume, pan,
        polarity, mute and solo, buses and folders, and with effects true their track and bus
        effects; a frozen track plays its frozen audio, effects and all; a surround master is
        folded down.

        With effects, the mix is rendered on from where it was last rendered while the head moves
        forward, so the effects run through it unbroken, as when playing from where the scrub
        started. Where the head goes back, or jumps more than scrubWarmUp frames ahead, the effects
        are reset and run over the scrubWarmUp frames before it first: effects whose memory is
        shorter than that (filters, short look-ahead) sound as when played, longer ones (reverb
        tails, slow release) only with what that much of the mix leaves in them. Playing after
        scrubbing starts them afresh. Audio thread. */
    void scrub (Scrubber&, double deviceRate, torq::AudioBuffer<float>&, int numFrames, bool effects = true);

    /** Plays the session to MIDI out as it mixes (each run of frames that plays), or null. */
    void setMidiOut (MidiOut::Player* p)                      { midiOut = p; }

    /** The state the audio thread mixes, brought up to date (audio thread). */
    const SessionState& currentState()                        { refreshState(); return *state; }

    /** Meters the tracks and buses into these levels as it mixes. */
    void setLevels (SessionMixer::Levels* levels)             { buffers.levels = levels; }

    /** Publishes live 3D spatial object telemetry as it mixes. */
    void setSpatialTelemetry (SpatialRenderer::Telemetry* t)  { buffers.spatialTelemetry = t; }

    /** The channel a 5.1 master's C goes to, then LFE, Ls and Rs (see SessionMixer::Buffers),
        or -1 to fold it down. */
    void setSurroundChannel (int first)                       { surroundChannel = first; }

    /** The loop set by setLoop (start, end; end <= start: none). */
    std::pair<torq::int64, torq::int64> getLoop() const noexcept { return { loopStart.load(), loopEnd.load() }; }

    /** Counts the blocks the transport has asked for (audio thread). */
    int getBlocksRead() const noexcept                         { return blocksRead; }

    void prepareToPlay (int blockSize, double) override;
    void releaseResources() override                          {}
    void getNextAudioBlock (const torq::AudioSourceChannelInfo&) override;

    void setNextReadPosition (torq::int64 frame) override    { position = frame; }
    torq::int64 getNextReadPosition() const override         { return position; }
    /** The session's length, or the stop frame when that is later (recording past the end). */
    torq::int64 getTotalLength() const override
    {
        if (const auto patId = soloPatternId.load(); patId != 0)
            if (const auto s = session.getState())
                if (const auto* pat = s->findPattern (patId))
                    return torq::jmax (pat->lengthFrames (s->tempoMap()), (torq::int64) 1) + tail.load();

        return torq::jmax (session.getState()->getLength(), stopFrame.load()) + tail.load();
    }
    bool isLooping() const override                           { return false; }

private:
    Session& session;
    SessionMixer::Inserts& inserts;
    MidiIn::PreviewLoop* previewMidi = nullptr;
    torq::MidiBuffer previewBlock;
    Session::State state;                  // audio thread's own reference
    MidiOut::Player* midiOut = nullptr;
    torq::uint32 stateVersion = 0;
    SessionMixer::Buffers buffers, scrubBuffers;
    torq::AudioBuffer<float> scrubMix;          // the mix with effects rendered for scrubbing: frames [scrubFrom, scrubTo)
    torq::int64 scrubFrom = 0, scrubTo = -1;    // scrubTo < scrubFrom: none, the effects to be primed
    const SessionState* scrubState = nullptr;   // the state it was rendered from
    torq::int64 nextFrame = -1;            // where the last block ended; anything else is a jump
    int chainEntry = -1;                   // the arrangement chain's entry playing (audio thread), or -1
    bool chainDone = false;                // played past the chain's last entry, until a jump
    std::atomic<torq::int64> position { 0 }, stopFrame { -1 }, loopStart { 0 }, loopEnd { 0 }, tail { 0 };
    std::atomic<torq::uint32> soloPatternId { 0 };
    std::atomic<torq::int64> patternPosition { 0 };
    std::atomic<torq::int64> patternLength { 0 };
    std::atomic<int> surroundChannel { -1 };

    // Input monitoring (audio thread): a FIFO of input frames, and a block taken from it.
    SessionMixer::Live live;
    int liveRead = 0, liveCount = 0, blocksRead = 0;
    torq::AudioBuffer<float> liveRing, liveBlock;

    void refreshState();
    void preparePreviewMidi (int numFrames);
    bool playChain (const torq::AudioSourceChannelInfo&);
    const SessionMixer::Live* takeLive (int numFrames, bool clips);
    void renderRun (torq::int64 start, const torq::AudioSourceChannelInfo&, int destStart, int numFrames);
};

//==============================================================================
/** Plays the document, or the multitrack session, as the source node of the processing graph. */
class MidiLearn;

class DocumentPlayerProcessor final : public torq::AudioProcessor
{
public:
    /** The live MIDI the session's instruments hear (the engine's); without one, its own, idle. */
    DocumentPlayerProcessor (AudioDocument&, Session&, SessionMixer::Inserts&, MidiIn::Live* = nullptr, MidiIn::PreviewLoop* = nullptr);
    ~DocumentPlayerProcessor() override;

    enum class Mode { document, session };

    /** Switches between playing the document and the session; stops and goes to the start. */
    void setMode (Mode);
    Mode getMode() const noexcept                 { return mode; }

    /** A document past stereo plays its channels after the first two to these player channels
        (see DocumentSource::setSeparateOutputs), and a session's 5.1 master its C, LFE, Ls and Rs;
        or -1 to fold 5.1 down. Turning it on or off stops playback. */
    void setSeparateOutputs (int firstChannel);

    /** Call after the document or session is replaced (its sample rate may have changed). */
    void resetSource();

    /** The rate the player was last set up for. */
    double getSourceRate() const noexcept         { return sourceRate; }

    /** Plays from start; stops by itself at stopFrame (-1 = the end). */
    void play (torq::int64 startFrame, torq::int64 stopFrame);

    /** Moves where the play stops by itself (-1 = the end) while it goes on: a loop that follows
        a selection moves the stop to the selection's new end, so the sound carries on past the old one. */
    void setStopFrame (torq::int64 frame)         { stopAt = frame; source.setStopFrame (frame); sessionSource.setStopFrame (frame); }

    /** Plays [start, end) of the document or session over and over once it gets there, until
        clearLoop() or the mode changes. The played frame keeps counting on through each pass, so
        frame f of pass k (from 0) is played frame f + k * (end - start). */
    void setLoop (torq::int64 start, torq::int64 end);

    /** Panic: every instrument gets an off for each note it was given, then All Notes Off and All
        Sound Off, the next time it runs (as when playback stops), so a note left sounding by an
        instrument or a plug-in is silenced. From any thread. */
    void silenceInstruments() noexcept                    { silenceAsked = true; }

    /** Plays this audio in place of the document (see DocumentSource::setStandIn); nullptr: the document. */
    void setStandIn (AudioDocument::Snapshot s)            { source.setStandIn (std::move (s)); }
    bool hasStandIn() const noexcept                       { return source.hasStandIn(); }
    void clearLoop()                                       { setLoop (0, 0); }
    void setSoloPattern (torq::uint32 patternId) noexcept  { sessionSource.setSoloPattern (patternId); }
    torq::uint32 getSoloPattern() const noexcept           { return sessionSource.getSoloPattern(); }
    torq::int64 getPatternPlayheadFrame() const noexcept   { return sessionSource.getPatternPlayheadFrame(); }
    void resetPatternPlayhead() noexcept                   { sessionSource.resetPatternPlayhead(); }
    void pause()                                  { transportEpoch.fetch_add (1, std::memory_order_release); transport.stop(); }
    bool isPlaying() const                        { return transport.isPlaying(); }
    torq::int64 getPositionFrames() const;
    void setPositionFrames (torq::int64);
    torq::int64 getStopFrame() const noexcept     { return stopAt; }

    /** Where the last play() started. */
    torq::int64 getStartFrame() const noexcept    { return startedAt; }

    /** How late the sound leaves after the player, in device frames: the latency of the effects it
        plays through (the preview and the rack), set by the engine as the graph reports it. The
        sources then play silence on that much past the end, so the effects empty out before the
        transport stops. */
    void setOutputLatency (int deviceFrames);
    int getOutputLatency() const noexcept         { return outputLatency.load(); }

    /** How long the device holds the sound before it is heard, in device frames (set by the engine
        when the device starts). Only the playhead, video sync, and MIDI capture allow for it: the tail doesn't need to. */
    void setDeviceLatency (int deviceFrames)      { deviceLatency = torq::jmax (0, deviceFrames); }
    int getDeviceLatency() const noexcept         { return deviceLatency.load(); }

    /** Plays the session to MIDI out, or null; its messages leave when the audio they go with is
        heard: after the rack's latency and the device's output latency (device frames). */
    void setMidiOut (MidiOut::Player* p)          { midiOut = p; sessionSource.setMidiOut (p); }
    void setMidiOutDelay (int deviceFrames)       { midiOutDelay = torq::jmax (0, deviceFrames); }
    int getMidiOutDelay() const noexcept          { return midiOutDelay.load(); }

    /** The document or session frame sounding now: the frames played since play() began (round the
        loop, like the played frame) less the output latency; the start itself while the effects
        are still filling. What the playhead and the transport's time show. */
    torq::int64 getHeardFrame() const;

    /** Sub-block interpolated heard position in seconds (used when frame-accurate video sync is
        enabled). Anchors to the audio thread's start-of-block timestamp and interpolates smoothly
        within the active audio buffer; pass nowMs >= 0 in tests for deterministic queries. */
    double getHeardSecondsPrecise (double nowMs = -1.0) const;

    /** The metronome: while the session plays, a click on each beat of its tempo (accented on the
        first beat of each bar) goes out on the player's second output, Click (channels 2 and 3),
        which skips the effects rack. It follows the loop. Needs the device at the session's rate. */
    void setMetronome (bool on)                   { metronome = on; }
    bool isMetronomeOn() const noexcept           { return metronome.load(); }

    /** A count-in: clicks before this session frame even with the metronome off (-1: none). */
    void setCountIn (torq::int64 endFrame)        { countInEnd = endFrame; }

    /** Auditioning a file before it is opened: plays it once from its start, as it is (at its own
        rate, converted to the device's), on the second output with the click, so it skips the
        effects rack and leaves the document or session where it was. nullptr stops it. */
    void audition (std::unique_ptr<torq::AudioFormatReader>);
    bool isAuditioning() const                    { return auditioner.isPlaying(); }

    /** Scrubbing the document, or the session (SessionSource::scrub), while it is stopped (see
        Scrubber): its sound goes out as the mix, through the effects rack. Playing, it is silent. */
    Scrubber& getScrubber() noexcept              { return scrubber; }

    /** The session's tracks' and buses' levels as they play, by their place in the session. */
    SessionMixer::Levels& getLevels() noexcept    { return levels; }

    /** Live 3D spatial object telemetry updated by the audio thread. */
    SpatialRenderer::Telemetry& getSpatialTelemetry() noexcept { return spatialTelemetry; }

    /** A track and the inputs it monitors: 1 or 2 from firstInput, numbered as the device
        callback numbers its (active) inputs. */
    struct MonitoredTrack
    {
        torq::uint32 trackId = 0;
        int firstInput = 0, numInputs = 0;
    };

    /** Input monitoring: in session mode, each of these tracks plays its inputs (given each cycle
        by setMonitorInput), joining its clips before its effects, while playing or stopped. Needs
        the device at the session's rate. Up to SessionMixer::Live::maxTracks; none: off. */
    void setMonitoredTracks (const std::vector<MonitoredTrack>&);

    /** On the audio thread, before the block of the same device cycle is processed: the device
        callback's inputs. */
    void setMonitorInput (const float* const* inputs, int numInputs, int numFrames);

    /** The document frame after the last one sent to the output while playing. The audio thread
        advances it by each block it plays, so a recorder running later in the same device cycle can
        tell which frames went out (the resampler reads a few frames ahead of the source position).
        Counts device frames, which are document frames only when the two rates match. */
    const std::atomic<torq::int64>& getPlayedFrame() const noexcept { return playedFrame; }

    //==============================================================================
    const torq::String getName() const override   { return "Document Player"; }
    void prepareToPlay (double sampleRate, int blockSize) override;
    void releaseResources() override;
    void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override;

    double getTailLengthSeconds() const override  { return 0.0; }
    bool acceptsMidi() const override             { return false; }
    bool producesMidi() const override            { return false; }
    torq::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override               { return false; }
    int getNumPrograms() override                 { return 1; }
    int getCurrentProgram() override              { return 0; }
    void setCurrentProgram (int) override         {}
    const torq::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const torq::String&) override {}
    void getStateInformation (torq::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    double modeRate() const;
    torq::int64 latencyFrames() const;   // the output latency in the source's frames
    void updateTail();

    AudioDocument& document;
    Session& session;
    SessionMixer::Inserts& inserts;
    MidiIn::Live ownLive;                  // before liveMidi, which may refer to it
    MidiIn::Live& liveMidi;
    MidiIn::PreviewLoop* previewMidi = nullptr;
    DocumentSource source { document };
    SessionSource sessionSource;
    Mode mode = Mode::document;
    torq::MidiBuffer liveBlock;            // this block's live MIDI
    bool wasPlaying = false;               // the audio thread's: the transport played the last block

public:
    /** The player's channels: the mix (0 and 1), then one for each interface output (from
        firstInterfaceChannel), then the click and auditioned file (clickChannel and the next). */
    static constexpr int firstInterfaceChannel = 2;
    static constexpr int clickChannel = firstInterfaceChannel + SessionTrack::maxDeviceOutputs;

private:
    torq::AudioTransportSource transport;
    torq::int64 stopAt = -1, startedAt = 0;
    int separateOutputs = -1;   // see setSeparateOutputs
    double sourceRate = 0.0;
    std::atomic<torq::int64> playedFrame { 0 }, playStart { 0 };   // playStart: where play() or a seek began
    std::atomic<torq::uint32> transportEpoch { 1 };
    struct ClockAnchor
    {
        torq::uint32 epoch = 0;
        torq::int64 blockStartFrame = 0;
        torq::int64 start = 0;
        int blockFrames = 0;
        double blockStartMs = 0.0;
        double devRate = 0.0;
        double srcRate = 0.0;
        bool active = false;
    };
    std::atomic<torq::uint32> clockSeq { 0 };
    ClockAnchor clockAnchor;
    std::atomic<bool> silenceAsked { false };  // silenceInstruments(): acted on at the audio thread's next block
    std::atomic<bool> loopChanged { false };   // the loop was changed while playing: the played frame is counted afresh from where the source is
    void countFromSource();
    std::atomic<int> outputLatency { 0 }, deviceLatency { 0 }, midiOutDelay { 0 };
    MidiOut::Player* midiOut = nullptr;
    torq::TimeSliceThread auditionThread { "Audition" };
    std::unique_ptr<torq::AudioFormatReaderSource> auditionSource;   // before the transport playing it
    torq::AudioTransportSource auditioner;
    torq::AudioBuffer<float> auditionBuffer;
    SessionMixer::Levels levels;
    SpatialRenderer::Telemetry spatialTelemetry;
    Scrubber scrubber;
    AudioDocument::Snapshot scrubSnapshot;     // audio thread's own reference
    torq::uint32 scrubVersion = 0;
    std::atomic<bool> metronome { false };
    std::atomic<torq::int64> countInEnd { -1 };
    Session::State clickState;                 // audio thread's own reference, for the tempo
    torq::uint32 clickVersion = 0;
    void addClicks (torq::AudioBuffer<float>&, torq::int64 firstFrame, int numFrames);

    torq::SpinLock monitoredLock;
    std::array<MonitoredTrack, SessionMixer::Live::maxTracks> monitored;   // guarded by the lock
    int numMonitored = 0;
    std::array<MonitoredTrack, SessionMixer::Live::maxTracks> monitorTracks;   // audio thread's copy
    int numMonitorTracks = 0;
    torq::AudioBuffer<float> monitorInput;     // audio thread: this cycle's input, two channels a track
    SessionMixer::Live monitorLayout;
    int monitorFrames = 0;
    int stopTailFrames = 0;       // audio thread: lets instrument & effect tails ring out cleanly after Stop
    int silentTailFrames = 0;     // audio thread: consecutive silent tail frames to auto-idle CPU
    double deviceRate = 0.0;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DocumentPlayerProcessor)
};

//==============================================================================
/** Owns the audio device, the plug-in formats and the processing graph:
    document player -> effect rack (in order) -> master meter -> a chosen stereo pair of device outputs.

    All public methods must be called on the message thread.
*/
class AudioEngine final : public torq::ChangeBroadcaster,
                          private torq::ChangeListener,
                          private torq::AudioProcessorListener,
                          private torq::MidiInputCallback
{
public:
    AudioEngine();
    ~AudioEngine() override;

    /** Opens the audio device, restoring the saved setup when there is one that names a device. */
    torq::String openDevice (const torq::XmlElement* savedState);

    /** A saved device setup, or null when it names no device, as one saved while none was open
        does: restoring that would open nothing, where no setup opens the default device. */
    static const torq::XmlElement* namingADevice (const torq::XmlElement* savedState);
    bool isDeviceOpen() const noexcept            { return deviceOpen; }

    /** Asks the audio system for the output device a saved setup names (or the default one), with
        a device object of its own and from whatever thread calls it: the calls that wait when the
        system's audio service doesn't answer, made where waiting holds nothing up, so openDevice
        afterwards doesn't wait. Returns the device's name, or "" when there is none. */
    static torq::String probeDevice (const torq::XmlElement* savedState);

    torq::AudioDeviceManager deviceManager;
    torq::AudioFormatManager formatManager;
    torq::AudioPluginFormatManager pluginFormatManager;
    torq::KnownPluginList knownPlugins;

    AudioDocument document;
    Session session;
    DocumentPlayerProcessor& getPlayer()          { return *player; }
    SpatialRenderer::Telemetry& getSpatialTelemetry() noexcept { return player->getSpatialTelemetry(); }

    /** Loads a file into the document. Returns an error message, or empty on success. */
    torq::String openFile (const torq::File& file);

    /** Takes a file already read (by openFile, or on another thread) into the document. Returns
        its error, or empty on success. */
    torq::String adoptFile (const torq::File& file, AudioFileIO::Loaded);

    /** A new, unsaved file of `frames` frames of silence takes the document's place: `channels`
        channels at `sampleRate`, to be saved at `bitDepth` (16, 24 or 32 for float). */
    void newDocument (int channels, double sampleRate, int bitDepth, torq::int64 frames);

    /** Brings another document into the editor in place of the open one, which goes into
        `other` (switching between open files). Playback pauses. */
    void swapDocument (AudioDocument& other);

    /** Plays a file once from its start without opening it (see DocumentPlayerProcessor::audition).
        Returns false, with nothing playing, when it can't be read; an empty File stops it. */
    bool auditionFile (const torq::File&);

    //==============================================================================
    /** Output routing: the rack's stereo output goes to device output channels
        firstChannel and firstChannel + 1 (absolute channel indices of the device). */
    int getOutputPair() const                     { return outputPairFirstChannel; }
    void setOutputPair (int firstChannel);

    /** The interface outputs a session's tracks and buses play out of, and a 5.1 master's C, LFE,
        Ls and Rs from surroundFrom on (when not -1). */
    static torq::BigInteger deviceOutputsOf (const SessionState&, int surroundFrom = -1);

    /** A file with more than two channels: false folds 5.1 down to the output pair (other files play
        their first two channels there); true plays the first two on the pair and the rest on the
        outputs after it, one each (5.1: C, LFE, Ls and Rs), straight from the player, past the rack. */
    void setSurroundOutputs (bool separate);
    bool getSurroundOutputs() const noexcept      { return surroundOutputs; }

    /** Connects the interface outputs that the session's tracks, or the file's channels past the
        first two, play out of, turning them on in the device. Call after switching between file
        and session. */
    void useDeviceOutputs();

    /** True when what the session plays out of this device output (from 0) is connected to it. */
    bool playsOutOf (int deviceChannel) const;

    /** True when this device output (from 0) is fed by the last of the rack's copies for its pair,
        or by the last slot when that slot links the channels itself. */
    bool playsThroughRack (int deviceChannel) const;
    torq::StringArray getDeviceOutputChannelNames() const;

    //==============================================================================
    /** Recording input: numChannels (1 or 2) device inputs from firstChannel (absolute index),
        or none when numChannels is 0. Turns those inputs on (and only those); macOS asks for
        microphone access the first time. Returns an error message, or empty on success. */
    torq::String setInput (int firstChannel, int numChannels);
    int getInputFirstChannel() const              { return inputFirstChannel; }
    int getInputNumChannels() const               { return inputNumChannels; }

    /** The input channel names of the device in use, even before any input is on. */
    torq::StringArray getDeviceInputChannelNames() const;

    Recorder& getRecorder()                       { return *recorder; }

    /** Several tracks at once: the inputs armed tracks record from. Each distinct one other than
        the recording input gets a recorder of its own, run after the player like the first, and
        its channels are turned on too. Call while not recording; does nothing when they are the
        same as before. Returns an error message, or empty on success. */
    torq::String setTrackInputs (const std::vector<TrackInput>&);

    /** The recorder for a track's input: the first one for the default input (or its channels),
        else one made by setTrackInputs; nullptr when there is none. */
    Recorder* getRecorderFor (const TrackInput&);

    /** Every recorder: the first, then one for each extra input. */
    std::vector<Recorder*> getRecorders();

    /** The peaks (left, right) of what went to the outputs since this reader's last call, after the
        effects rack (without the metronome's click), for a master meter. Each reader (the mixer's,
        the main window's) has its own, so neither takes the other's peaks. */
    enum class MasterReader { mixer, mainWindow, levels };
    std::pair<float, float> takeMasterPeaks (MasterReader = MasterReader::mixer);

    /** The newest frames of what went to the outputs (stereo, up to 16,384 frames), oldest first,
        for the analysis panels. */
    void copyRecentOutput (torq::AudioBuffer<float>& dest) const;

    /** The device's sample rate, or 0 with no device open. */
    double getOutputSampleRate() const;

    /** Input monitoring: these tracks play what comes in on their inputs (none: off). */
    void setMonitoredTracks (const std::vector<std::pair<torq::uint32, TrackInput>>&);

    /** Frames from a document frame leaving the player to the same moment arriving back at the
        recorder: device output and input latency (each including a buffer) plus the rack's latency. */
    int getRoundTripLatency() const;

    /** How long the current device holds the sound before it is heard, in its frames: OS-reported
        output latency (plus the ALSA/PipeWire correction on Linux) and any manual offset, clamped >= 0. */
    int deviceOutputDelay() const;

    /** Manual output latency adjustment in milliseconds (-500..+500 ms), added to the device's
        reported output latency for playhead, video sync, MIDI out, MIDI capture, and recording alignment. */
    void setOutputLatencyOffsetMs (double ms);
    double getOutputLatencyOffsetMs() const noexcept { return outputLatencyOffsetMs; }
    int getOutputLatencyOffsetSamples() const;

    /** The latency of the chain after the player (the preview effect and the rack), in device
        frames, as the graph reports it; the player is told it as it changes (its heard frame). */
    int getOutputLatency() const                  { return graph.getLatencySamples(); }

    //==============================================================================
    int getNumRackSlots() const                   { return (int) rack.size(); }
    torq::AudioPluginInstance* getRackPlugin (int index) const;
    bool isRackSlotBypassed (int index) const;
    void setRackSlotBypassed (int index, bool shouldBeBypassed);
    void moveRackSlot (int fromIndex, int toIndex);

    /** Called before a plug-in is removed so its editor window can be closed first. */
    std::function<void (torq::AudioProcessor*)> onPluginAboutToBeRemoved;

    /** Called with the names of effects (a 5.1 track's, or the rack's) that couldn't be opened again
        for the channels past L and R (which then play silence through them). */
    std::function<void (const torq::StringArray&)> onEffectsNotCopied;

    /** Gives the copies of this effect (a 5.1 track's, or the rack's for the channels past L and R)
        its whole state again (after its window closes). */
    void refreshEffectCopies (const torq::AudioProcessor&);

    /** The rack's copies for the channels played to their own outputs past L and R (Play Surround to
        Separate Outputs): one per slot for each further pair (two for 5.1). */
    int getNumRackCopies() const;

    /** The rack's slots that take those channels themselves, linked with L and R (the built-in
        compressor and limiter, their main bus widened); they have no copies. */
    int getNumRackSlotsLinking() const;

    using AddCallback = std::function<void (const torq::String& error)>;
    void addPlugin (const torq::PluginDescription& description, AddCallback onDone);
    void replaceRackPlugin (int index, const torq::PluginDescription& description, AddCallback onDone);

    /** Makes a plug-in instance for use outside the rack (an instrument on the bench), its buses
        enabled, calling back on the message thread with it or an error. Asynchronous, as AUv3 needs. */
    void createPlugin (const torq::PluginDescription&, double rate,
                       std::function<void (std::unique_ptr<torq::AudioPluginInstance>, const torq::String& error)>);
    void removeRackSlot (int index);
    void clearRack();

    std::unique_ptr<torq::XmlElement> createRackXml() const;

    /** Whether the rack's effects play after the player: in the editor, yes; for a session, no,
        since its master track's effects take their place. */
    void setRackInChain (bool);
    bool isRackInChain() const noexcept          { return rackInChain; }

    /** Increments on every master/file rack structural or parameter edit so meters can clear stale clips. */
    torq::uint32 getRackEdits() const noexcept   { return rackEdits.load (std::memory_order_relaxed); }

    /** Previewing an effect: the player goes through this one before the rack, until it is
        replaced or cleared (nullptr). It is prepared at the device's rate. Not saved with the rack. */
    void setPreviewEffect (std::unique_ptr<torq::AudioPluginInstance>);
    torq::AudioPluginInstance* getPreviewEffect() const;

    /** The preview effect left out (the audio plays as it is) or put back. */
    void setPreviewBypassed (bool);
    bool isPreviewBypassed() const;
    void loadRackXml (const torq::XmlElement& xml, AddCallback onDone);

    //==============================================================================
    /** Each session track's effects. Read them here; change them through the methods below. */
    const TrackEffects& getTrackEffects() const   { return trackEffects; }
    TrackEffects& getTrackEffects() noexcept      { return trackEffects; }
    torq::AudioPluginFormatManager& getPluginFormats() noexcept { return pluginFormatManager; }

    /** MIDI played live (the MIDI inputs the audio settings turn on, and the on-screen keyboard),
        heard by the instrument of the track set on it, and recorded by it. */
    MidiIn::Live& getLiveMidi() noexcept       { return liveMidi; }

    /** Live looping MIDI feed for Sequence Library preview through the selected track's instrument. */
    MidiIn::PreviewLoop& getPreviewMidi() noexcept { return previewMidi; }

    /** Turns on every MIDI input there is, unless the saved device state names any (then those). */
    void enableMidiInputs (const torq::XmlElement* savedState);

    /** Creates the plug-in at the session's rate and adds it to the end of the track's chain. */
    void addTrackPlugin (torq::uint32 trackId, const torq::PluginDescription&, AddCallback onDone);

    /** Creates the plug-in at the session's rate and replaces the effect at `slot` in place. */
    void replaceTrackPlugin (torq::uint32 trackId, int slot, const torq::PluginDescription&, AddCallback onDone);

    /** Gives the track's instrument a saved state (an instrument preset); false when it has none. */
    bool setInstrumentState (torq::uint32 trackId, const torq::MemoryBlock& state);

    /** Changes a track's instrument in place (message thread) and keeps its copies in step: false when
        the track has none or `change` didn't change it. */
    bool changeInstrument (torq::uint32 trackId, const std::function<bool (torq::AudioPluginInstance&)>& change);
    void removeTrackPlugin (torq::uint32 trackId, int slot);
    void setTrackPluginBypassed (torq::uint32 trackId, int slot, bool);
    void moveTrackPlugin (torq::uint32 trackId, int from, int to);

    /** Removes every track's effects (for a new session). */
    void clearTrackEffects();

    /** Hears the track effects' parameters moved in their windows (TrackEffects::onParameterTouched),
        and holds one off its envelope while it is touched. */
    void setTrackEffectsListener (std::function<void (const TrackEffects::ParameterTouch&)> listener) { trackEffects.onParameterTouched = std::move (listener); }
    void setTrackEffectTouched (torq::uint32 trackId, torq::uint32 slotId, const torq::String& parameterId, bool touched)
    {
        trackEffects.setTouched (trackId, slotId, parameterId, touched);
    }

    /** MIDI out: the port (a device identifier) that gets MIDI clock and transport, or empty for none. */
    void setMidiClockPort (const torq::String& identifier);
    torq::String getMidiClockPort() const         { return midiPlayer.getClockPort(); }

    /** MIDI learn: offered each message from the MIDI inputs first; what it takes doesn't reach the instruments (null: none). */
    void setMidiLearn (MidiLearn* l)              { midiLearn = l; }

    /** A MIDI input whose messages don't play the instruments (a control surface's), by identifier; empty for none. */
    void setControlSurfaceInput (const torq::String& identifier);

    /** Told the names of MIDI output ports that could not be opened (message thread). */
    std::function<void (const torq::StringArray&)> onMidiPortsFailed;

    /** Restores track effects from session file EFFECTS elements, by track id, one after another. */
    void loadTrackEffects (std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> effects, AddCallback onDone);

    /** True from a loadTrackEffects until its plug-ins are all in (or the load was given up):
        until then the tracks' chains are not yet what the session holds. */
    bool isLoadingTrackEffects() const noexcept               { return trackEffectsLoading.use_count() > 1; }

    /** The same into other track effects (a Sequencer's own), made at this rate. The loading
        stops (without calling back) when the engine goes, or when *intoAlive turns false, which
        their owner sets before they go. */
    void loadEffectsInto (TrackEffects&, double rate, std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> effects, AddCallback onDone,
                          std::shared_ptr<const bool> intoAlive = nullptr);

    /** A channel-strip preset (TrackTemplate::apply) onto a track: its settings, sends and output
        as one undo step, "Apply Channel Strip", then its effects in place of the track's chain,
        outside the undo steps as every change of effects is. Calls back once the effects are in,
        with what couldn't be loaded and the buses not found (empty when all went). False, with
        nothing done, when the preset can't apply to the track. */
    bool applyChannelStrip (torq::uint32 trackId, const torq::XmlElement& strip, AddCallback onDone);

    /** Turns on the interface outputs and inputs the hardware inserts use, on the tracks and in
        the rack (called when effects are added or loaded and when an insert's pairs change). */
    void updateInsertChannels();

private:
    using Node = torq::AudioProcessorGraph::Node;

    void changeListenerCallback (torq::ChangeBroadcaster*) override;
    void handleIncomingMidiMessage (torq::MidiInput*, const torq::MidiMessage&) override;
    void audioProcessorParameterChanged (torq::AudioProcessor*, int, float) override { rackEdits.fetch_add (1, std::memory_order_relaxed); }
    void audioProcessorChanged (torq::AudioProcessor*, const ChangeDetails&) override;
    void rebuildConnections();
    bool turnOnOutputPair();                // true when the pair was off and is now asked for
    torq::String deviceSignature() const;   // the device in use, its rate, block size and channels
    torq::String lastDeviceSignature;       // as of the last change handled
    int lastDeviceOutLatency = -1;
    int lastDeviceInLatency = -1;
    double outputLatencyOffsetMs = 0.0;
    void refreshDeviceLatency();
    std::map<torq::uint32, int> wideTracks; // the 5.1 and 7.1 tracks (and their channels) the track effects were last told of

    void updateWideTracks();
    void updateMidiOut();
    void addPluginsFromXml (std::shared_ptr<std::vector<std::unique_ptr<torq::XmlElement>>> slots,
                            size_t next, torq::StringArray errors, AddCallback onDone);
    double currentSampleRate() const;
    torq::String inputDeviceNameFor (const torq::AudioDeviceManager::AudioDeviceSetup&) const;
    int currentBlockSize() const;

    TrackEffects trackEffects;   // before the graph: the player in it uses them
    MidiIn::Live liveMidi;    // likewise
    MidiIn::PreviewLoop previewMidi;   // likewise
    MidiOut::Sender midiSender;                   // likewise
    MidiOut::Player midiPlayer { midiSender };
    torq::StringArray midiPortsUsed;              // the ports last opened
    std::atomic<MidiLearn*> midiLearn { nullptr };
    torq::SpinLock surfaceInputLock;
    torq::String surfaceInput;                     // under the lock
    std::set<torq::uint32> midiSources;           // the tracks whose plug-ins' MIDI another plays, as last told
    torq::AudioProcessorGraph graph;
    torq::AudioProcessorPlayer graphPlayer;
    DocumentPlayerProcessor* player = nullptr;
    Node::Ptr playerNode, outputNode, meterNode, previewNode;
    class MasterMeter;
    std::vector<Node::Ptr> rack;
    std::atomic<torq::uint32> rackEdits { 0 };
    bool rackInChain = true;
    std::vector<std::vector<Node::Ptr>> rackCopies;   // for each pair of channels past L and R, a RackCopy per slot (null: couldn't be made), or the slot itself where it links them

    /** Channels played to their own outputs past L and R, through rackCopies: 0 unless separate. */
    int extraChannels() const;
    void updateRackCopies();
    int outputPairFirstChannel = 0;
    torq::BigInteger usedDeviceOutputs;   // the interface outputs the session's tracks, or the file's extra channels, play out of
    bool surroundOutputs = false;
    int inputFirstChannel = 0, inputNumChannels = 0;
    std::unique_ptr<Recorder> recorder;
    std::vector<std::pair<TrackInput, std::unique_ptr<Recorder>>> extraRecorders;
    std::vector<TrackInput> requestedInputs;   // the last setTrackInputs, and the recording input then
    TrackInput requestedMain;
    torq::BigInteger appliedInputs;            // the device's inputs on after they were last set
    bool trackInputsCurrent = false;
    bool deviceOpen = false;
    torq::String applyInputChannels();
    class MonitorTap;
    std::unique_ptr<MonitorTap> monitorTap;
    std::unique_ptr<torq::AudioIODeviceCallback> insertCycle;   // the graph player inside the hardware inserts' cycle
    torq::BigInteger insertOutputs, insertInputs;              // the pairs the hardware inserts use, as last turned on
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    std::shared_ptr<int> trackEffectsLoading = std::make_shared<int> (0);   // shared with each load under way

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
