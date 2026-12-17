// Before JUCE's headers: COM, for asking Windows' audio system from a thread of our own.
#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <objbase.h>
#endif

#include "AudioEngine.h"
#include "HardwareInsert.h"
#include "TrackTemplate.h"
#include "ControlSurface.h"
#include "PreviousName.h"
#include "RackCopy.h"
#include "Surround.h"
#include "Analysis.h"

#include "BuiltInEffects.h"
#include "ClapHost.h"
#include "AudioFileIO.h"
#include "Metronome.h"
#include "SessionMixer.h"

//==============================================================================
torq::int64 DocumentSource::getTotalLength() const
{
    const auto frames = document.getSnapshot()->getNumFrames();
    const torq::SpinLock::ScopedLockType lock (standInLock);
    return (standIn != nullptr ? torq::jmax (frames, standIn->getNumFrames()) : frames) + tail.load();
}

void DocumentSource::setStandIn (AudioDocument::Snapshot s)
{
    AudioDocument::Snapshot old;   // let go of after the lock, not under it
    {
        const torq::SpinLock::ScopedLockType lock (standInLock);
        old = std::exchange (standIn, std::move (s));
        standInSet = standIn != nullptr;
        ++standInVersion;
    }
}

void DocumentSource::getNextAudioBlock (const torq::AudioSourceChannelInfo& info)
{
    // Edits swap the snapshot; take a reference to the new one only when the version changes.
    if (const auto v = document.getVersion(); snapshot == nullptr || v != snapshotVersion)
    {
        snapshot = document.getSnapshot();
        snapshotVersion = v;
    }

    // A stand-in plays in place of the document while there is one (taken when the lock is free,
    // else on a later block).
    if (const auto sv = standInVersion.load(); sv != takenStandIn)
    {
        const torq::SpinLock::ScopedTryLockType lock (standInLock);

        if (lock.isLocked())
        {
            heldStandIn = standIn;
            takenStandIn = sv;
        }
    }

    played = heldStandIn != nullptr ? heldStandIn : snapshot;

    auto& buffer = *info.buffer;
    auto start = position.load();
    const auto from = loopStart.load(), to = loopEnd.load();

    // A loop: up to its end, then back to its start, as often as the block needs.
    if (to > from && start < to)
    {
        for (int done = 0; done < info.numSamples;)
        {
            const auto n = (int) torq::jmin ((torq::int64) (info.numSamples - done), to - start);
            readRun (buffer, info.startSample + done, start, n);
            done += n;
            start += n;

            if (start >= to)
                start = from;
        }

        position = start;
    }
    else
    {
        readRun (buffer, info.startSample, start, info.numSamples);
        position = start + info.numSamples;
    }

    // Mono documents play on both sides.
    if (played->getNumChannels() == 1)
        for (int ch = 1; ch < buffer.getNumChannels(); ++ch)
            buffer.copyFrom (ch, info.startSample, buffer, 0, info.startSample, info.numSamples);
}

void DocumentSource::readRun (torq::AudioBuffer<float>& buffer, int destStart, torq::int64 start, int numFrames)
{
    const auto stop = stopFrame.load();
    auto count = numFrames;

    if (stop >= 0)
        count = (int) torq::jlimit ((torq::int64) 0, (torq::int64) numFrames, stop - start);

    if (played->getNumChannels() > 2)
        readWide (buffer, destStart, start, count);
    else
        played->read (buffer, destStart, start, count);

    if (count < numFrames)
        buffer.clear (destStart + count, numFrames - count);
}

void DocumentSource::prepareToPlay (int blockSize, double)
{
    wide.setSize (Surround::maxPlayedChannels, torq::jmax (16384, 4 * blockSize));
}

void DocumentSource::readWide (torq::AudioBuffer<float>& buffer, int destStart, torq::int64 start, int numFrames)
{
    const auto first = separateFirst.load();
    const auto channels = torq::jmin (played->getNumChannels(), Surround::maxPlayedChannels);

    for (int done = 0; done < numFrames;)
    {
        const auto at = destStart + done;
        const auto n = torq::jmin (numFrames - done, wide.getNumSamples());

        if (n <= 0)   // not prepared: silence
        {
            buffer.clear (at, numFrames - done);
            return;
        }

        buffer.clear (at, n);

        played->read (wide, 0, start + done, n);

        if (first < 0 && Surround::isMultichannelLayout (played->getNumChannels()) && buffer.getNumChannels() >= 2)
        {
            Surround::foldDown (wide.getArrayOfReadPointers(), played->getNumChannels(), buffer.getWritePointer (0, at), buffer.getWritePointer (1, at), n);
        }
        else
        {
            for (int ch = 0; ch < torq::jmin (2, buffer.getNumChannels()); ++ch)
                buffer.copyFrom (ch, at, wide, ch, 0, n);

            if (first >= 0)
                for (int ch = 2; ch < channels && first + ch - 2 < buffer.getNumChannels(); ++ch)
                    buffer.copyFrom (first + ch - 2, at, wide, ch, 0, n);
        }

        done += n;
    }
}

//==============================================================================
void SessionSource::prepareToPlay (int blockSize, double)
{
    // Room for the largest block the transport's resampler is likely to ask for, so the mixer
    // does not allocate on the audio thread.
    const auto frames = torq::jmax (8192, 4 * blockSize);
    buffers.reserve (frames);
    scrubBuffers.reserve (scrubChunk);
    // Room for the scrubber's widest window (four times normal speed, the audio at up to four
    // times the device's rate) twice over, so what is kept never has to be dropped mid-window.
    scrubMix.setSize (2, torq::jmax (scrubChunk, 4 * (int) (Scrubber::fastest * 4.0 * blockSize + 8.0)));
    scrubTo = -1;
    scrubBuffers.surroundChannel = -1;   // folded down
    scrubBuffers.interfaceChannel = -1;  // the mix alone
    liveBlock.setSize (2 * SessionMixer::Live::maxTracks, frames);
    liveRing.setSize (2 * SessionMixer::Live::maxTracks, torq::nextPowerOfTwo (2 * frames));
    liveRead = liveCount = 0;
    previewBlock.ensureSize (1024);
    nextFrame = -1;
}

void SessionSource::preparePreviewMidi (int numFrames)
{
    if (previewMidi == nullptr)
    {
        inserts.setPreviewMidi (0, nullptr);
        return;
    }

    torq::uint32 trackId = 0;

    if (previewMidi->takeBlock (previewBlock, trackId, numFrames) && trackId != 0)
        inserts.setPreviewMidi (trackId, &previewBlock);
    else
        inserts.setPreviewMidi (0, nullptr);
}

void SessionSource::refreshState()
{
    buffers.surroundChannel = surroundChannel.load();

    if (const auto v = session.getVersion(); state == nullptr || v != stateVersion)
    {
        state = session.getState();
        stateVersion = v;
    }
}

void SessionSource::feedLive (const SessionMixer::Live& layout, const torq::AudioBuffer<float>& input, int numFrames)
{
    const auto size = liveRing.getNumSamples();

    if (layout.count == 0 || numFrames <= 0 || numFrames > size / 2)
    {
        live.count = 0;
        liveRead = liveCount = 0;
        return;
    }

    live.inputs = layout.inputs;
    live.count = layout.count;
    const auto channels = torq::jmin (input.getNumChannels(), liveRing.getNumChannels());
    const auto mask = size - 1;

    for (int ch = 0; ch < channels; ++ch)
    {
        const auto* in = input.getReadPointer (ch);
        auto* ring = liveRing.getWritePointer (ch);

        for (int i = 0; i < numFrames; ++i)
            ring[(liveRead + liveCount + i) & mask] = in[i];
    }

    // Keep no more than this block and a few frames the resampler reads ahead, so input
    // that was not read (stopped, a short read) never builds up into a delay.
    liveCount += numFrames;
    const auto keep = numFrames + 8;

    if (liveCount > keep)
    {
        liveRead = (liveRead + liveCount - keep) & mask;
        liveCount = keep;
    }
}

const SessionMixer::Live* SessionSource::takeLive (int numFrames, bool clips)
{
    if (live.count == 0 || numFrames > liveBlock.getNumSamples())
        return nullptr;

    // Short of input (the resampler's first read wants a few frames more): silence first.
    const auto have = torq::jmin (numFrames, liveCount);
    const auto pad = numFrames - have;
    const auto mask = liveRing.getNumSamples() - 1;

    for (int ch = 0; ch < liveBlock.getNumChannels(); ++ch)
    {
        const auto* ring = liveRing.getReadPointer (ch);
        auto* out = liveBlock.getWritePointer (ch);
        torq::FloatVectorOperations::clear (out, pad);

        for (int i = 0; i < have; ++i)
            out[pad + i] = ring[(liveRead + i) & mask];
    }

    liveRead = (liveRead + have) & mask;
    liveCount -= have;
    live.audio = &liveBlock;
    live.clips = clips;
    return &live;
}

void SessionSource::scrub (Scrubber& scrubber, double deviceRate, torq::AudioBuffer<float>& buffer, int numFrames, bool effects)
{
    refreshState();

    if (state == nullptr)
        return;

    struct Mix final : Scrubber::Source
    {
        Mix (SessionSource& o, bool fx) : owner (o), session (*o.state), withEffects (fx) {}

        torq::int64 getNumFrames() const override   { return session.getLength(); }
        int getNumChannels() const override         { return 2; }

        /** Frames [from, from + count) of the mix into dest from destStart, in pieces the mixer has
            room for, so it doesn't allocate. */
        void mix (torq::int64 from, torq::AudioBuffer<float>& dest, int destStart, int count)
        {
            for (int done = 0; done < count;)
            {
                const auto n = torq::jmin (scrubChunk, count - done);
                SessionMixer::render (session, from + done, dest, destStart + done, n, owner.scrubBuffers,
                                      withEffects ? &owner.inserts : nullptr);
                done += n;
            }
        }

        void read (torq::AudioBuffer<float>& into, torq::int64 first, int count) override
        {
            if (! withEffects)
            {
                mix (first, into, 0, count);
                return;
            }

            auto& kept = owner.scrubMix;
            const auto capacity = kept.getNumSamples();
            auto& from = owner.scrubFrom;
            auto& to = owner.scrubTo;

            if (count > capacity)   // wider than prepared for: as without effects
            {
                mix (first, into, 0, count);
                to = -1;
                return;
            }

            // Back before what is kept, or too far ahead of it: the effects primed and warmed up
            // on the mix before the window, which is then rendered on from there.
            if (to < from || first < from || first > to + scrubWarmUp)
            {
                SessionMixer::prime (session, first - scrubWarmUp, owner.scrubBuffers, owner.inserts);

                for (int done = 0; done < scrubWarmUp;)
                {
                    const auto n = torq::jmin (capacity, scrubWarmUp - done);
                    mix (first - scrubWarmUp + done, kept, 0, n);
                    done += n;
                }

                from = to = first;
            }

            // Only as much kept as fits: the oldest frames go.
            const auto end = first + count;

            if (end - from > capacity)
            {
                const auto drop = (int) (end - from - capacity);

                for (int ch = 0; ch < kept.getNumChannels(); ++ch)
                    std::memmove (kept.getWritePointer (ch), kept.getReadPointer (ch) + drop, sizeof (float) * (size_t) (to - from - drop));

                from += drop;
            }

            // Rendered on from where it was, through the effects unbroken.
            if (end > to)
            {
                mix (to, kept, (int) (to - from), (int) (end - to));
                to = end;
            }

            for (int ch = 0; ch < torq::jmin (2, into.getNumChannels()); ++ch)
                into.copyFrom (ch, 0, kept, ch, (int) (first - from), count);
        }

        SessionSource& owner;
        const SessionState& session;
        const bool withEffects;
    };

    // An edit since, or playing (the effects run from elsewhere), and what is kept is stale.
    if (std::exchange (scrubState, state.get()) != state.get())
        scrubTo = -1;

    Mix mix (*this, effects);
    scrubber.render (mix, state->sampleRate, deviceRate, buffer, 0, numFrames);

    // The effects were left where the scrub was: playing after it primes them again.
    if (effects)
        nextFrame = -1;
}

void SessionSource::renderLive (const torq::AudioSourceChannelInfo& info)
{
    refreshState();
    const auto* in = takeLive (info.numSamples, false);

    if (in == nullptr)
    {
        info.clearActiveBufferRegion();
        return;
    }

    preparePreviewMidi (info.numSamples);
    buffers.soloPatternId = 0;
    buffers.loopFrom = buffers.loopTo = 0;
    SessionMixer::render (*state, position.load(), *info.buffer, info.startSample, info.numSamples, buffers, &inserts, in);
    inserts.setPreviewMidi (0, nullptr);
    nextFrame = -1;     // playing from here starts in time, after a jump
    scrubTo = -1;
}

void SessionSource::renderIdle (const torq::AudioSourceChannelInfo& info)
{
    refreshState();

    if (state == nullptr)
    {
        info.clearActiveBufferRegion();
        return;
    }

    static const SessionMixer::Live silent { {}, 0, nullptr, false };
    preparePreviewMidi (info.numSamples);
    buffers.soloPatternId = 0;
    buffers.loopFrom = buffers.loopTo = 0;
    SessionMixer::render (*state, position.load(), *info.buffer, info.startSample, info.numSamples, buffers, &inserts, &silent);
    inserts.setPreviewMidi (0, nullptr);
    nextFrame = -1;
    scrubTo = -1;
}

void SessionSource::getNextAudioBlock (const torq::AudioSourceChannelInfo& info)
{
    ++blocksRead;
    refreshState();

    const auto patId = soloPatternId.load();
    buffers.soloPatternId = patId;

    const auto wrapLoopTo = [&] (torq::int64 destFrame)
    {
        // Seamless loop wrap: when SessionMixer loop folding is active (loopTo > loopFrom),
        // each track already sends clean note-offs at its own exact PDC-compensated loop boundary
        // without resetting active voices or downstream bus effect tails (Dirt, reverb, delay).
        if (buffers.loopTo <= buffers.loopFrom && state != nullptr)
            for (auto& t : state->tracks)
                inserts.endHeldNotes (t.id);

        nextFrame = destFrame;
    };

    if (patId != 0 && state != nullptr)
    {
        if (const auto* pat = state->findPattern (patId))
        {
            const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (state->tempoMap()));
            patternLength = patLen;
            buffers.loopFrom = 0;
            buffers.loopTo = patLen;
            auto pStart = patternPosition.load();

            if (pStart < 0 || pStart >= patLen)
                pStart = 0;

            for (int done = 0; done < info.numSamples;)
            {
                const auto n = (int) torq::jmin ((torq::int64) (info.numSamples - done), patLen - pStart);
                renderRun (pStart, info, info.startSample + done, n);
                done += n;
                pStart += n;

                if (pStart >= patLen)
                {
                    pStart = 0;
                    wrapLoopTo (0);
                }
            }

            patternPosition = pStart;
            return;
        }
    }

    auto start = position.load();
    const auto from = loopStart.load(), to = loopEnd.load();

    // A loop: up to its end, then back to its start, as often as the block needs.
    if (to > from && start < to)
    {
        buffers.loopFrom = from;
        buffers.loopTo = to;

        for (int done = 0; done < info.numSamples;)
        {
            const auto n = (int) torq::jmin ((torq::int64) (info.numSamples - done), to - start);
            renderRun (start, info, info.startSample + done, n);
            done += n;
            start += n;

            if (start >= to)
            {
                start = from;
                wrapLoopTo (from);
            }
        }

        position = start;
        return;
    }

    buffers.loopFrom = buffers.loopTo = 0;

    if (playChain (info))
        return;

    renderRun (start, info, info.startSample, info.numSamples);
    position = nextFrame = start + info.numSamples;
}

bool SessionSource::playChain (const torq::AudioSourceChannelInfo& info)
{
    const auto& s = *state;
    auto start = position.load();

    if (! s.playArrangement || s.arrangement.empty())
    {
        chainEntry = -1;
        return false;
    }

    // After a jump, the first entry whose section holds the play position, if any.
    if (start != nextFrame)
    {
        chainEntry = -1;
        chainDone = false;
    }

    const auto sectionOf = [&s] (int entry) -> const ArrangerSection*
    {
        return torq::isPositiveAndBelow (entry, (int) s.arrangement.size()) ? s.findSection (s.arrangement[(size_t) entry]) : nullptr;
    };

    if (const auto* now = sectionOf (chainEntry); now == nullptr || start < now->start || start >= now->getEnd())
    {
        chainEntry = -1;

        for (int i = 0; i < (int) s.arrangement.size() && ! chainDone; ++i)
            if (const auto* sec = sectionOf (i); sec != nullptr && start >= sec->start && start < sec->getEnd())
            {
                chainEntry = i;
                break;
            }
    }

    if (chainEntry < 0)
        return false;

    // Up to the section's end, then on to the next entry's start, as often as the block needs;
    // past the last entry, on through the session.
    for (int done = 0; done < info.numSamples;)
    {
        const auto* sec = sectionOf (chainEntry);
        const auto n = sec != nullptr ? (int) torq::jmin ((torq::int64) (info.numSamples - done), sec->getEnd() - start)
                                      : info.numSamples - done;
        renderRun (start, info, info.startSample + done, n);
        done += n;
        start += n;

        if (sec != nullptr && start >= sec->getEnd())
        {
            // The next entry whose section is there (a removed one is skipped).
            const auto* next = sectionOf (++chainEntry);

            while (next == nullptr && chainEntry < (int) s.arrangement.size())
                next = sectionOf (++chainEntry);

            if (next != nullptr)
            {
                start = next->start;
            }
            else
            {
                chainEntry = -1;
                chainDone = true;
            }
        }
    }

    // Keep nextFrame at the last frame renderRun actually played, so a section jump right on
    // the block's end still triggers prime on the next block.
    position = start;
    return true;
}

void SessionSource::renderRun (torq::int64 start, const torq::AudioSourceChannelInfo& info, int destStart, int numFrames)
{
    const auto stop = stopFrame.load();
    auto count = numFrames;

    if (stop >= 0)
        count = (int) torq::jlimit ((torq::int64) 0, (torq::int64) numFrames, stop - start);

    // After a jump, effects with latency are run over the frames they read ahead, so they play
    // in time from the first block.
    if (start != nextFrame)
    {
        inserts.setPreviewMidi (0, nullptr);
        SessionMixer::prime (*state, start, buffers, inserts);
    }

    scrubTo = -1;   // the effects play from here now, not from where a scrub left them

    preparePreviewMidi (count);
    SessionMixer::render (*state, start, *info.buffer, destStart, count, buffers, &inserts, takeLive (numFrames, true));
    inserts.setPreviewMidi (0, nullptr);

    if (midiOut != nullptr)
        midiOut->run (*state, start, destStart - info.startSample, count);

    if (count < numFrames)
        info.buffer->clear (destStart + count, numFrames - count);

    nextFrame = start + numFrames;
}

//==============================================================================
DocumentPlayerProcessor::DocumentPlayerProcessor (AudioDocument& doc, Session& s, SessionMixer::Inserts& ins, MidiIn::Live* midi, MidiIn::PreviewLoop* preview)
    : AudioProcessor (BusesProperties().withOutput ("Output", torq::AudioChannelSet::stereo(), true)
                                       .withOutput ("Interface", torq::AudioChannelSet::discreteChannels (SessionTrack::maxDeviceOutputs), true)
                                       .withOutput ("Click", torq::AudioChannelSet::stereo(), true)),
      document (doc), session (s), inserts (ins), liveMidi (midi != nullptr ? *midi : ownLive), previewMidi (preview), sessionSource (s, ins, preview)
{
    liveBlock.ensureSize (1024);
    sessionSource.setLevels (&levels);
    sessionSource.setSpatialTelemetry (&spatialTelemetry);
    resetSource();
}

DocumentPlayerProcessor::~DocumentPlayerProcessor()
{
    transport.setSource (nullptr);
    auditioner.setSource (nullptr);
}

void DocumentPlayerProcessor::audition (std::unique_ptr<torq::AudioFormatReader> reader)
{
    auditioner.stop();
    auditioner.setSource (nullptr);
    auditionSource.reset();

    if (reader == nullptr)
        return;

    if (! auditionThread.isThreadRunning())
        auditionThread.startThread();

    const auto fileRate = reader->sampleRate;
    auditionSource = std::make_unique<torq::AudioFormatReaderSource> (reader.release(), true);
    auditioner.setSource (auditionSource.get(), 32768, &auditionThread, fileRate, 2);
    auditioner.start();
}

double DocumentPlayerProcessor::modeRate() const
{
    return mode == Mode::session ? session.getSampleRate() : document.getSampleRate();
}

void DocumentPlayerProcessor::setSeparateOutputs (int firstChannel)
{
    source.setSeparateOutputs (firstChannel);
    sessionSource.setSurroundChannel (firstChannel);

    // Separate outputs need the interface channels through the transport; the mix alone doesn't.
    if ((firstChannel >= 0) != (separateOutputs >= 0))
    {
        separateOutputs = firstChannel;
        resetSource();
    }

    separateOutputs = firstChannel;
}

void DocumentPlayerProcessor::setMode (Mode m)
{
    if (m == mode)
        return;

    mode = m;
    resetSource();
}

void DocumentPlayerProcessor::resetSource()
{
    transportEpoch.fetch_add (1, std::memory_order_release);
    transport.stop();
    // No read-ahead: the audio is already in memory. The transport resamples from the source's
    // rate to the device's, so the interface keeps its own rate. A session plays the mix and what
    // goes out of each interface pair; a document, the mix alone.
    sourceRate = modeRate();
    updateTail();
    transport.setSource (mode == Mode::session ? static_cast<torq::PositionableAudioSource*> (&sessionSource) : &source,
                         0, nullptr, sourceRate, mode == Mode::session || separateOutputs >= 0 ? clickChannel : 2);
    transport.setPosition (0.0);
    stopAt = -1;
    source.setStopFrame (-1);
    sessionSource.setStopFrame (-1);
    clearLoop();
}

void DocumentPlayerProcessor::play (torq::int64 startFrame, torq::int64 stopFrame)
{
    transportEpoch.fetch_add (1, std::memory_order_release);
    transport.stop();
    sessionSource.resetPatternPlayhead();
    setStopFrame (stopFrame);
    setPositionFrames (startFrame);
    startedAt = startFrame;
    transport.start();
}

void DocumentPlayerProcessor::setLoop (torq::int64 start, torq::int64 end)
{
    const auto was = mode == Mode::session ? sessionSource.getLoop() : source.getLoop();
    source.setLoop (start, end);
    sessionSource.setLoop (start, end);

    // The played frame counts on through each pass of a loop, and the heard frame and the click
    // are worked out from it by the loop's length. A loop changed while it plays (a clip moved or
    // trimmed under Loop Playback changes the whole session's length; a selection is dragged) would
    // leave them counting by the wrong length, the playhead and the click somewhere the sound is
    // not. The audio thread counts afresh from where the source is, at its next block.
    if (transport.isPlaying() && was.second > was.first && (was.first != start || was.second != end))
        loopChanged = true;
}

void DocumentPlayerProcessor::countFromSource()
{
    // Where the source will read next, in its own frames, is what the played frame stands for; what
    // is heard is that less the delay of the effects and the device. With the heard frame before the
    // loop's start (the source has just gone round), it is counted from a pass earlier.
    const auto next = mode == Mode::session ? sessionSource.getNextReadPosition() : source.getNextReadPosition();
    const auto [from, to] = mode == Mode::session ? sessionSource.getLoop() : source.getLoop();
    const auto delay = (torq::int64) outputLatency.load() + (torq::int64) deviceLatency.load();   // the device's frames
    const auto delayInSource = deviceRate > 0.0 && sourceRate > 0.0 ? (torq::int64) std::llround ((double) delay * sourceRate / deviceRate) : delay;
    auto start = next - delayInSource;

    if (to > from && next >= from && next < to)
        while (start < from)
            start += to - from;

    start = torq::jmax ((torq::int64) 0, start);
    playStart = start;
    playedFrame = start + delay;
}

torq::int64 DocumentPlayerProcessor::getPositionFrames() const
{
    return (torq::int64) std::llround (transport.getCurrentPosition() * modeRate());
}

void DocumentPlayerProcessor::setPositionFrames (torq::int64 frame)
{
    transportEpoch.fetch_add (1, std::memory_order_release);
    transport.setPosition ((double) frame / modeRate());
    playedFrame = frame;
    playStart = frame;
}

void DocumentPlayerProcessor::setOutputLatency (int deviceFrames)
{
    outputLatency = torq::jmax (0, deviceFrames);
    updateTail();
}

torq::int64 DocumentPlayerProcessor::latencyFrames() const
{
    const auto latency = (torq::int64) outputLatency.load();
    return deviceRate > 0.0 && sourceRate > 0.0 ? (torq::int64) std::llround ((double) latency * sourceRate / deviceRate) : latency;
}

void DocumentPlayerProcessor::updateTail()
{
    const auto tail = latencyFrames();
    source.setTail (tail);
    sessionSource.setTail (tail);
}

torq::int64 DocumentPlayerProcessor::getHeardFrame() const
{
    const auto start = playStart.load();

    // Frames played since the start, in the source's frames (the played frame counts the device's).
    auto elapsed = playedFrame.load() - start;

    if (deviceRate > 0.0 && sourceRate > 0.0)
        elapsed = (torq::int64) std::llround ((double) elapsed * sourceRate / deviceRate);

    // The device's own delay, in the source's frames.
    auto device = (torq::int64) deviceLatency.load();

    if (deviceRate > 0.0 && sourceRate > 0.0)
        device = (torq::int64) std::llround ((double) device * sourceRate / deviceRate);

    // While the effects and the device fill with the first frames, what sounds is from before the start.
    const auto heard = torq::jmax ((torq::int64) 0, elapsed - latencyFrames() - device);
    auto frame = start + heard;

    // Round the loop, as the source plays it (from its end back to its start, once it gets there).
    const auto [from, to] = mode == Mode::session ? sessionSource.getLoop() : source.getLoop();

    if (to > from && start < to && frame >= to)
        frame = from + (frame - from) % (to - from);

    return frame;
}

double DocumentPlayerProcessor::getHeardSecondsPrecise (double nowMs) const
{
    const auto fallback = [this]
    {
        const auto rate = modeRate();
        return rate > 0.0 ? (double) getHeardFrame() / rate : 0.0;
    };

    if (! transport.isPlaying())
        return fallback();

    ClockAnchor snap {};
    bool valid = false;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const auto s1 = clockSeq.load (std::memory_order_acquire);
        if ((s1 & 1u) != 0u)
            continue;
        snap = clockAnchor;
        std::atomic_thread_fence (std::memory_order_acquire);
        if (s1 == clockSeq.load (std::memory_order_acquire))
        {
            valid = true;
            break;
        }
    }

    if (! valid || ! snap.active || snap.epoch != transportEpoch.load (std::memory_order_acquire)
        || snap.devRate <= 0.0 || snap.srcRate <= 0.0 || snap.blockFrames <= 0)
    {
        return fallback();
    }

    const double queryMs = nowMs >= 0.0 ? nowMs : torq::Time::getMillisecondCounterHiRes();
    const double blockSec = (double) snap.blockFrames / snap.devRate;
    const double dtSec = torq::jlimit (0.0, blockSec * 1.5, (queryMs - snap.blockStartMs) * 0.001);
    const double ratio = snap.srcRate / snap.devRate;
    const double elapsedSrc = ((double) (snap.blockStartFrame - snap.start) + dtSec * snap.devRate) * ratio;
    const double latencySrc = ((double) outputLatency.load() + (double) deviceLatency.load()) * ratio;
    const double heardSrc = torq::jmax (0.0, elapsedSrc - latencySrc);
    double frame = (double) snap.start + heardSrc;

    const auto [from, to] = mode == Mode::session ? sessionSource.getLoop() : source.getLoop();
    if (to > from && (double) snap.start < (double) to && frame >= (double) to)
    {
        const double span = (double) (to - from);
        frame = (double) from + std::fmod (frame - (double) from, span);
    }

    return frame / snap.srcRate;
}

void DocumentPlayerProcessor::prepareToPlay (double sampleRate, int blockSize)
{
    deviceRate = sampleRate;
    liveMidi.prepare (sampleRate);
    updateTail();
    monitorInput.setSize (2 * SessionMixer::Live::maxTracks, torq::jmax (8192, 4 * blockSize));
    monitorFrames = 0;
    transport.prepareToPlay (blockSize, sampleRate);
    auditioner.prepareToPlay (blockSize, sampleRate);
    auditionBuffer.setSize (2, torq::jmax (8192, 4 * blockSize));
    scrubber.prepare (blockSize);
}

void DocumentPlayerProcessor::setMonitoredTracks (const std::vector<MonitoredTrack>& tracks)
{
    const torq::SpinLock::ScopedLockType lock (monitoredLock);
    numMonitored = 0;

    for (auto& t : tracks)
        if (t.trackId != 0 && (t.numInputs == 1 || t.numInputs == 2) && numMonitored < (int) monitored.size())
            monitored[(size_t) numMonitored++] = t;
}

void DocumentPlayerProcessor::setMonitorInput (const float* const* inputs, int numInputs, int numFrames)
{
    // Pick up a new list of tracks when the message thread is not changing it.
    if (const torq::SpinLock::ScopedTryLockType lock (monitoredLock); lock.isLocked())
    {
        monitorTracks = monitored;
        numMonitorTracks = numMonitored;
    }

    monitorFrames = numFrames;
    monitorLayout.count = 0;

    if (inputs == nullptr || numFrames > monitorInput.getNumSamples())
        return;

    for (int i = 0; i < numMonitorTracks; ++i)
    {
        const auto& t = monitorTracks[(size_t) i];

        if (t.firstInput < 0 || t.firstInput + t.numInputs > numInputs)
            continue;

        const auto channel = 2 * monitorLayout.count;

        for (int c = 0; c < t.numInputs; ++c)
            monitorInput.copyFrom (channel + c, 0, inputs[t.firstInput + c], numFrames);

        monitorLayout.inputs[(size_t) monitorLayout.count++] = { t.trackId, channel, t.numInputs };
    }
}

void DocumentPlayerProcessor::releaseResources()
{
    transport.releaseResources();
    auditioner.releaseResources();
}

void DocumentPlayerProcessor::processBlock (torq::AudioBuffer<float>& buffer, torq::MidiBuffer&)
{
    const double blockStartMs = torq::Time::getMillisecondCounterHiRes();
    const auto numFrames = buffer.getNumSamples();
    const auto monitoring = mode == Mode::session && monitorLayout.count > 0 && monitorFrames == numFrames
                            && torq::exactlyEqual (sourceRate, deviceRate);
    sessionSource.feedLive (monitoring ? monitorLayout : SessionMixer::Live(), monitorInput, numFrames);
    monitorFrames = 0;

    torq::AudioSourceChannelInfo info (&buffer, 0, numFrames);
    const auto playing = transport.isPlaying();

    if (loopChanged.exchange (false) && playing)
        countFromSource();

    // Publish a wait-free seqlock anchor for sub-block audio-clock interpolation.
    {
        const auto seq = clockSeq.load (std::memory_order_relaxed);
        clockSeq.store (seq + 1u, std::memory_order_release);
        clockAnchor.epoch = transportEpoch.load (std::memory_order_acquire);
        clockAnchor.blockStartFrame = playedFrame.load (std::memory_order_relaxed);
        clockAnchor.start = playStart.load (std::memory_order_relaxed);
        clockAnchor.blockFrames = numFrames;
        clockAnchor.blockStartMs = blockStartMs;
        clockAnchor.devRate = deviceRate;
        clockAnchor.srcRate = sourceRate;
        clockAnchor.active = playing;
        clockSeq.store (seq + 2u, std::memory_order_release);
    }

    if (playing)
    {
        stopTailFrames = 0;
        silentTailFrames = 0;
    }

    // Stopped (by hand or at the end): end sounding clip notes and let effect/instrument tails
    // ring out cleanly via renderIdle() so stubborn third-party plugins (amp sims, reverbs,
    // delays) drain naturally to silence instead of freezing with hot audio in their buffers.
    if (std::exchange (wasPlaying, playing) && ! playing && mode == Mode::session)
    {
        inserts.endNotes();
        sessionSource.invalidate();
        stopTailFrames = (int) torq::jmax (1.0, deviceRate * 4.0);
        silentTailFrames = 0;
    }

    if (silenceAsked.exchange (false))
    {
        inserts.endNotes();
        sessionSource.invalidate();
        stopTailFrames = 0;
        silentTailFrames = 0;
    }
    const auto blocksRead = sessionSource.getBlocksRead();

    // Live MIDI for the chosen track's instrument this block; while playing a session at the
    // device's rate, its notes are captured at their session frames (or pattern-loop frames in PAT mode).
    const auto liveAny = liveMidi.takeBlock (liveBlock, numFrames);
    const auto patId = sessionSource.getSoloPattern();
    const auto blockFrame = patId != 0 ? sessionSource.getPatternPlayheadFrame()
                                       : sessionSource.getNextReadPosition();
    inserts.setLiveMidi (liveMidi.getPlayingTrack(), &liveBlock);   // with the editor in front too: an instrument's window may be open over it

    const auto atSessionFrames = playing && mode == Mode::session && torq::exactlyEqual (sourceRate, deviceRate);

    // MIDI out: each message leaves when the audio it goes with is heard.
    if (midiOut != nullptr)
    {
        const auto heardIn = (double) (outputLatency.load() + midiOutDelay.load()) / torq::jmax (1.0, deviceRate);
        midiOut->beginBlock (torq::Time::getMillisecondCounterHiRes() + 1000.0 * heardIn, deviceRate,
                             playing && mode == Mode::session, torq::exactlyEqual (sourceRate, deviceRate));

        if (mode == Mode::session && liveAny)
            midiOut->playLive (sessionSource.currentState(), liveMidi.getPlayingTrack(), liveBlock);
    }

    // Stamp recorded and remembered MIDI against what the player was actually hearing (backing track
    // and click), rather than the future frame currently being rendered into the output buffer.
    torq::int64 captureFrame = blockFrame;
    if (atSessionFrames)
    {
        const auto captureDelay = (torq::int64) outputLatency.load() + (torq::int64) deviceLatency.load();
        if (captureDelay > 0)
        {
            if (patId != 0)
            {
                const auto patLen = sessionSource.getPatternLengthFrames();
                const auto elapsed = playedFrame.load() - playStart.load();
                if (patLen > 0 && elapsed >= captureDelay)
                {
                    captureFrame = (blockFrame - captureDelay) % patLen;
                    if (captureFrame < 0)
                        captureFrame += patLen;
                }
                else
                {
                    captureFrame = torq::jmax ((torq::int64) 0, blockFrame - captureDelay);
                }
            }
            else
            {
                captureFrame = getHeardFrame();
            }
        }
    }

    if (liveAny && atSessionFrames)
        liveMidi.captureBlock (liveBlock, captureFrame);

    // Kept for Capture MIDI, played or not.
    liveMidi.rememberBlock (liveBlock, numFrames, atSessionFrames ? captureFrame : -1);

    transport.getNextAudioBlock (info);

    // Stopped (the transport read nothing and played silence): the input plays on its own, or
    // an instrument played live sounds through the session. That holds with the editor in front
    // too, so an instrument's window open over it (a sound dragged to it from the Files panel)
    // goes on sounding; while the document plays, the document alone is heard.
    if (! playing && sessionSource.getBlocksRead() == blocksRead)
    {
        if (monitoring)
        {
            stopTailFrames = 0;
            silentTailFrames = 0;
            sessionSource.renderLive (info);
        }
        else if (! scrubber.isSounding() && (liveMidi.getSoundingFrames() > 0 || (previewMidi != nullptr && previewMidi->isSounding())))
        {
            sessionSource.renderIdle (info);
        }
        else if (mode == Mode::session && ! scrubber.isSounding() && stopTailFrames > 0)
        {
            sessionSource.renderIdle (info);
            const float mag = buffer.getMagnitude (0, numFrames);
            silentTailFrames = mag < 3.0e-5f ? (silentTailFrames + numFrames) : 0;
            stopTailFrames = torq::jmax (0, stopTailFrames - numFrames);

            if (silentTailFrames >= (int) torq::jmax (1.0, deviceRate * 0.15))
                stopTailFrames = 0;

            // If the 4 s max tail window expires while a high-gain amp sim still has a noise floor,
            // fade out the final 64 samples cleanly so going idle never clicks.
            if (stopTailFrames == 0 && mag >= 3.0e-5f)
            {
                const int fadeN = torq::jmin (64, numFrames);
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.applyGainRamp (ch, numFrames - fadeN, fadeN, 1.0f, 0.0f);
            }
        }
    }

    // Scrubbing a stopped session: its mix's sound, through its effects unless they are playing
    // the input monitored.
    if (mode == Mode::session && ! playing && scrubber.isSounding())
        sessionSource.scrub (scrubber, deviceRate, buffer, numFrames, ! monitoring);

    // Scrubbing a stopped document: its sound as the mix.
    if (mode == Mode::document && ! playing && scrubber.isSounding())
    {
        if (const auto v = document.getVersion(); scrubSnapshot == nullptr || v != scrubVersion)
        {
            scrubSnapshot = document.getSnapshot();
            scrubVersion = v;
        }

        if (scrubSnapshot != nullptr)
            scrubber.render (*scrubSnapshot, sourceRate, deviceRate, buffer, 0, numFrames);
    }

    // A document has nothing for the interface pairs (the transport read the mix alone), unless
    // its channels past the first two play out of their own outputs.
    if (mode != Mode::session && separateOutputs < 0)
        for (int ch = 2; ch < torq::jmin (clickChannel, buffer.getNumChannels()); ++ch)
            buffer.clear (ch, 0, numFrames);

    if (buffer.getNumChannels() >= clickChannel + 2)
    {
        buffer.clear (clickChannel, 0, numFrames);
        buffer.clear (clickChannel + 1, 0, numFrames);

        if (playing && mode == Mode::session && torq::exactlyEqual (sourceRate, deviceRate))
            addClicks (buffer, playedFrame.load(), numFrames);

        if (auditioner.isPlaying() && numFrames <= auditionBuffer.getNumSamples())
        {
            torq::AudioSourceChannelInfo heard (&auditionBuffer, 0, numFrames);
            auditioner.getNextAudioBlock (heard);
            buffer.addFrom (clickChannel, 0, auditionBuffer, 0, 0, numFrames);
            buffer.addFrom (clickChannel + 1, 0, auditionBuffer, 1, 0, numFrames);
        }
    }

    if (playing)
        playedFrame += numFrames;
}

void DocumentPlayerProcessor::addClicks (torq::AudioBuffer<float>& buffer, torq::int64 firstFrame, int numFrames)
{
    if (const auto v = session.getVersion(); clickState == nullptr || v != clickVersion)
    {
        clickState = session.getState();
        clickVersion = v;
    }

    const auto on = metronome.load();
    const auto until = countInEnd.load();
    const auto [loopFrom, loopTo] = sessionSource.getLoop();
    const auto map = clickState->tempoMap();
    auto* left = buffer.getWritePointer (clickChannel);
    auto* right = buffer.getWritePointer (clickChannel + 1);

    for (int i = 0; i < numFrames; ++i)
    {
        // The played frame counts on through a loop; the click follows the session frame.
        auto frame = firstFrame + i;

        if (loopTo > loopFrom && frame >= loopTo)
            frame = loopFrom + (frame - loopFrom) % (loopTo - loopFrom);

        if (frame < 0 || ! (on || frame < until))
            continue;

        const auto beat = map.beatAt (frame);
        left[i] = right[i] = Metronome::sample (frame - map.beatFrame (beat), map.barAndBeat (beat).second == 0, sourceRate);
    }
}

//==============================================================================
/** Runs before the player in each device cycle and hands it the input to monitor. */
class AudioEngine::MonitorTap final : public torq::AudioIODeviceCallback
{
public:
    explicit MonitorTap (DocumentPlayerProcessor& p) : player (p) {}

    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                                           int numSamples, const torq::AudioIODeviceCallbackContext&) override
    {
        for (int ch = 0; ch < numOutputs; ++ch)
            if (outputs[ch] != nullptr)
                torq::FloatVectorOperations::clear (outputs[ch], numSamples);

        player.setMonitorInput (inputs, numInputs, numSamples);
    }

    void audioDeviceAboutToStart (torq::AudioIODevice*) override {}
    void audioDeviceStopped() override {}

private:
    DocumentPlayerProcessor& player;
};

//==============================================================================
/** Passes the mix through on its way to the outputs and keeps its peaks, for the master meter. */
class AudioEngine::MasterMeter final : public torq::AudioProcessor
{
public:
    MasterMeter() : AudioProcessor (BusesProperties().withInput ("In", torq::AudioChannelSet::stereo(), true)
                                                     .withOutput ("Out", torq::AudioChannelSet::stereo(), true)) {}

    std::pair<float, float> take (int reader)     { return { peaks[reader][0].exchange (0.0f), peaks[reader][1].exchange (0.0f) }; }

    void copyRecent (torq::AudioBuffer<float>& dest) const   { tap.copyRecent (dest); }

    const torq::String getName() const override   { return "Master Meter"; }
    void prepareToPlay (double, int) override     {}
    void releaseResources() override              {}

    void processBlock (torq::AudioBuffer<float>& buffer, torq::MidiBuffer&) override
    {
        tap.write (buffer);

        for (int ch = 0; ch < torq::jmin (2, buffer.getNumChannels()); ++ch)
        {
            const auto range = torq::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (ch), buffer.getNumSamples());
            const auto peak = torq::jmax (-range.getStart(), range.getEnd());

            for (auto& reader : peaks)
            {
                auto current = reader[ch].load();

                while (peak > current && ! reader[ch].compare_exchange_weak (current, peak))
                {
                }
            }
        }
    }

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
    Analysis::OutputTap tap;
    std::atomic<float> peaks[3][2] { { { 0.0f }, { 0.0f } }, { { 0.0f }, { 0.0f } }, { { 0.0f }, { 0.0f } } };   // [reader][channel]
};

std::pair<float, float> AudioEngine::takeMasterPeaks (MasterReader reader)
{
    return static_cast<MasterMeter*> (meterNode->getProcessor())->take ((int) reader);
}

void AudioEngine::copyRecentOutput (torq::AudioBuffer<float>& dest) const
{
    static_cast<MasterMeter*> (meterNode->getProcessor())->copyRecent (dest);
}

double AudioEngine::getOutputSampleRate() const
{
    auto* device = deviceManager.getCurrentAudioDevice();
    return device != nullptr ? device->getCurrentSampleRate() : 0.0;
}

//==============================================================================
AudioEngine::AudioEngine()
{
    AudioFileIO::registerFormats (formatManager);
    torq::addDefaultFormatsToManager (pluginFormatManager);
    pluginFormatManager.addFormat (ClapHost::createFormat());
    pluginFormatManager.addFormat (BuiltInEffects::createFormat());
    trackEffects.prepare (session.getSampleRate());
    previewMidi.prepare (session.getSampleRate());
    trackEffects.onEdited = [this] { session.markEffectsEdited(); };
    trackEffects.onTrackEdited = [this] (torq::uint32 trackId) { session.markEffectsEdited (trackId); };
    trackEffects.makeCopy = [this] (const torq::PluginDescription& d)
    {
        torq::String error;
        return pluginFormatManager.createPluginInstance (d, session.getSampleRate(), TrackEffects::maxBlock, error);
    };

    graph.addListener (this);
    auto playerProcessor = std::make_unique<DocumentPlayerProcessor> (document, session, trackEffects, &liveMidi, &previewMidi);
    player = playerProcessor.get();
    player->setMidiOut (&midiPlayer);
    playerNode = graph.addNode (std::move (playerProcessor));

    using IO = torq::AudioProcessorGraph::AudioGraphIOProcessor;
    outputNode = graph.addNode (std::make_unique<IO> (IO::audioOutputNode));
    meterNode = graph.addNode (std::make_unique<MasterMeter>());
    recorder = std::make_unique<Recorder> (player->getPlayedFrame());
    monitorTap = std::make_unique<MonitorTap> (*player);

    // The player runs inside the hardware inserts' cycle: their inputs taken before it, their
    // sends put out after it.
    insertCycle = HardwareInsert::Port::shared().wrap (graphPlayer);
    HardwareInsert::Processor::onPairsChanged = [this, isAlive = alive] { if (*isAlive) updateInsertChannels(); };

    graphPlayer.setProcessor (&graph);
    deviceManager.addChangeListener (this);
    document.addChangeListener (this);
    session.addChangeListener (this);
}

AudioEngine::~AudioEngine()
{
    *alive = false;
    for (auto& node : rack)
        if (node != nullptr && node->getProcessor() != nullptr)
            node->getProcessor()->removeListener (this);
    deviceManager.removeMidiInputDeviceCallback ({}, this);
    graph.removeListener (this);
    document.removeChangeListener (this);
    session.removeChangeListener (this);
    deviceManager.removeChangeListener (this);
    deviceManager.removeAudioCallback (recorder.get());
    deviceManager.removeAudioCallback (insertCycle.get());
    HardwareInsert::Processor::onPairsChanged = nullptr;
    deviceManager.removeAudioCallback (monitorTap.get());

    for (auto& [input, extra] : extraRecorders)
        deviceManager.removeAudioCallback (extra.get());
    graphPlayer.setProcessor (nullptr);
    deviceManager.closeAudioDevice();
}

torq::String AudioEngine::openDevice (const torq::XmlElement* savedState)
{
    // Inputs stay off until one is chosen for recording; up to 256 outputs so large interfaces such
    // as a 30-output Fireface show every channel. With no saved state the system default device
    // opens at its current sample rate, so other apps sharing the interface are not disturbed.
    auto error = deviceManager.initialise (0, 256, namingADevice (savedState), true);

    // The monitor tap runs before the player in each cycle, so the player hears this cycle's
    // input; the recorder runs after it, so it sees what the player just played.
    deviceManager.addAudioCallback (monitorTap.get());
    deviceManager.addAudioCallback (insertCycle.get());
    deviceManager.addAudioCallback (recorder.get());

    for (auto& [input, extra] : extraRecorders)
        deviceManager.addAudioCallback (extra.get());

    deviceOpen = true;
    enableMidiInputs (savedState);
    deviceManager.addMidiInputDeviceCallback ({}, this);
    refreshDeviceLatency();
    rebuildConnections();
    return error;
}

void AudioEngine::enableMidiInputs (const torq::XmlElement* savedState)
{
    // The saved state turned on the inputs it names (the device manager restored them); with none
    // named, every input there is plays, until Settings turns one off.
    if (savedState != nullptr && savedState->getChildByName ("MIDIINPUT") != nullptr)
        return;

    for (auto& input : torq::MidiInput::getAvailableDevices())
        deviceManager.setMidiInputDeviceEnabled (input.identifier, true);
}

void AudioEngine::setControlSurfaceInput (const torq::String& identifier)
{
    // Its own port is opened apart (on Windows, a port opens once): the live inputs let it go.
    if (identifier.isNotEmpty())
        deviceManager.setMidiInputDeviceEnabled (identifier, false);

    const torq::SpinLock::ScopedLockType sl (surfaceInputLock);
    surfaceInput = identifier;
}

void AudioEngine::handleIncomingMidiMessage (torq::MidiInput* source, const torq::MidiMessage& m)
{
    if (source != nullptr)
    {
        const torq::SpinLock::ScopedLockType sl (surfaceInputLock);

        if (surfaceInput.isNotEmpty() && source->getIdentifier() == surfaceInput)
            return;
    }

    if (auto* learn = midiLearn.load(); learn != nullptr && learn->offer (m))
        return;

    liveMidi.addMessage (m);
}

const torq::XmlElement* AudioEngine::namingADevice (const torq::XmlElement* savedState)
{
    if (savedState == nullptr)
        return nullptr;

    const auto names = savedState->getStringAttribute ("audioOutputDeviceName") + savedState->getStringAttribute ("audioInputDeviceName");
    return names.trim().isEmpty() ? nullptr : savedState;
}

torq::String AudioEngine::probeDevice (const torq::XmlElement* savedState)
{
   #if TORQ_WINDOWS
    // WASAPI is COM, which each thread that uses it starts for itself. Declared first, so it ends
    // after the device objects below are gone.
    struct ComForThisThread
    {
        ComForThisThread() : started (SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED))) {}
        ~ComForThisThread() { if (started) CoUninitialize(); }
        const bool started;
    } com;
   #endif

    std::unique_ptr<torq::AudioIODeviceType> type;
   #if TORQ_APPLE
    type.reset (torq::AudioIODeviceType::createAudioIODeviceType_CoreAudio());
   #elif TORQ_WINDOWS
    // The type the saved setup used, or Windows Audio (shared mode), which the device manager opens first.
    const auto typeName = savedState != nullptr ? savedState->getStringAttribute ("deviceType") : torq::String();

    if (typeName == "DirectSound")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_DirectSound());
    else if (typeName == "Windows Audio (Exclusive Mode)")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_WASAPI (torq::WASAPIDeviceMode::exclusive));
    else if (typeName == "Windows Audio (Low Latency Mode)")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_WASAPI (torq::WASAPIDeviceMode::sharedLowLatency));
    else if (typeName.isEmpty() || typeName == "Windows Audio")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_WASAPI (torq::WASAPIDeviceMode::shared));
   #elif TORQ_LINUX
    // The type the saved setup used, or ALSA, which the device manager opens first.
    const auto typeName = savedState != nullptr ? savedState->getStringAttribute ("deviceType") : torq::String();

    if (typeName == "JACK")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_JACK());
    else if (typeName.isEmpty() || typeName == "ALSA")
        type.reset (torq::AudioIODeviceType::createAudioIODeviceType_ALSA());
   #endif

    if (type == nullptr)
        return {};

    type->scanForDevices();
    const auto names = type->getDeviceNames (false);
    auto name = savedState != nullptr ? savedState->getStringAttribute ("audioOutputDeviceName") : torq::String();

    if (! names.contains (name))
        name = names[type->getDefaultDeviceIndex (false)];

    if (name.isEmpty())
        return {};

    // Making the device, and asking it what it offers, is where a stuck audio service was seen to wait.
    const std::unique_ptr<torq::AudioIODevice> device (type->createDevice (name, {}));

    if (device == nullptr)
        return {};

    device->getAvailableSampleRates();
    device->getAvailableBufferSizes();
    return name;
}

bool AudioEngine::auditionFile (const torq::File& file)
{
    std::unique_ptr<torq::AudioFormatReader> reader;

    if (file.existsAsFile())
        reader = std::unique_ptr<torq::AudioFormatReader> (formatManager.createReaderFor (file));

    const auto readable = reader != nullptr && reader->lengthInSamples > 0 && reader->sampleRate > 0.0;
    player->audition (readable ? std::move (reader) : nullptr);
    return readable;
}

torq::String AudioEngine::openFile (const torq::File& file)
{
    return adoptFile (file, AudioFileIO::load (file, formatManager));
}

torq::String AudioEngine::adoptFile (const torq::File& file, AudioFileIO::Loaded loaded)
{
    if (loaded.error.isNotEmpty())
        return loaded.error;

    player->pause();
    document.reset (std::move (loaded.snapshot), loaded.sampleRate, file, loaded.bitDepth, std::move (loaded.markers), std::move (loaded.info));
    player->resetSource();
    sendChangeMessage();
    return {};
}

void AudioEngine::newDocument (int channels, double sampleRate, int bitDepth, torq::int64 frames)
{
    player->pause();
    document.reset (AudioEdits::blank (channels, frames), sampleRate, {}, bitDepth);
    player->resetSource();
    sendChangeMessage();
}

void AudioEngine::swapDocument (AudioDocument& other)
{
    player->pause();
    document.swapWith (other);
    player->resetSource();
    sendChangeMessage();
}

//==============================================================================
torq::StringArray AudioEngine::getDeviceOutputChannelNames() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getOutputChannelNames();

    return {};
}

torq::String AudioEngine::inputDeviceNameFor (const torq::AudioDeviceManager::AudioDeviceSetup& setup) const
{
    if (setup.inputDeviceName.isNotEmpty())
        return setup.inputDeviceName;

    auto* type = deviceManager.getCurrentDeviceTypeObject();

    if (type == nullptr)
        return {};

    // Prefer the output interface's own inputs (a Fireface records and plays through one device).
    const auto inputs = type->getDeviceNames (true);

    if (inputs.contains (setup.outputDeviceName))
        return setup.outputDeviceName;

    return inputs[type->getDefaultDeviceIndex (true)];
}

torq::StringArray AudioEngine::getDeviceInputChannelNames() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        if (const auto names = device->getInputChannelNames(); ! names.isEmpty())
            return names;

    // No input open yet: ask an unopened device object for its names. Not for ASIO: an open ASIO
    // device already names every input it has, and a second object would load the driver again,
    // which most drivers refuse (or worse) while the first one plays.
    auto* type = deviceManager.getCurrentDeviceTypeObject();

    if (type != nullptr && type->getTypeName() == "ASIO" && deviceManager.getCurrentAudioDevice() != nullptr)
        return {};

    const auto name = inputDeviceNameFor (deviceManager.getAudioDeviceSetup());

    if (type == nullptr || name.isEmpty())
        return {};

    if (std::unique_ptr<torq::AudioIODevice> device (type->createDevice ({}, name)); device != nullptr)
        return device->getInputChannelNames();

    return {};
}

torq::String AudioEngine::setInput (int firstChannel, int numChannels)
{
    const auto names = getDeviceInputChannelNames();
    numChannels = torq::jlimit (0, 2, torq::jmin (numChannels, names.size() - firstChannel));
    inputFirstChannel = torq::jmax (0, firstChannel);
    inputNumChannels = torq::jmax (0, numChannels);

    if (inputNumChannels > 0)
        recorder->setInput (inputFirstChannel, inputNumChannels);

    return applyInputChannels();
}

torq::String AudioEngine::applyInputChannels()
{
    // On: the recording input and every extra input, and nothing else.
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    const auto numDeviceInputs = getDeviceInputChannelNames().size();

    if (inputNumChannels > 0)
        setup.inputChannels.setRange (inputFirstChannel, inputNumChannels, true);

    for (auto& [input, extra] : extraRecorders)
        setup.inputChannels.setRange (input.first, input.channels, true);

    setup.inputChannels |= insertInputs;   // what the hardware inserts return on
    setup.inputChannels.setRange (numDeviceInputs, torq::jmax (0, setup.inputChannels.getHighestBit() + 1 - numDeviceInputs), false);

    if (! setup.inputChannels.isZero())
        setup.inputDeviceName = inputDeviceNameFor (setup);

    auto error = deviceManager.setAudioDeviceSetup (setup, true);

    // A setup that needed no restart does not call the recorders back, so update them here too.
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto active = device->getActiveInputChannels();
        appliedInputs = active;
        recorder->configure (device->getCurrentSampleRate(), inputNumChannels > 0 ? active : torq::BigInteger());

        for (auto& [input, extra] : extraRecorders)
            extra->configure (device->getCurrentSampleRate(), active);
    }

    sendChangeMessage();
    return error;
}

torq::String AudioEngine::setTrackInputs (const std::vector<TrackInput>& inputs)
{
    // The distinct inputs that are not the recording input. This is called often, so it returns
    // before asking the device anything when they are what they were.
    const TrackInput main { inputNumChannels > 0 ? inputFirstChannel : -1, inputNumChannels };
    std::vector<TrackInput> requested;

    for (auto& input : inputs)
        if (! input.isDefault() && input != main && std::find (requested.begin(), requested.end(), input) == requested.end())
            requested.push_back (input);

    std::sort (requested.begin(), requested.end(), [] (auto& a, auto& b) { return std::tie (a.first, a.channels) < std::tie (b.first, b.channels); });

    // After the device changed what is on (another device, Settings > Audio), check them again.
    const auto stale = ! trackInputsCurrent;
    trackInputsCurrent = true;

    if (! stale && requested == requestedInputs && requestedMain == main)
        return {};

    requestedInputs = requested;
    requestedMain = main;
    const auto numDeviceInputs = getDeviceInputChannelNames().size();
    std::vector<TrackInput> wanted, current;

    for (auto& input : requested)
        if (input.first + input.channels <= numDeviceInputs)
            wanted.push_back (input);

    for (auto& [input, extra] : extraRecorders)
        current.push_back (input);

    if (wanted == current)
        return stale ? applyInputChannels() : torq::String();

    for (auto& [input, extra] : extraRecorders)
    {
        jassert (! extra->isRecording());

        if (deviceOpen)
            deviceManager.removeAudioCallback (extra.get());
    }

    extraRecorders.clear();

    for (auto& input : wanted)
    {
        auto extra = std::make_unique<Recorder> (player->getPlayedFrame());
        extra->setInput (input.first, input.channels);

        // Added after the player (and the first recorder), so it too sees what was just played.
        if (deviceOpen)
            deviceManager.addAudioCallback (extra.get());

        extraRecorders.emplace_back (input, std::move (extra));
    }

    return applyInputChannels();
}

Recorder* AudioEngine::getRecorderFor (const TrackInput& input)
{
    if (input.isDefault() || (input.first == inputFirstChannel && input.channels == inputNumChannels))
        return inputNumChannels > 0 ? recorder.get() : nullptr;

    for (auto& [extraInput, extra] : extraRecorders)
        if (extraInput == input)
            return extra.get();

    return nullptr;
}

std::vector<Recorder*> AudioEngine::getRecorders()
{
    std::vector<Recorder*> all { recorder.get() };

    for (auto& [input, extra] : extraRecorders)
        all.push_back (extra.get());

    return all;
}

void AudioEngine::setMonitoredTracks (const std::vector<std::pair<torq::uint32, TrackInput>>& tracks)
{
    std::vector<DocumentPlayerProcessor::MonitoredTrack> monitored;

    for (auto& [trackId, input] : tracks)
        if (auto* r = getRecorderFor (input); r != nullptr && r->isInputActive())
            monitored.push_back ({ trackId, r->getMappedInput().first, r->getMappedInput().second });

    player->setMonitoredTracks (monitored);
}

void AudioEngine::audioProcessorChanged (torq::AudioProcessor*, const ChangeDetails& details)
{
    // The graph has rebuilt its chain (an effect added, removed or changed its latency): the player
    // shows the heard frame that much behind, and plays on that much past the end.
    if (details.latencyChanged && player != nullptr)
        player->setOutputLatency (graph.getLatencySamples());
}

int AudioEngine::getOutputLatencyOffsetSamples() const
{
    const double rate = currentSampleRate() > 0.0 ? currentSampleRate() : 48000.0;
    return (int) std::llround (outputLatencyOffsetMs * rate / 1000.0);
}

void AudioEngine::setOutputLatencyOffsetMs (double ms)
{
    const double clamped = torq::jlimit (-500.0, 500.0, ms);
    if (std::abs (clamped - outputLatencyOffsetMs) < 1.0e-6)
        return;

    outputLatencyOffsetMs = clamped;
    refreshDeviceLatency();
    sendChangeMessage();
}

void AudioEngine::refreshDeviceLatency()
{
    auto* device = deviceManager.getCurrentAudioDevice();
    lastDeviceOutLatency = device != nullptr ? device->getOutputLatencyInSamples() : 0;
    lastDeviceInLatency  = device != nullptr ? device->getInputLatencyInSamples() : 0;

    if (player == nullptr)
        return;

    player->setDeviceLatency (deviceOutputDelay());
    if (device != nullptr)
        player->setMidiOutDelay (torq::jmax (0, device->getOutputLatencyInSamples() + getOutputLatencyOffsetSamples()));
    else
        player->setMidiOutDelay (0);
}

int AudioEngine::deviceOutputDelay() const
{
    auto* device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return 0;

    int reported = device->getOutputLatencyInSamples();
   #if TORQ_LINUX
    // JUCE's ALSA device reports three of its four periods. Measured through PipeWire's ALSA plug-in
    // (snd_pcm_delay just after a write), the sound is about five periods behind at every buffer
    // size: the fourth period, and about one more in PipeWire and the resampler. JACK reports its
    // ports' real latency.
    if (device->getTypeName() == "ALSA")
        reported += 2 * device->getCurrentBufferSizeSamples();
   #endif
    return torq::jmax (0, reported + getOutputLatencyOffsetSamples());
}

int AudioEngine::getRoundTripLatency() const
{
    auto* device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return 0;

    const int outLat = torq::jmax (0, device->getOutputLatencyInSamples() + getOutputLatencyOffsetSamples());
    return torq::jmax (0, device->getInputLatencyInSamples() + outLat + graph.getLatencySamples());
}

void AudioEngine::setOutputPair (int firstChannel)
{
    // A pair saved for a larger interface falls back to the first pair on a smaller one.
    const auto numDeviceOutputs = getDeviceOutputChannelNames().size();
    outputPairFirstChannel = torq::isPositiveAndBelow (firstChannel, numDeviceOutputs) ? firstChannel : 0;

    turnOnOutputPair();
    useDeviceOutputs();   // a file's extra channels follow the pair
    rebuildConnections();
    sendChangeMessage();
}

bool AudioEngine::turnOnOutputPair()
{
    // The device only delivers buffers for active channels, so make sure the chosen pair is on.
    // A device opened with no outputs on (an ASIO driver chosen in Settings, whose outputs appear
    // only once its own control panel turns hardware on) would otherwise play nothing.
    const auto numDeviceOutputs = getDeviceOutputChannelNames().size();
    auto setup = deviceManager.getAudioDeviceSetup();
    auto changed = false;

    for (int ch = outputPairFirstChannel; ch < torq::jmin (outputPairFirstChannel + 2, numDeviceOutputs); ++ch)
    {
        if (! setup.outputChannels[ch])
        {
            setup.outputChannels.setBit (ch);
            changed = true;
        }
    }

    if (changed)
    {
        setup.useDefaultOutputChannels = false;
        deviceManager.setAudioDeviceSetup (setup, true);
    }

    return changed;
}

torq::BigInteger AudioEngine::deviceOutputsOf (const SessionState& state, int surroundFrom)
{
    torq::BigInteger used;

    if ((state.surround || (state.spatial && state.masterChannels() > 2)) && surroundFrom >= 0)
        used.setRange (surroundFrom, state.masterChannels() - 2, true);

    for (auto& t : state.tracks)
        if (t.deviceOutput >= 0 && t.outputBusId == 0 && ! t.isControl() && ! t.isPattern)
            used.setRange (t.deviceOutput, 2, true);

    return used;
}

namespace
{
    /** The graph's output channels are the device's active output channels, in order: a device
        channel's place among them. */
    int graphChannelOf (const torq::BigInteger& active, int deviceChannel)
    {
        int graphChannel = 0;

        for (int before = 0; before < deviceChannel; ++before)
            if (active[before])
                ++graphChannel;

        return graphChannel;
    }

    /** A rack slot that takes the channels past L and R itself, linked (the built-in compressor and limiter). */
    bool linksInRack (const torq::AudioProcessorGraph::Node& slot)
    {
        auto* effect = dynamic_cast<const BuiltInEffects::BuiltInEffect*> (slot.getProcessor());
        return effect != nullptr && effect->linksChannels();
    }

    const RackCopy* asCopy (const torq::AudioProcessorGraph::Node::Ptr& node)
    {
        return node != nullptr ? dynamic_cast<const RackCopy*> (node->getProcessor()) : nullptr;
    }

    /** Where a pair comes out of a node in its chain: a copy's first two outputs, a linking slot's own. */
    int firstOutputOf (const torq::AudioProcessorGraph::Node::Ptr& node, int pair)
    {
        return asCopy (node) != nullptr ? 0 : 2 + 2 * pair;
    }
}

bool AudioEngine::playsThroughRack (int deviceChannel) const
{
    auto* device = deviceManager.getCurrentAudioDevice();
    const auto pair = (deviceChannel - outputPairFirstChannel - 2) / 2;

    if (device == nullptr || deviceChannel < outputPairFirstChannel + 2 || ! torq::isPositiveAndBelow (deviceChannel, SessionTrack::maxDeviceOutputs)
        || ! device->getActiveOutputChannels()[deviceChannel] || pair >= (int) rackCopies.size() || rackCopies[(size_t) pair].empty()
        || rackCopies[(size_t) pair].back() == nullptr)
        return false;

    const auto& last = rackCopies[(size_t) pair].back();
    return graph.isConnected ({ { last->nodeID, firstOutputOf (last, pair) + (deviceChannel - outputPairFirstChannel - 2) % 2 },
                                { outputNode->nodeID, graphChannelOf (device->getActiveOutputChannels(), deviceChannel) } });
}

bool AudioEngine::playsOutOf (int deviceChannel) const
{
    auto* device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr || ! torq::isPositiveAndBelow (deviceChannel, SessionTrack::maxDeviceOutputs)
        || ! device->getActiveOutputChannels()[deviceChannel])
        return false;

    return graph.isConnected ({ { playerNode->nodeID, DocumentPlayerProcessor::firstInterfaceChannel + deviceChannel },
                                { outputNode->nodeID, graphChannelOf (device->getActiveOutputChannels(), deviceChannel) } });
}

void AudioEngine::setSurroundOutputs (bool separate)
{
    surroundOutputs = separate;
    useDeviceOutputs();
}

void AudioEngine::useDeviceOutputs()
{
    const auto fileMode = player->getMode() != DocumentPlayerProcessor::Mode::session;
    player->setSeparateOutputs (surroundOutputs ? DocumentPlayerProcessor::firstInterfaceChannel + outputPairFirstChannel + 2 : -1);
    const auto used = fileMode ? Surround::extraOutputs (document.getNumChannels(), outputPairFirstChannel, surroundOutputs)
                               : deviceOutputsOf (*session.getState(), surroundOutputs ? outputPairFirstChannel + 2 : -1);

    if (used == usedDeviceOutputs)
        return;

    usedDeviceOutputs = used;

    // The device only delivers buffers for active channels, so turn on the ones now used (the
    // device change then connects them); those no longer used stay on.
    auto setup = deviceManager.getAudioDeviceSetup();
    const auto numDeviceOutputs = getDeviceOutputChannelNames().size();
    auto changed = false;

    for (int ch = 0; ch < torq::jmin (numDeviceOutputs, SessionTrack::maxDeviceOutputs); ++ch)
    {
        if (used[ch] && ! setup.outputChannels[ch])
        {
            setup.outputChannels.setBit (ch);
            changed = true;
        }
    }

    if (changed)
    {
        setup.useDefaultOutputChannels = false;
        deviceManager.setAudioDeviceSetup (setup, true);
    }

    rebuildConnections();
}

void AudioEngine::changeListenerCallback (torq::ChangeBroadcaster* source)
{
    if (source == &session || source == &document)
        useDeviceOutputs();

    if (source == &document || source == &session)
    {
        // A conversion (or undoing one), or a new session, changed the rate the player must resample from.
        const auto rate = player->getMode() == DocumentPlayerProcessor::Mode::session ? session.getSampleRate()
                                                                                     : document.getSampleRate();

        if (! torq::exactlyEqual (player->getSourceRate(), rate))
            player->resetSource();

        if (! torq::exactlyEqual (trackEffects.getSampleRate(), session.getSampleRate()))
        {
            trackEffects.prepare (session.getSampleRate());
            previewMidi.prepare (session.getSampleRate());
        }

        updateWideTracks();
        updateMidiOut();
        return;
    }

    // Refresh playhead / MIDI-out latency even when only the route's reported latency changed
    // (without rebuilding the audio graph or glitching playback).
    auto* currentDev = deviceManager.getCurrentAudioDevice();
    const int curOutLat = currentDev != nullptr ? currentDev->getOutputLatencyInSamples() : 0;
    const int curInLat  = currentDev != nullptr ? currentDev->getInputLatencyInSamples() : 0;
    const bool latencyChanged = (curOutLat != lastDeviceOutLatency || curInLat != lastDeviceInLatency);
    if (latencyChanged)
        refreshDeviceLatency();

    // The device manager also tells of changes to the lists of devices, which some plug-ins set off
    // many times a second while they are loaded; only a change to the device in use matters here.
    if (const auto now = deviceSignature(); now == lastDeviceSignature)
    {
        if (latencyChanged)
            sendChangeMessage();
        return;
    }
    else
    {
        lastDeviceSignature = now;
    }

    // Device, sample rate, buffer size or active channels changed. If the inputs on are not the
    // ones last set, the track inputs are checked again.
    if (auto* device = deviceManager.getCurrentAudioDevice(); device == nullptr || device->getActiveInputChannels() != appliedInputs)
        trackInputsCurrent = false;

    // A new device, or one whose outputs changed, keeps the output pair on, and the outputs the
    // session or file uses.
    if (deviceManager.getCurrentAudioDevice() != nullptr)
    {
        turnOnOutputPair();
        usedDeviceOutputs = {};
        useDeviceOutputs();
        insertOutputs = {};
        insertInputs = {};
        updateInsertChannels();
    }

    refreshDeviceLatency();
    rebuildConnections();
    sendChangeMessage();
}

void AudioEngine::setMidiClockPort (const torq::String& identifier)
{
    midiPlayer.setClockPort (identifier);
    updateMidiOut();
}

void AudioEngine::updateMidiOut()
{
    torq::StringArray ports;
    std::set<torq::uint32> sources;
    const auto state = session.getState();

    for (auto& t : state->tracks)
    {
        if (t.playsMidiOut())
            ports.addIfNotAlreadyThere (t.midiOutPort);

        if (t.midiFromTrackId != 0)
            sources.insert (t.midiFromTrackId);
    }

    ports.addIfNotAlreadyThere (midiPlayer.getClockPort());
    ports.removeEmptyStrings();

    if (sources != midiSources)
    {
        midiSources = sources;
        trackEffects.setMidiSources (sources);
    }

    if (ports == midiPortsUsed)
        return;

    midiPortsUsed = ports;

    if (const auto failed = midiSender.usePorts (ports); ! failed.isEmpty() && onMidiPortsFailed != nullptr)
    {
        torq::StringArray names;

        for (auto& id : failed)
        {
            auto name = id;

            for (auto& d : torq::MidiOutput::getAvailableDevices())
                if (d.identifier == id)
                    name = d.name;

            for (auto& t : state->tracks)
                if (t.midiOutPort == id && t.midiOutName.isNotEmpty())
                    name = t.midiOutName;

            names.add (name);
        }

        onMidiPortsFailed (names);
    }
}

void AudioEngine::updateWideTracks()
{
    const auto now = SessionMixer::wideChannels (*session.getState());

    if (now == wideTracks)
        return;

    wideTracks = now;

    if (const auto failed = trackEffects.setWideChannels (now); ! failed.isEmpty() && onEffectsNotCopied != nullptr)
        onEffectsNotCopied (failed);
}

torq::String AudioEngine::deviceSignature() const
{
    auto* d = deviceManager.getCurrentAudioDevice();

    if (d == nullptr)
        return "none";

    return d->getTypeName() + "|" + d->getName() + "|" + torq::String (d->getCurrentSampleRate()) + "|"
         + torq::String (d->getCurrentBufferSizeSamples()) + "|" + d->getActiveInputChannels().toString (2) + "|"
         + d->getActiveOutputChannels().toString (2) + "|" + torq::String ((int) d->isOpen()) + torq::String ((int) d->isPlaying());
}

int AudioEngine::extraChannels() const
{
    if (! surroundOutputs)
        return 0;

    if (player->getMode() == DocumentPlayerProcessor::Mode::session)
        return session.getState()->masterChannels() - 2;

    return torq::jlimit (0, Surround::maxPlayedChannels - 2, document.getNumChannels() - 2);
}

void AudioEngine::updateRackCopies()
{
    const auto extra = extraChannels();
    const auto pairs = (extra + 1) / 2;
    std::vector<std::vector<Node::Ptr>> wanted ((size_t) pairs);
    torq::StringArray failed;

    // A slot that links takes them itself: its main bus as wide as L and R and the rest (stereo
    // again when there are none), changed between blocks.
    for (auto& slot : rack)
        if (linksInRack (*slot))
        {
            auto& p = *slot->getProcessor();
            const auto width = extra > 0 ? torq::AudioChannelSet::discreteChannels (2 + extra) : torq::AudioChannelSet::stereo();

            if (p.getChannelLayoutOfBus (true, 0) != width)
            {
                const torq::ScopedLock between (p.getCallbackLock());
                p.setChannelLayoutOfBus (true, 0, width);
                p.setChannelLayoutOfBus (false, 0, width);
            }
        }

    for (int pair = 0; pair < pairs; ++pair)
        for (auto& slot : rack)
        {
            if (linksInRack (*slot))
            {
                wanted[(size_t) pair].push_back (slot);
                continue;
            }

            // The one already made for this slot, else a new one.
            Node::Ptr found;

            if ((size_t) pair < rackCopies.size())
                for (auto& c : rackCopies[(size_t) pair])
                    if (auto* copy = asCopy (c); copy != nullptr && copy->getOriginal() == slot->getProcessor())
                        found = c;

            if (found == nullptr)
                if (auto* original = dynamic_cast<torq::AudioPluginInstance*> (slot->getProcessor()))
                {
                    torq::String error;

                    if (auto copy = pluginFormatManager.createPluginInstance (original->getPluginDescription(), currentSampleRate(), currentBlockSize(), error))
                        found = graph.addNode (std::make_unique<RackCopy> (slot, std::move (copy)), {}, torq::AudioProcessorGraph::UpdateKind::none);
                    else if (! failed.contains (original->getName()))
                        failed.add (original->getName());
                }

            wanted[(size_t) pair].push_back (found);
        }

    for (auto& copies : rackCopies)
        for (auto& c : copies)
            if (asCopy (c) != nullptr && std::none_of (wanted.begin(), wanted.end(), [&c] (auto& w) { return std::find (w.begin(), w.end(), c) != w.end(); }))
                graph.removeNode (c.get(), torq::AudioProcessorGraph::UpdateKind::none);

    rackCopies = std::move (wanted);

    if (! failed.isEmpty() && onEffectsNotCopied != nullptr)
        torq::MessageManager::callAsync ([this, failed, isAlive = alive]
        {
            if (*isAlive && onEffectsNotCopied != nullptr)
                onEffectsNotCopied (failed);
        });
}

int AudioEngine::getNumRackCopies() const
{
    int count = 0;

    for (auto& copies : rackCopies)
        count += (int) std::count_if (copies.begin(), copies.end(), [] (auto& c) { return asCopy (c) != nullptr; });

    return count;
}

int AudioEngine::getNumRackSlotsLinking() const
{
    auto count = 0;

    for (auto& slot : rack)
        if (linksInRack (*slot) && slot->getProcessor()->getMainBusNumInputChannels() > 2)
            ++count;

    return count;
}

void AudioEngine::refreshEffectCopies (const torq::AudioProcessor& p)
{
    trackEffects.refreshCopies (p);
    auto any = false;

    for (auto& copies : rackCopies)
        for (auto& c : copies)
            if (auto* copy = asCopy (c); copy != nullptr && copy->getOriginal() == &p)
            {
                graph.removeNode (c.get(), torq::AudioProcessorGraph::UpdateKind::none);
                c = nullptr;
                any = true;
            }

    // Made again, with its state as it is now.
    if (any)
        rebuildConnections();
}

void AudioEngine::rebuildConnections()
{
    for (auto& c : graph.getConnections())
        graph.removeConnection (c, torq::AudioProcessorGraph::UpdateKind::none);

    updateRackCopies();

    // Chain: player -> the effect being previewed, if any -> each rack slot in order (not for a
    // session, whose master track has its effects) -> master meter -> output. Bypassed slots stay in the chain; the graph calls their bypass processing
    // so latency compensation keeps working.
    auto* source = playerNode.get();

    auto connectStereo = [this] (Node* from, Node* to, int toFirstChannel)
    {
        const auto fromChannels = from->getProcessor()->getTotalNumOutputChannels();
        const auto toChannels   = to->getProcessor()->getTotalNumInputChannels();

        for (int ch = 0; ch < 2; ++ch)
        {
            const auto src = torq::jmin (ch, fromChannels - 1);
            const auto dst = toFirstChannel + ch;

            if (src >= 0 && dst < toChannels)
                graph.addConnection ({ { from->nodeID, src }, { to->nodeID, dst } },
                                     torq::AudioProcessorGraph::UpdateKind::none);
        }
    };

    if (previewNode != nullptr)
    {
        connectStereo (source, previewNode.get(), 0);
        source = previewNode.get();
    }

    if (rackInChain)
        for (auto& slot : rack)
        {
            connectStereo (source, slot.get(), 0);
            source = slot.get();
        }

    // Then the master meter, which passes the mix on as it is.
    connectStereo (source, meterNode.get(), 0);
    source = meterNode.get();

    // The graph's output channels are the device's *active* output channels, in order,
    // so map the absolute device channel to its position among the active ones.
    if (auto* device = deviceManager.getCurrentAudioDevice())
    {
        const auto active = device->getActiveOutputChannels();

        if (active[outputPairFirstChannel])
        {
            const auto graphChannel = graphChannelOf (active, outputPairFirstChannel);

            connectStereo (source, outputNode.get(), graphChannel);

            // The metronome's click goes to the same pair past the rack; the graph delays it by the
            // rack's latency, so it stays in time with the music.
            for (int ch = 0; ch < 2; ++ch)
                graph.addConnection ({ { playerNode->nodeID, DocumentPlayerProcessor::clickChannel + ch }, { outputNode->nodeID, graphChannel + ch } },
                                     torq::AudioProcessorGraph::UpdateKind::none);

            // A pair whose second channel is inactive (or a mono device) still gets the left side.
            if (! active[outputPairFirstChannel + 1])
            {
                graph.removeConnection ({ { source->nodeID, 1 }, { outputNode->nodeID, graphChannel + 1 } },
                                        torq::AudioProcessorGraph::UpdateKind::none);
                graph.removeConnection ({ { playerNode->nodeID, DocumentPlayerProcessor::clickChannel + 1 }, { outputNode->nodeID, graphChannel + 1 } },
                                        torq::AudioProcessorGraph::UpdateKind::none);
            }
        }

        // The channels past L and R played to their own outputs: two at a time through the rack's
        // copies, or through a slot that links them (its channels after L and R), in the rack's
        // order (an empty rack: straight there); a pair one of whose copies couldn't be made is silent.
        const auto extra = extraChannels();
        const auto throughRack = rackInChain && ! rack.empty();

        for (int pair = 0; throughRack && pair < (int) rackCopies.size(); ++pair)
        {
            const auto first = outputPairFirstChannel + 2 + 2 * pair, count = torq::jmin (2, extra - 2 * pair);
            auto from = playerNode;
            auto fromFirst = DocumentPlayerProcessor::firstInterfaceChannel + first;
            auto complete = true;

            for (auto& copy : rackCopies[(size_t) pair])
            {
                if (copy == nullptr)
                {
                    complete = false;
                    break;
                }

                const auto toFirst = firstOutputOf (copy, pair);

                for (int ch = 0; ch < (toFirst == 0 ? 2 : count); ++ch)
                    graph.addConnection ({ { from->nodeID, fromFirst + torq::jmin (ch, count - 1) }, { copy->nodeID, toFirst + ch } },
                                         torq::AudioProcessorGraph::UpdateKind::none);

                from = copy;
                fromFirst = toFirst;
            }

            for (int ch = 0; complete && ch < count; ++ch)
                if (first + ch < SessionTrack::maxDeviceOutputs && active[first + ch])
                    graph.addConnection ({ { from->nodeID, fromFirst + ch }, { outputNode->nodeID, graphChannelOf (active, first + ch) } },
                                         torq::AudioProcessorGraph::UpdateKind::none);
        }

        // Tracks and buses playing out of interface pairs: straight from the player to those
        // outputs, past the rack and the master meter; the graph delays them by the rack's latency
        // too. A pair the interface doesn't have stays silent. (Ones on the outputs the channels
        // past L and R use go through the rack's copies with them.)
        for (int ch = 0; ch < SessionTrack::maxDeviceOutputs; ++ch)
        {
            if (! usedDeviceOutputs[ch] || ! active[ch])
                continue;

            if (throughRack && ch >= outputPairFirstChannel + 2 && ch < outputPairFirstChannel + 2 + extra)
                continue;

            graph.addConnection ({ { playerNode->nodeID, DocumentPlayerProcessor::firstInterfaceChannel + ch },
                                   { outputNode->nodeID, graphChannelOf (active, ch) } },
                                 torq::AudioProcessorGraph::UpdateKind::none);
        }
    }

    graph.rebuild();
}

//==============================================================================
void AudioEngine::setPreviewEffect (std::unique_ptr<torq::AudioPluginInstance> effect)
{
    if (previewNode != nullptr)
    {
        if (onPluginAboutToBeRemoved != nullptr)
            onPluginAboutToBeRemoved (previewNode->getProcessor());

        graph.removeNode (previewNode.get());
        previewNode = nullptr;
    }

    if (effect != nullptr)
    {
        effect->setRateAndBufferSizeDetails (currentSampleRate(), currentBlockSize());
        previewNode = graph.addNode (std::move (effect));
    }

    rebuildConnections();
}

torq::AudioPluginInstance* AudioEngine::getPreviewEffect() const
{
    return previewNode != nullptr ? dynamic_cast<torq::AudioPluginInstance*> (previewNode->getProcessor()) : nullptr;
}

void AudioEngine::setPreviewBypassed (bool bypassed)
{
    if (previewNode != nullptr)
        previewNode->setBypassed (bypassed);
}

bool AudioEngine::isPreviewBypassed() const
{
    return previewNode != nullptr && previewNode->isBypassed();
}

//==============================================================================
torq::AudioPluginInstance* AudioEngine::getRackPlugin (int index) const
{
    if (torq::isPositiveAndBelow (index, (int) rack.size()))
        return dynamic_cast<torq::AudioPluginInstance*> (rack[(size_t) index]->getProcessor());

    return nullptr;
}

bool AudioEngine::isRackSlotBypassed (int index) const
{
    return torq::isPositiveAndBelow (index, (int) rack.size()) && rack[(size_t) index]->isBypassed();
}

void AudioEngine::setRackSlotBypassed (int index, bool shouldBeBypassed)
{
    if (torq::isPositiveAndBelow (index, (int) rack.size()))
    {
        rack[(size_t) index]->setBypassed (shouldBeBypassed);
        rackEdits.fetch_add (1, std::memory_order_relaxed);
        sendChangeMessage();
    }
}

void AudioEngine::moveRackSlot (int fromIndex, int toIndex)
{
    if (! torq::isPositiveAndBelow (fromIndex, (int) rack.size())
        || ! torq::isPositiveAndBelow (toIndex, (int) rack.size())
        || fromIndex == toIndex)
        return;

    auto node = rack[(size_t) fromIndex];
    rack.erase (rack.begin() + fromIndex);
    rack.insert (rack.begin() + toIndex, node);
    rebuildConnections();
    rackEdits.fetch_add (1, std::memory_order_relaxed);
    sendChangeMessage();
}

double AudioEngine::currentSampleRate() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getCurrentSampleRate();

    return 44100.0;
}

int AudioEngine::currentBlockSize() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getCurrentBufferSizeSamples();

    return 512;
}

void AudioEngine::createPlugin (const torq::PluginDescription& description, double rate,
                                std::function<void (std::unique_ptr<torq::AudioPluginInstance>, const torq::String&)> onCreated)
{
    // Asynchronous creation is required for AUv3 and keeps the UI responsive for slow plug-ins.
    pluginFormatManager.createPluginInstanceAsync (description, rate, currentBlockSize(),
        [isAlive = alive, done = std::move (onCreated)] (std::unique_ptr<torq::AudioPluginInstance> instance,
                                                          const torq::String& error)
        {
            if (! *isAlive)
                return;

            if (instance == nullptr)
            {
                done (nullptr, error.isNotEmpty() ? error : torq::String ("The plug-in could not be created."));
                return;
            }

            instance->enableAllBuses();
            done (std::move (instance), {});
        });
}

void AudioEngine::addPlugin (const torq::PluginDescription& description, AddCallback onDone)
{
    createPlugin (description, currentSampleRate(),
                  [this, done = std::move (onDone)] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
                  {
                      if (instance != nullptr)
                      {
                          instance->addListener (this);
                          rack.push_back (graph.addNode (std::move (instance)));
                          rebuildConnections();
                          updateInsertChannels();
                          rackEdits.fetch_add (1, std::memory_order_relaxed);
                          sendChangeMessage();
                      }

                      if (done != nullptr)
                          done (error);
                  });
}

void AudioEngine::replaceRackPlugin (int index, const torq::PluginDescription& description, AddCallback onDone)
{
    const auto oldNode = torq::isPositiveAndBelow (index, (int) rack.size()) ? rack[(size_t) index] : torq::AudioProcessorGraph::Node::Ptr();

    createPlugin (description, currentSampleRate(),
                  [this, index, oldNode, done = std::move (onDone)] (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error)
                  {
                      if (instance != nullptr)
                      {
                          int targetIdx = -1;
                          if (oldNode != nullptr)
                          {
                              for (int i = 0; i < (int) rack.size(); ++i)
                                  if (rack[(size_t) i] == oldNode) { targetIdx = i; break; }
                          }
                          if (targetIdx < 0 && torq::isPositiveAndBelow (index, (int) rack.size()))
                              targetIdx = index;

                          instance->addListener (this);
                          auto newNode = graph.addNode (std::move (instance));

                          if (targetIdx >= 0)
                          {
                              auto replaced = rack[(size_t) targetIdx];
                              if (replaced != nullptr && replaced->getProcessor() != nullptr)
                                  replaced->getProcessor()->removeListener (this);
                              if (onPluginAboutToBeRemoved != nullptr && replaced != nullptr)
                                  onPluginAboutToBeRemoved (replaced->getProcessor());
                              rack[(size_t) targetIdx] = newNode;
                              if (replaced != nullptr)
                                  graph.removeNode (replaced.get());
                          }
                          else
                          {
                              rack.push_back (newNode);
                          }

                          rebuildConnections();
                          updateInsertChannels();
                          rackEdits.fetch_add (1, std::memory_order_relaxed);
                          sendChangeMessage();
                      }

                      if (done != nullptr)
                          done (error);
                  });
}

void AudioEngine::removeRackSlot (int index)
{
    if (! torq::isPositiveAndBelow (index, (int) rack.size()))
        return;

    auto node = rack[(size_t) index];

    if (node != nullptr && node->getProcessor() != nullptr)
        node->getProcessor()->removeListener (this);

    if (onPluginAboutToBeRemoved != nullptr)
        onPluginAboutToBeRemoved (node->getProcessor());

    rack.erase (rack.begin() + index);
    graph.removeNode (node.get());
    rebuildConnections();
    rackEdits.fetch_add (1, std::memory_order_relaxed);
    sendChangeMessage();
}

void AudioEngine::clearRack()
{
    while (! rack.empty())
        removeRackSlot ((int) rack.size() - 1);
}

//==============================================================================
void AudioEngine::setRackInChain (bool on)
{
    if (on == rackInChain)
        return;

    rackInChain = on;
    rebuildConnections();
}

std::unique_ptr<torq::XmlElement> AudioEngine::createRackXml() const
{
    auto xml = std::make_unique<torq::XmlElement> ("TORQWAVE_RACK");
    xml->setAttribute ("version", 1);

    for (auto& node : rack)
    {
        auto* plugin = dynamic_cast<torq::AudioPluginInstance*> (node->getProcessor());

        if (plugin == nullptr)
            continue;

        auto* slot = xml->createNewChildElement ("SLOT");
        slot->setAttribute ("bypassed", node->isBypassed());
        slot->addChildElement (plugin->getPluginDescription().createXml().release());

        torq::MemoryBlock state;
        plugin->getStateInformation (state);
        slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
    }

    return xml;
}

void AudioEngine::loadRackXml (const torq::XmlElement& xml, AddCallback onDone)
{
    if (! PreviousName::hasTag (xml, "TORQWAVE_RACK"))
    {
        if (onDone != nullptr)
            onDone ("Not a Torqwave rack file.");
        return;
    }

    clearRack();

    auto slots = std::make_shared<std::vector<std::unique_ptr<torq::XmlElement>>>();

    for (auto* slot : xml.getChildWithTagNameIterator ("SLOT"))
        slots->push_back (std::make_unique<torq::XmlElement> (*slot));

    addPluginsFromXml (slots, 0, {}, std::move (onDone));
}

void AudioEngine::addPluginsFromXml (std::shared_ptr<std::vector<std::unique_ptr<torq::XmlElement>>> slots,
                                     size_t next, torq::StringArray errors, AddCallback onDone)
{
    if (next >= slots->size())
    {
        if (onDone != nullptr)
            onDone (errors.joinIntoString ("\n"));
        return;
    }

    const auto& slot = *(*slots)[next];
    torq::PluginDescription description;

    if (auto* descXml = slot.getChildByName ("PLUGIN"); descXml == nullptr || ! description.loadFromXml (*descXml))
    {
        errors.add ("Slot " + torq::String ((int) next + 1) + ": missing plug-in description.");
        addPluginsFromXml (slots, next + 1, errors, std::move (onDone));
        return;
    }

    PreviousName::upgrade (description);

    // Plug-ins load one after another so the rack keeps its order.
    addPlugin (description, [this, slots, next, errors, onDone, description] (const torq::String& error) mutable
    {
        if (error.isNotEmpty())
        {
            errors.add (description.name + ": " + error);
        }
        else
        {
            const auto& loadedSlot = *(*slots)[next];
            auto* plugin = getRackPlugin ((int) rack.size() - 1);

            if (auto* stateXml = loadedSlot.getChildByName ("STATE"); plugin != nullptr && stateXml != nullptr)
            {
                torq::MemoryBlock state;

                if (state.fromBase64Encoding (stateXml->getAllSubText()))
                    plugin->setStateInformation (state.getData(), (int) state.getSize());
            }

            setRackSlotBypassed ((int) rack.size() - 1, loadedSlot.getBoolAttribute ("bypassed"));
        }

        addPluginsFromXml (slots, next + 1, errors, std::move (onDone));
    });
}

//==============================================================================
void AudioEngine::addTrackPlugin (torq::uint32 trackId, const torq::PluginDescription& description, AddCallback onDone)
{
    createPlugin (description, session.getSampleRate(),
                  [this, trackId, description, done = std::move (onDone)] (std::unique_ptr<torq::AudioPluginInstance> instance,
                                                                           const torq::String& error)
                  {
                      if (instance != nullptr)
                      {
                          const auto slotId = trackEffects.add (trackId, std::move (instance));
                          session.markEffectsChanged (trackId);
                          updateInsertChannels();

                          if (const auto wide = wideTracks.find (trackId); wide != wideTracks.end() && onEffectsNotCopied != nullptr)
                              for (int i = 0; i < trackEffects.getNumSlots (trackId); ++i)
                                  if (trackEffects.getSlotId (trackId, i) == slotId && trackEffects.getNumCopies (trackId, i) < wide->second / 2 - 1)
                                      onEffectsNotCopied ({ description.name });
                      }

                      if (done != nullptr)
                          done (error);
                  });
}

void AudioEngine::replaceTrackPlugin (torq::uint32 trackId, int slot, const torq::PluginDescription& description, AddCallback onDone)
{
    const auto targetSlotId = trackEffects.getSlotId (trackId, slot);

    createPlugin (description, session.getSampleRate(),
                  [this, trackId, slot, targetSlotId, description, done = std::move (onDone)] (std::unique_ptr<torq::AudioPluginInstance> instance,
                                                                                                const torq::String& error)
                  {
                      if (instance != nullptr)
                      {
                          int targetIdx = -1;
                          if (targetSlotId != 0)
                          {
                              const int n = trackEffects.getNumSlots (trackId);
                              for (int i = 0; i < n; ++i)
                                  if (trackEffects.getSlotId (trackId, i) == targetSlotId) { targetIdx = i; break; }
                          }
                          if (targetIdx < 0 && torq::isPositiveAndBelow (slot, trackEffects.getNumSlots (trackId)))
                              targetIdx = slot;

                          if (targetIdx >= 0)
                          {
                              if (auto* oldPlugin = trackEffects.getPlugin (trackId, targetIdx); oldPlugin != nullptr && onPluginAboutToBeRemoved != nullptr)
                                  onPluginAboutToBeRemoved (oldPlugin);
                          }

                          torq::uint32 newSlotId = 0;
                          if (targetIdx >= 0)
                              trackEffects.replace (trackId, targetIdx, std::move (instance), &newSlotId);
                          else
                              newSlotId = trackEffects.add (trackId, std::move (instance));

                          session.markEffectsChanged (trackId);
                          updateInsertChannels();

                          if (const auto wide = wideTracks.find (trackId); wide != wideTracks.end() && onEffectsNotCopied != nullptr)
                              for (int i = 0; i < trackEffects.getNumSlots (trackId); ++i)
                                  if (trackEffects.getSlotId (trackId, i) == newSlotId && trackEffects.getNumCopies (trackId, i) < wide->second / 2 - 1)
                                      onEffectsNotCopied ({ description.name });
                      }

                      if (done != nullptr)
                          done (error);
                  });
}

bool AudioEngine::setInstrumentState (torq::uint32 trackId, const torq::MemoryBlock& state)
{
    auto* plugin = trackEffects.getInstrument (trackId);

    if (plugin == nullptr)
        return false;

    plugin->setStateInformation (state.getData(), (int) state.getSize());
    trackEffects.refreshCopies (*plugin);
    session.markEffectsChanged (trackId);
    return true;
}

bool AudioEngine::changeInstrument (torq::uint32 trackId, const std::function<bool (torq::AudioPluginInstance&)>& change)
{
    auto* plugin = trackEffects.getInstrument (trackId);

    if (plugin == nullptr || ! change (*plugin))
        return false;

    trackEffects.refreshCopies (*plugin);
    session.markEffectsChanged (trackId);
    return true;
}

void AudioEngine::removeTrackPlugin (torq::uint32 trackId, int slot)
{
    auto* plugin = trackEffects.getPlugin (trackId, slot);

    if (plugin == nullptr)
        return;

    if (onPluginAboutToBeRemoved != nullptr)
        onPluginAboutToBeRemoved (plugin);

    trackEffects.remove (trackId, slot);
    session.markEffectsChanged (trackId);
}

void AudioEngine::setTrackPluginBypassed (torq::uint32 trackId, int slot, bool bypassed)
{
    trackEffects.setBypassed (trackId, slot, bypassed);
    session.markEffectsChanged (trackId);
}

void AudioEngine::moveTrackPlugin (torq::uint32 trackId, int from, int to)
{
    trackEffects.move (trackId, from, to);
    session.markEffectsChanged (trackId);
}

void AudioEngine::clearTrackEffects()
{
    if (onPluginAboutToBeRemoved != nullptr)
        for (auto* plugin : trackEffects.getAllPlugins())
            onPluginAboutToBeRemoved (plugin);

    trackEffects.clear();
}

void AudioEngine::loadTrackEffects (std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> effects, AddCallback onDone)
{
    // Held by the callback until it has run, or is dropped unrun.
    loadEffectsInto (trackEffects, session.getSampleRate(), std::move (effects), [this, onDone, loading = trackEffectsLoading] (const torq::String& errors)
    {
        updateInsertChannels();

        if (onDone != nullptr)
            onDone (errors);
    });
}

void AudioEngine::loadEffectsInto (TrackEffects& into, double rate, std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> effects, AddCallback onDone,
                                   std::shared_ptr<const bool> intoAlive)
{
    // Flattened to (track, slot) pairs, loaded one after another so each chain keeps its order.
    auto queue = std::make_shared<std::vector<std::pair<torq::uint32, std::shared_ptr<torq::XmlElement>>>>();

    for (auto& [id, xml] : effects)
        if (xml != nullptr)
            for (auto* slot : xml->getChildWithTagNameIterator ("SLOT"))
                queue->emplace_back (id, std::make_shared<torq::XmlElement> (*slot));

    struct Loader
    {
        static void next (AudioEngine& engine, TrackEffects& into, double rate, std::shared_ptr<bool> isAlive, std::shared_ptr<const bool> intoAlive,
                          decltype (queue) q, size_t index, torq::StringArray errors, AddCallback done)
        {
            if (! *isAlive || (intoAlive != nullptr && ! *intoAlive))
                return;

            if (index >= q->size())
            {
                if (done != nullptr)
                    done (errors.joinIntoString ("\n"));
                return;
            }

            const auto [trackId, slot] = (*q)[index];
            torq::PluginDescription description;

            if (auto* descXml = slot->getChildByName ("PLUGIN"); descXml == nullptr || ! description.loadFromXml (*descXml))
            {
                errors.add ("A track effect is missing its plug-in description.");
                next (engine, into, rate, isAlive, intoAlive, q, index + 1, errors, std::move (done));
                return;
            }

            PreviousName::upgrade (description);

            engine.createPlugin (description, rate,
                [&engine, &into, rate, isAlive, intoAlive, q, index, errors, done, description, trackId, slot]
                (std::unique_ptr<torq::AudioPluginInstance> instance, const torq::String& error) mutable
                {
                    if (! *isAlive || (intoAlive != nullptr && ! *intoAlive))
                        return;

                    if (instance == nullptr)
                    {
                        errors.add (description.name + ": " + error);
                    }
                    else
                    {
                        // State after preparing, as the rack does it.
                        auto* plugin = instance.get();
                        into.add (trackId, std::move (instance), (torq::uint32) slot->getIntAttribute ("id"));
                        const auto added = into.getNumSlots (trackId) - 1;
                        into.setBypassed (trackId, added, slot->getBoolAttribute ("bypassed"));

                        if (auto* stateXml = slot->getChildByName ("STATE"))
                        {
                            torq::MemoryBlock state;

                            if (state.fromBase64Encoding (stateXml->getAllSubText()))
                                plugin->setStateInformation (state.getData(), (int) state.getSize());
                        }

                        into.refreshCopies (*plugin);
                    }

                    next (engine, into, rate, isAlive, intoAlive, q, index + 1, errors, std::move (done));
                });
        }
    };

    Loader::next (*this, into, rate, alive, std::move (intoAlive), queue, 0, {}, std::move (onDone));
}

//==============================================================================
void AudioEngine::updateInsertChannels()
{
    // The pairs every hardware insert uses, on the tracks and in the rack.
    torq::BigInteger outputs, inputs;

    const auto note = [&] (torq::AudioProcessor* p)
    {
        if (auto* insert = dynamic_cast<HardwareInsert::Processor*> (p))
        {
            outputs.setRange (insert->getOutputFirst(), 2, true);
            inputs.setRange (insert->getInputFirst(), 2, true);
        }
    };

    for (auto* plugin : trackEffects.getAllPlugins())
        note (plugin);

    for (auto& node : rack)
        note (node->getProcessor());

    if (! deviceOpen || (outputs == insertOutputs && inputs == insertInputs))
        return;

    insertOutputs = outputs;
    insertInputs = inputs;

    // Their outputs on (those no longer used stay on, as the session's do), then their inputs.
    auto setup = deviceManager.getAudioDeviceSetup();
    const auto numDeviceOutputs = getDeviceOutputChannelNames().size();
    auto changed = false;

    for (int ch = 0; ch < torq::jmin (numDeviceOutputs, HardwareInsert::maxChannels); ++ch)
    {
        if (outputs[ch] && ! setup.outputChannels[ch])
        {
            setup.outputChannels.setBit (ch);
            changed = true;
        }
    }

    if (changed)
    {
        setup.useDefaultOutputChannels = false;
        deviceManager.setAudioDeviceSetup (setup, true);
    }

    if (! inputs.isZero())
        applyInputChannels();
}

bool AudioEngine::applyChannelStrip (torq::uint32 trackId, const torq::XmlElement& strip, AddCallback onDone)
{
    auto next = *session.getState();
    const auto applied = TrackTemplate::apply (next, trackId, strip);

    if (! applied.applied)
        return false;

    session.apply (std::move (next), "Apply Channel Strip");
    const auto missing = applied.missingBuses.isEmpty() ? torq::String()
                                                       : "No bus here is called " + applied.missingBuses.joinIntoString (", ") + ", so the track doesn't play into it.";

    if (applied.effects == nullptr)
    {
        if (onDone != nullptr)
            onDone (missing);

        return true;
    }

    // The preset's chain in place of the track's (its own instrument kept first when the preset has none).
    const auto keep = applied.keepInstrument && trackEffects.getInstrument (trackId) != nullptr ? 1 : 0;

    for (int slot = trackEffects.getNumSlots (trackId); --slot >= keep;)
        removeTrackPlugin (trackId, slot);

    session.markEffectsChanged();
    loadTrackEffects ({ { trackId, applied.effects } }, [missing, done = std::move (onDone)] (const torq::String& errors)
    {
        if (done != nullptr)
            done (torq::StringArray { errors, missing }.joinIntoString ("\n").trim());
    });

    return true;
}
