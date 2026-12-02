#include "SessionMixer.h"
#include "Surround.h"

namespace SessionMixer
{
std::pair<float, float> panGains (float pan, int sourceChannels)
{
    // Hard to one side leaves the other exactly silent (the cosine of a right angle is not
    // quite zero in single precision).
    if (pan <= -1.0f)
        return { 1.0f, 0.0f };

    if (pan >= 1.0f)
        return { 0.0f, 1.0f };

    constexpr auto halfPi = torq::MathConstants<float>::halfPi;

    if (sourceChannels == 1)
    {
        const auto angle = (pan + 1.0f) * 0.5f * halfPi;
        return { std::cos (angle), std::sin (angle) };
    }

    return { pan > 0.0f ? std::cos (pan * halfPi) : 1.0f, pan < 0.0f ? std::cos (-pan * halfPi) : 1.0f };
}

SurroundGains surroundGains (const SurroundPan& pan, bool sevenOne)
{
    // The speakers round the room by angle (degrees, 0 in front, negative to the left), and their
    // channels in the master.
    static const std::vector<double> fiveAngles { -110.0, -30.0, 0.0, 30.0, 110.0 }, sevenAngles { -135.0, -90.0, -30.0, 0.0, 30.0, 90.0, 135.0 };
    static const std::vector<int> fiveChannels { 4, 0, 2, 1, 5 }, sevenChannels { 4, 6, 0, 2, 1, 7, 5 };
    const auto& angles = sevenOne ? sevenAngles : fiveAngles;
    const auto& channels = sevenOne ? sevenChannels : fiveChannels;
    constexpr auto halfPi = torq::MathConstants<double>::halfPi;

    SurroundGains gains {};
    const auto width = (double) torq::jlimit (0.0f, 1.0f, pan.width);
    const auto offset = width * std::tan (torq::degreesToRadians (30.0));
    const auto scale = std::cos ((1.0 - width) * torq::MathConstants<double>::pi / 4.0);

    for (int side = 0; side < 2; ++side)
    {
        const auto x = torq::jlimit (-1.0, 1.0, (double) pan.x + (side == 0 ? -offset : offset));
        const auto y = torq::jlimit (-1.0, 1.0, (double) pan.y);
        const auto d = torq::jmin (1.0, std::hypot (x, y));
        std::vector<double> p (angles.size(), 0.0);

        if (d > 0.0)
        {
            const auto theta = torq::radiansToDegrees (std::atan2 (x, y));

            for (size_t i = 0; i < angles.size(); ++i)
            {
                const auto a = angles[i];
                const auto b = i + 1 < angles.size() ? angles[i + 1] : angles[0] + 360.0;
                const auto t = theta < a ? theta + 360.0 : theta;

                if (t < a || t > b)
                    continue;

                // Within a millionth of the way of a speaker, that speaker alone.
                const auto f = (t - a) / (b - a);
                const auto next = (i + 1) % angles.size();

                if (f < 1.0e-6)
                    p[i] = 1.0;
                else if (f > 1.0 - 1.0e-6)
                    p[next] = 1.0;
                else
                {
                    p[i] = std::cos (f * halfPi);
                    p[next] = std::sin (f * halfPi);
                }

                break;
            }
        }

        const auto spread = (1.0 - d * d) / (double) angles.size();

        for (size_t k = 0; k < p.size(); ++k)
            gains[(size_t) side][(size_t) channels[k]] = (float) (scale * std::sqrt (d * d * p[k] * p[k] + spread));
    }

    const auto lfe = pan.lfeDb > SurroundPan::lfeOff ? torq::Decibels::decibelsToGain (pan.lfeDb) * Surround::foldGain : 0.0f;
    gains[0][3] = gains[1][3] = lfe;
    return gains;
}

void Levels::raise (int track, float left, float right) noexcept
{
    if (! torq::isPositiveAndBelow (track, maxTracks))
        return;

    for (int reader = 0; reader < readers; ++reader)
    {
        const auto first = 2 * (reader * maxTracks + track);

        raiseTo (peaks[(size_t) first], left);
        raiseTo (peaks[(size_t) first + 1], right);
    }
}

void Levels::raiseTo (std::atomic<float>& peak, float value) noexcept
{
    auto current = peak.load (std::memory_order_relaxed);

    while (value > current && ! peak.compare_exchange_weak (current, value, std::memory_order_relaxed))
    {
    }
}

void Levels::raiseMaster (int channel, float peak) noexcept
{
    if (torq::isPositiveAndBelow (channel, Surround::maxPlayedChannels))
        for (int reader = 0; reader < readers; ++reader)
            raiseTo (masterPeaks[(size_t) (Surround::maxPlayedChannels * reader + channel)], peak);
}

std::array<float, Surround::maxPlayedChannels> Levels::takeMaster (int reader) noexcept
{
    std::array<float, Surround::maxPlayedChannels> out {};

    if (torq::isPositiveAndBelow (reader, readers))
        for (int ch = 0; ch < Surround::maxPlayedChannels; ++ch)
            out[(size_t) ch] = masterPeaks[(size_t) (Surround::maxPlayedChannels * reader + ch)].exchange (0.0f);

    return out;
}

std::pair<float, float> Levels::take (int track, int reader) noexcept
{
    if (! torq::isPositiveAndBelow (track, maxTracks) || ! torq::isPositiveAndBelow (reader, readers))
        return {};

    const auto slot = (size_t) (2 * (reader * maxTracks + track));
    return { peaks[slot].exchange (0.0f), peaks[slot + 1].exchange (0.0f) };
}

namespace
{
    float peakOf (const torq::AudioBuffer<float>& b, int channel, int numFrames)
    {
        if (numFrames <= 0 || channel < 0 || channel >= b.getNumChannels() || numFrames > b.getNumSamples())
            return 0.0f;

        const auto range = torq::FloatVectorOperations::findMinAndMax (b.getReadPointer (channel), numFrames);
        return torq::jmax (-range.getStart(), range.getEnd());
    }

    bool plays (const SessionState& state, const SessionTrack& track)
    {
        // A folder's mute and solo act on its members, as if their own. Pattern Tracks carry no audio.
        if (track.isControl() || track.isPattern || state.isMuted (track))
            return false;

        // Solo safe: played whatever else is soloed (a bus still hears only what plays into it).
        if (! state.anySolo() || state.isSoloed (track) || state.isSoloSafe (track))
            return true;

        // A soloed track or bus brings what it reaches (by a send or an output, through any
        // buses between), and what reaches it.
        if (track.isBus && std::any_of (state.tracks.begin(), state.tracks.end(), [&] (auto& t)
            {
                return &t != &track && state.isSoloed (t) && ! state.isMuted (t) && state.feeds (t, track.id);
            }))
            return true;

        return std::any_of (state.tracks.begin(), state.tracks.end(), [&] (auto& bus)
        {
            return bus.isBus && &bus != &track && state.isSoloed (bus) && state.feeds (track, bus.id);
        });
    }

    void grow (torq::AudioBuffer<float>& b, int frames)
    {
        if (b.getNumChannels() < 2 || b.getNumSamples() < frames)
            b.setSize (2, frames, false, false, true);
    }

    /** Adds a VCA fader's volume to a block of volumes (dB): its envelope's, read from a session
        frame, or its setting. */
    void addVca (const SessionTrack& vca, torq::int64 from, float* volumes, float* scratch, int n)
    {
        if (vca.follows (AutomationParameter::volume))
        {
            vca.volumeEnvelope.fill (from, scratch, n);
            torq::FloatVectorOperations::add (volumes, scratch, n);
        }
        else if (! torq::exactlyEqual (vca.gainDb, 0.0f))
        {
            torq::FloatVectorOperations::add (volumes, vca.gainDb, n);
        }
    }

    int latencyOf (Inserts* inserts, torq::uint32 id)
    {
        return inserts != nullptr && inserts->isActive (id) ? inserts->getLatency (id) : 0;
    }

    /** True when a track's effects run: not when it is frozen. */
    bool runsEffects (const SessionTrack& track)
    {
        return ! track.isFrozen();
    }

    /** A track's own latency: none when its effects don't run. */
    int latencyOf (Inserts* inserts, const SessionTrack& track)
    {
        return runsEffects (track) ? latencyOf (inserts, track.id) : 0;
    }

    /** A frozen track's audio from frame start, into frames [0, numFrames) of out. */
    void readFrozen (const SessionTrack& track, torq::int64 start, torq::AudioBuffer<float>& out, int numFrames)
    {
        out.clear (0, 0, numFrames);
        out.clear (1, 0, numFrames);
        const auto& audio = *track.frozenAudio;
        const auto from = torq::jmax ((torq::int64) 0, start), to = torq::jmin (audio.getNumFrames(), start + numFrames);

        if (to <= from)
            return;

        // Read into the right place of out: frames before 0 stay silent.
        const auto offset = (int) (from - start), count = (int) (to - from);
        torq::AudioBuffer<float> part (out.getArrayOfWritePointers(), 2, offset, count);
        audio.read (part, 0, from, count);

        if (audio.getNumChannels() == 1)
            part.copyFrom (1, 0, part, 0, 0, count);
    }

    /** The bus a track's or bus's output goes to, or null for the mix. */
    const SessionTrack* outputBus (const SessionState& state, const SessionTrack& track)
    {
        return state.outputBusOf (track);
    }

    /** The master's latency: what goes into the mix is read this far ahead, so the master's
        effects bring it back to the time it plays. */
    int mixLatency (const SessionState& state, Inserts* inserts)
    {
        const auto* master = state.findMaster();
        return master != nullptr ? latencyOf (inserts, master->id) : 0;
    }

    int pathLatencyMemo (const SessionState& state, const SessionTrack& bus, Inserts* inserts,
                         int* memo, uint8_t* visitState, size_t capacity, int remaining)
    {
        const auto idx = (size_t) (&bus - state.tracks.data());
        const auto inRange = &bus >= state.tracks.data() && idx < state.tracks.size() && idx < capacity;

        if (inRange)
        {
            if (visitState[idx] == 2)
                return memo[idx];

            if (visitState[idx] == 1)
                return 0;   // cycle guard

            visitState[idx] = 1;
        }
        else if (remaining <= 0)
        {
            return 0;
        }

        int outAhead = 0;

        if (const auto* next = outputBus (state, bus))
            outAhead = pathLatencyMemo (state, *next, inserts, memo, visitState, capacity, remaining - 1);
        else if (bus.deviceOutput < 0)
            outAhead = mixLatency (state, inserts);

        for (auto& send : bus.sends)
            if (const auto* dest = state.findTrack (send.busId); dest != nullptr && dest->takesBusInput() && dest->id != bus.id)
                outAhead = torq::jmax (outAhead, pathLatencyMemo (state, *dest, inserts, memo, visitState, capacity, remaining - 1));

        const auto total = latencyOf (inserts, bus.id) + outAhead;

        if (inRange)
        {
            memo[idx] = total;
            visitState[idx] = 2;
        }

        return total;
    }

    /** The latency from a bus's input to the final output: its own, plus the maximum latency of
        every path it feeds through its output bus, its sends, and the master when ending in the
        mix. Its input is the audio at start + this. Uses stack memoization (zero audio-thread
        allocations) with a cycle guard. */
    int pathLatency (const SessionState& state, const SessionTrack& bus, Inserts* inserts)
    {
        constexpr size_t stackCap = 256;
        std::array<int, stackCap> memo;
        std::array<uint8_t, stackCap> visitState;
        std::fill_n (visitState.data(), torq::jmin (state.tracks.size(), stackCap), (uint8_t) 0);
        return pathLatencyMemo (state, bus, inserts, memo.data(), visitState.data(), stackCap, (int) state.tracks.size() + 1);
    }

    int depthOfMemo (const SessionState& state, const SessionTrack& bus,
                     int* memo, uint8_t* visitState, size_t capacity, int remaining)
    {
        const auto idx = (size_t) (&bus - state.tracks.data());
        const auto inRange = &bus >= state.tracks.data() && idx < state.tracks.size() && idx < capacity;

        if (inRange)
        {
            if (visitState[idx] == 2)
                return memo[idx];

            if (visitState[idx] == 1)
                return 0;   // cycle guard

            visitState[idx] = 1;
        }
        else if (remaining <= 0)
        {
            return 0;
        }

        int depth = 0;

        if (const auto* next = outputBus (state, bus))
            depth = torq::jmax (depth, 1 + depthOfMemo (state, *next, memo, visitState, capacity, remaining - 1));

        for (auto& send : bus.sends)
            if (const auto* dest = state.findTrack (send.busId); dest != nullptr && dest->takesBusInput() && dest->id != bus.id)
                depth = torq::jmax (depth, 1 + depthOfMemo (state, *dest, memo, visitState, capacity, remaining - 1));

        if (inRange)
        {
            memo[idx] = depth;
            visitState[idx] = 2;
        }

        return depth;
    }

    /** Longest path length (in hops) from a bus to the mix through both outputBusId and sends:
        0 when it feeds no other buses. Buses are mixed deepest first so every bus runs before
        all buses it plays or sends into. Uses stack memoization with a cycle guard. */
    int depthOf (const SessionState& state, const SessionTrack& bus)
    {
        constexpr size_t stackCap = 256;
        std::array<int, stackCap> memo;
        std::array<uint8_t, stackCap> visitState;
        std::fill_n (visitState.data(), torq::jmin (state.tracks.size(), stackCap), (uint8_t) 0);
        return depthOfMemo (state, bus, memo.data(), visitState.data(), stackCap, (int) state.tracks.size() + 1);
    }

    /** The most latency among the buses the track feeds: how far its sends and output must run ahead. */
    int sendLatency (const SessionState& state, const SessionTrack& track, Inserts* inserts)
    {
        int most = 0;

        if (const auto* bus = outputBus (state, track))
            most = pathLatency (state, *bus, inserts);
        else if (track.deviceOutput < 0)
            most = mixLatency (state, inserts);

        for (auto& send : track.sends)
            if (const auto* bus = state.findTrack (send.busId); bus != nullptr && bus->takesBusInput())
                most = torq::jmax (most, pathLatency (state, *bus, inserts));

        return most;
    }

    /** How far ahead a track is read: the most of what its sends and output need (sendLatency)
        and what the effects it feeds a sidechain need, so its output, held back, can line up with
        the audio going into each of them. */
    int aheadOf (const SessionState& state, const SessionTrack& track, Inserts* inserts, int depth = 0)
    {
        auto most = sendLatency (state, track, inserts);

        if (inserts == nullptr || depth > (int) state.tracks.size())
            return most;

        for (auto& t : state.tracks)
        {
            if (t.isControl() || t.isPattern || (! t.isBus && ! runsEffects (t)) || t.id == track.id)
                continue;

            for (auto& chain : t.sidechains)
            {
                if (chain.keyTrackId != track.id || ! inserts->isActive (t.id))
                    continue;

                if (const auto before = inserts->getLatencyBefore (t.id, chain.slotId); before >= 0)
                {
                    // The audio going into the effect is at start + this.
                    const auto into = t.isBus ? pathLatency (state, t, inserts) - before
                                              : aheadOf (state, t, inserts, depth + 1) + latencyOf (inserts, t) - before;
                    most = torq::jmax (most, into);
                }
            }
        }

        return most;
    }

    /** Adds the first n frames of src's first channels (two, or six or eight for a 5.1 or 7.1
        track's), held back by frames, times gain, into dest from destStart: into channels from
        destChannel on, or each into destChannels[ch] times channelGains[ch] (when given). The
        delay line is the path's own, so it carries over from block to block. */
    void addHeld (Buffers& buffers, std::pair<torq::uint32, torq::uint32> path, int frames, const torq::AudioBuffer<float>& src,
                  int n, torq::AudioBuffer<float>& dest, int destStart, float gain, int destChannel = 0, int channels = 2,
                  const int* destChannels = nullptr, const float* channelGains = nullptr)
    {
        if (n <= 0 || channels <= 0 || src.getNumChannels() < channels || src.getNumSamples() < n
            || destStart < 0 || destStart + n > dest.getNumSamples())
            return;

        const torq::AudioBuffer<float>* from = &src;

        if (frames > 0)
        {
            auto& delay = buffers.delays[path];

            if (delay.frames != frames || delay.ring.getNumChannels() != channels)
            {
                delay.ring.setSize (channels, torq::nextPowerOfTwo (frames + 1));
                delay.ring.clear();
                delay.frames = frames;
                delay.write = 0;
            }

            auto& held = channels == 2 ? buffers.held : buffers.wideHeld;

            if (held.getNumChannels() < channels || held.getNumSamples() < n)
                held.setSize (channels, n, false, false, true);

            const auto mask = delay.ring.getNumSamples() - 1;

            for (int ch = 0; ch < channels; ++ch)
            {
                auto* ring = delay.ring.getWritePointer (ch);
                const auto* in = src.getReadPointer (ch);
                auto* out = held.getWritePointer (ch);

                for (int i = 0; i < n; ++i)
                {
                    const auto w = (delay.write + i) & mask;
                    ring[w] = in[i];
                    out[i] = ring[(w - frames) & mask];
                }
            }

            delay.write = (delay.write + n) & mask;
            from = &held;
        }

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto dstCh = destChannels != nullptr ? destChannels[ch] : destChannel + ch;
            if (torq::isPositiveAndBelow (dstCh, dest.getNumChannels()))
                dest.addFrom (dstCh, destStart, *from, ch, 0, n,
                              channelGains != nullptr ? gain * channelGains[ch] : gain);
        }
    }

    /** The first of dest's channels a track's or bus's output goes to when it isn't a bus: 0 for
        the mix, interfaceChannel + the first channel of the interface pair it plays out of, or -1
        when there is no channel for that pair (a mixdown, which is the mix alone). */
    int outputChannel (const SessionTrack& track, const torq::AudioBuffer<float>& dest, const Buffers& buffers)
    {
        if (track.deviceOutput < 0)
            return dest.getNumChannels() >= 2 ? 0 : -1;

        const auto first = buffers.interfaceChannel + track.deviceOutput;
        return buffers.interfaceChannel >= 0 && first >= 0 && first + 2 <= dest.getNumChannels() ? first : -1;
    }

    /** True when a track's or bus's surround pan is as it starts, unautomated: left to L, right to R. */
    bool plainSurround (const SessionTrack& t)
    {
        return t.surroundPan.isDefault() && ! (t.readsAutomation() && t.hasSurroundAutomation());
    }

    /** Pans the first n frames of panIn (session frames from start) into the 5.1 or 7.1 master by the
        track's surround pan, and clears panIn for the next. An automated pan's gains are worked
        out every surroundStep frames of session time and go in a straight line between, so they
        are the same however the frames are split into blocks. */
    void addPanned (Buffers& buffers, const SessionState& state, const SessionTrack& t, torq::int64 start, int n)
    {
        const auto channels = state.masterChannels();

        if (! (t.readsAutomation() && t.hasSurroundAutomation()))
        {
            const auto gains = surroundGains (t.surroundPan, state.sevenOne);

            for (int ch = 0; ch < channels; ++ch)
                for (int side = 0; side < 2; ++side)
                    if (const auto g = gains[(size_t) side][(size_t) ch]; g != 0.0f)
                        buffers.master.addFrom (ch, 0, buffers.panIn, side, 0, n, g);

            buffers.panIn.clear (0, n);
            return;
        }

        constexpr torq::int64 surroundStep = 32;

        for (int i = 0; i < n;)
        {
            const auto frame = start + i;
            const auto from = (frame >= 0 ? frame / surroundStep : (frame - surroundStep + 1) / surroundStep) * surroundStep;
            const auto count = (int) torq::jmin ((torq::int64) (n - i), from + surroundStep - frame);
            const auto a = surroundGains (t.surroundPanAt (from), state.sevenOne), b = surroundGains (t.surroundPanAt (from + surroundStep), state.sevenOne);

            for (int ch = 0; ch < channels; ++ch)
            {
                for (int side = 0; side < 2; ++side)
                {
                    const auto ga = a[(size_t) side][(size_t) ch], gb = b[(size_t) side][(size_t) ch];

                    if (ga == 0.0f && gb == 0.0f)
                        continue;

                    const auto* in = buffers.panIn.getReadPointer (side, i);
                    auto* out = buffers.master.getWritePointer (ch, i);

                    for (int f = 0; f < count; ++f)
                        out[f] += in[f] * (ga + (gb - ga) * ((float) (frame + f - from) / (float) surroundStep));
                }
            }

            i += count;
        }

        buffers.panIn.clear (0, n);
    }

    /** Routes panIn into the 3D spatial renderer (as a dynamic object or 7.1.2 bed feed), stepping
        automated pans on a fixed 32-frame session-time grid so rendered audio is bit-identical
        across arbitrary host callback buffer sizes (REN-010 / BASE-002). */
    void routeSpatialSource (Buffers& buffers, const SessionState& state, const SessionTrack& t, torq::int64 atFrame, int numFrames)
    {
        const bool isObj = (t.spatialRole == SpatialRole::object);

        if (isObj && ! t.spatialObjectStereo)
        {
            // Sum L+R cleanly into channel 0 so mono 3D object tracks and buses never drop R
            auto* dstMono = buffers.panIn.getWritePointer (0);
            const auto* srcR = buffers.panIn.getReadPointer (1);
            for (int i = 0; i < numFrames; ++i)
                dstMono[i] = 0.5f * (dstMono[i] + srcR[i]);
        }

        const auto* inL = buffers.panIn.getReadPointer (0);
        const auto* inR = buffers.panIn.getReadPointer (1);

        if (! (t.readsAutomation() && t.hasSurroundAutomation()))
        {
            if (isObj)
                buffers.spatialEngine.addObjectStepped (inL, inR, t.spatialObjectStereo,
                                                        t.surroundPan, t.surroundPan,
                                                        state.spatialMonitor, t.binauralMode,
                                                        0, numFrames, 0, 1, t.id);
            else
                buffers.spatialEngine.addTrackToBedStepped (inL, inR, true,
                                                            t.surroundPan, t.surroundPan,
                                                            0, numFrames, 0, 1, t.binauralMode);

            buffers.panIn.clear (0, numFrames);
            return;
        }

        constexpr torq::int64 spatialStep = 32;

        for (int i = 0; i < numFrames;)
        {
            const auto frame = atFrame + i;
            const auto from = (frame >= 0 ? frame / spatialStep : (frame - spatialStep + 1) / spatialStep) * spatialStep;
            const auto count = (int) torq::jmin ((torq::int64) (numFrames - i), from + spatialStep - frame);
            const auto pA = t.surroundPanAt (from);
            const auto pB = t.surroundPanAt (from + spatialStep);
            const auto gridOffset = (int) (frame - from);

            if (isObj)
                buffers.spatialEngine.addObjectStepped (inL + i, inR + i, t.spatialObjectStereo,
                                                        pA, pB, state.spatialMonitor, t.binauralMode,
                                                        i, count, gridOffset, (int) spatialStep, t.id);
            else
                buffers.spatialEngine.addTrackToBedStepped (inL + i, inR + i, true,
                                                            pA, pB, i, count, gridOffset, (int) spatialStep, t.binauralMode);

            i += count;
        }

        buffers.panIn.clear (0, numFrames);
    }

    /** The keys of a track's or bus's sidechains, each held back to line up with the audio going
        into its effect, which is at start + into - the latency before the effect. */
    const std::vector<KeyAudio>& sidechainKeys (const SessionState& state, const SessionTrack& t, int into, int numFrames,
                                                Buffers& buffers, Inserts* inserts)
    {
        buffers.keyAudio.clear();

        for (auto& chain : t.sidechains)
        {
            const auto* key = state.findTrack (chain.keyTrackId);
            const auto keyOut = key != nullptr ? buffers.keys.find (key->id) : buffers.keys.end();
            const auto before = inserts->getLatencyBefore (t.id, chain.slotId);

            if (keyOut == buffers.keys.end() || before < 0
                || keyOut->second.getNumChannels() < 2 || keyOut->second.getNumSamples() < numFrames)
                continue;

            auto& lined = buffers.sidechains[chain.slotId];
            grow (lined, numFrames);
            lined.clear (0, numFrames);
            const auto behind = torq::jmax (0, aheadOf (state, *key, inserts) - (into - before));
            addHeld (buffers, { key->id, 0x80000000u | chain.slotId }, behind, keyOut->second, numFrames, lined, 0, 1.0f);
            buffers.keyAudio.push_back ({ chain.slotId, &lined });
        }

        return buffers.keyAudio;
    }

    /** A live input, placed like a clip (a mono one into both channels at monoPlace), into
        frames [0, numFrames) of out. */
    void addLive (const LiveInput& live, const torq::AudioBuffer<float>& audio, torq::AudioBuffer<float>& out, int numFrames, float monoPlace)
    {
        const auto channels = torq::jlimit (1, 2, live.numChannels);
        const auto gain = channels == 1 ? monoPlace : 1.0f;
        out.addFrom (0, 0, audio, live.firstChannel, 0, numFrames, gain);
        out.addFrom (1, 0, audio, live.firstChannel + channels - 1, 0, numFrames, gain);
    }

    /** How wide a track's sources are, for its pan law: 1 when every clip, its live input and
        its chain are mono (no instrument), else 2. Every clip counts, muted or not, so the law
        holds still as clips come and go. */
    int sourceWidth (const SessionTrack& track, const Live* live, Inserts* inserts)
    {
        if (inserts != nullptr && inserts->hasInstrument (track.id))
            return 2;

        for (auto& clip : track.clips)
            if (clip.audio != nullptr && clip.audio->getNumChannels() >= 2)
                return 2;

        if (live != nullptr)
            for (int i = 0; i < live->count; ++i)
                if (const auto& in = live->inputs[(size_t) i]; in.trackId == track.id && in.numChannels >= 2)
                    return 2;

        return 1;
    }

    /** Reads count frames of a clip from session frame from into scratch (as many channels as
        scratch has), with its fades and gain envelope; returns the channels it has there. */
    int readClip (const SessionClip& clip, torq::int64 from, int count, torq::AudioBuffer<float>& scratch, torq::AudioBuffer<float>& gains,
                  torq::AudioBuffer<float>& comp)
    {
        auto channels = torq::jmin (scratch.getNumChannels(), clip.audio->getNumChannels());

        // With its effects rendered, what they made, from the clip's start (a clip waiting for its render plays dry).
        if (const auto& rendered = clip.effects.rendered; rendered != nullptr && rendered->getNumFrames() == clip.length)
        {
            channels = torq::jmin (scratch.getNumChannels(), rendered->getNumChannels());
            rendered->read (scratch, 0, from - clip.position, count);
        }
        else if (clip.comp.empty() || clip.takes.empty())
        {
            clip.audio->read (scratch, 0, clip.offset + (from - clip.position), count);
        }
        else
        {
            if (comp.getNumChannels() < scratch.getNumChannels() || comp.getNumSamples() < count)
                comp.setSize (torq::jmax (comp.getNumChannels(), scratch.getNumChannels()), torq::jmax (comp.getNumSamples(), count), false, false, true);

            Comp::read (clip, clip.takeZeroFrame (from), count, scratch, comp);

            for (auto& t : clip.takes)
                if (t.audio != nullptr)
                    channels = torq::jmax (channels, torq::jmin (scratch.getNumChannels(), t.audio->getNumChannels()));
        }

        if (clip.fadeIn > 0 || clip.fadeOut > 0)
        {
            for (int ch = 0; ch < channels; ++ch)
            {
                auto* s = scratch.getWritePointer (ch);

                for (int i = 0; i < count; ++i)
                {
                    const auto inClip = from - clip.position + i;
                    s[i] *= FadeShapes::clipLevel (clip.fadeInShape, clip.fadeIn, clip.fadeOutShape, clip.fadeOut, inClip, clip.length);
                }
            }
        }

        // The gain envelope, read at the clip's audio frames.
        if (! clip.gainEnvelope.isEmpty())
        {
            grow (gains, count);
            auto* g = gains.getWritePointer (0);
            clip.gainEnvelope.fill (clip.offset + (from - clip.position), g, count);

            for (int i = 0; i < count; ++i)
                g[i] = torq::Decibels::decibelsToGain (g[i], -150.0f);

            for (int ch = 0; ch < channels; ++ch)
                torq::FloatVectorOperations::multiply (scratch.getWritePointer (ch), g, count);
        }

        return channels;
    }

    /** Where a source channel plays on a 5.1 or 7.1 track (width 6 or 8): mono to C, stereo to L
        and R, 5.1's surrounds on a 7.1 track to the side pair (Lss Rss), others in order. */
    int wideChannel (int sourceChannels, int channel, int width)
    {
        return sourceChannels == 1 ? 2 : width == 8 && sourceChannels == 6 && channel >= 4 ? channel + 2 : channel;
    }

    /** A frozen 5.1 or 7.1 track's audio from frame start, all out's channels (6 or 8), into
        frames [0, numFrames) of out (a file of fewer channels placed as a clip of them would be). */
    void readFrozenWide (const SessionTrack& track, torq::int64 start, torq::AudioBuffer<float>& out, int numFrames,
                         torq::AudioBuffer<float>& scratch)
    {
        out.clear (0, numFrames);
        const auto& audio = *track.frozenAudio;
        const auto from = torq::jmax ((torq::int64) 0, start), to = torq::jmin (audio.getNumFrames(), start + numFrames);

        if (to <= from)
            return;

        const auto count = (int) (to - from), channels = torq::jmin (out.getNumChannels(), audio.getNumChannels());

        if (scratch.getNumChannels() < audio.getNumChannels() || scratch.getNumSamples() < count)
            scratch.setSize (torq::jmax (8, audio.getNumChannels()), count, false, false, true);

        torq::AudioBuffer<float> part (scratch.getArrayOfWritePointers(), audio.getNumChannels(), count);
        audio.read (part, 0, from, count);

        for (int ch = 0; ch < channels; ++ch)
            out.copyFrom (wideChannel (channels, ch, out.getNumChannels()), (int) (from - start), scratch, ch, 0, count);
    }

    /** Calls heard (from, to) for each stretch of [from, to) where clip `index` of the track is
        heard. Mixing, that is all of it. Layering, a clip later in the track's list (on top)
        hides the part under it, except where the one on top fades in or out, so a crossfade
        still sounds both; muted clips hide nothing. No allocation: it runs on the audio thread. */
    template <typename Heard>
    void forEachHeard (const SessionTrack& track, size_t index, bool layered, torq::int64 from, torq::int64 to, Heard&& heard)
    {
        if (to <= from)
            return;

        if (! layered)
        {
            heard (from, to);
            return;
        }

        const auto covers = [&track, index] (torq::int64 frame, torq::int64& until, torq::int64& nextStart)
        {
            // Whether a clip above covers frame (and until where), and where the next cover starts.
            auto covered = false;
            until = frame;
            nextStart = std::numeric_limits<torq::int64>::max();

            for (auto i = index + 1; i < track.clips.size(); ++i)
            {
                const auto& above = track.clips[i];

                if (above.muted || above.audio == nullptr)
                    continue;

                const auto start = above.position + above.fadeIn, end = above.getEnd() - above.fadeOut;

                if (end <= start)
                    continue;

                if (start <= frame && frame < end)
                {
                    covered = true;
                    until = torq::jmax (until, end);
                }
                else if (start > frame)
                {
                    nextStart = torq::jmin (nextStart, start);
                }
            }

            return covered;
        };

        for (auto at = from; at < to;)
        {
            torq::int64 until = 0, nextStart = 0;

            if (covers (at, until, nextStart))
            {
                at = until;   // past this cover; another may start inside it, so look again from there
                continue;
            }

            const auto end = torq::jmin (to, nextStart);
            heard (at, end);
            at = end;
        }
    }

    /** A 5.1 or 7.1 track's clips, all out's channels (6 or 8), before its volume, into frames
        [0, numFrames) of out. */
    void renderWide (const SessionTrack& track, torq::int64 start, torq::AudioBuffer<float>& out, int numFrames,
                     torq::AudioBuffer<float>& scratch, torq::AudioBuffer<float>& gains, torq::AudioBuffer<float>& comp, bool layered)
    {
        out.clear (0, numFrames);
        const auto end = start + numFrames;

        for (size_t i = 0; i < track.clips.size(); ++i)
        {
            const auto& clip = track.clips[i];

            if (clip.audio == nullptr || clip.muted)
                continue;

            forEachHeard (track, i, layered, torq::jmax (start, clip.position), torq::jmin (end, clip.getEnd()), [&] (torq::int64 from, torq::int64 to)
            {
                const auto count = (int) (to - from);

                if (scratch.getNumChannels() < 8 || scratch.getNumSamples() < count)
                    scratch.setSize (8, count, false, false, true);

                const auto channels = torq::jmin (out.getNumChannels(), readClip (clip, from, count, scratch, gains, comp));
                const auto clipGain = torq::Decibels::decibelsToGain (clip.gainDb, -150.0f);

                for (int ch = 0; ch < channels; ++ch)
                    out.addFrom (wideChannel (channels, ch, out.getNumChannels()), (int) (from - start), scratch, ch, 0, count, clipGain);
            });
        }
    }

    /** The track's clips, placed but not yet panned (a mono clip into both channels at
        monoPlace), before its effects, pan and volume, into frames [0, numFrames) of out. */
    void renderTrack (const SessionTrack& track, torq::int64 start, torq::AudioBuffer<float>& out, int numFrames,
                      torq::AudioBuffer<float>& scratch, torq::AudioBuffer<float>& gains, torq::AudioBuffer<float>& comp, float monoPlace, bool layered)
    {
        out.clear (0, 0, numFrames);
        out.clear (1, 0, numFrames);
        const auto end = start + numFrames;

        for (size_t i = 0; i < track.clips.size(); ++i)
        {
            const auto& clip = track.clips[i];

            if (clip.audio == nullptr || clip.muted)
                continue;

            forEachHeard (track, i, layered, torq::jmax (start, clip.position), torq::jmin (end, clip.getEnd()), [&] (torq::int64 from, torq::int64 to)
            {
                const auto count = (int) (to - from);
                grow (scratch, count);
                const auto channels = torq::jmin (2, readClip (clip, from, count, scratch, gains, comp));

                const auto clipGain = torq::Decibels::decibelsToGain (clip.gainDb, -150.0f) * (channels == 1 ? monoPlace : 1.0f);
                const auto offset = (int) (from - start);
                out.addFrom (0, offset, scratch, 0, 0, count, clipGain);
                out.addFrom (1, offset, scratch, channels - 1, 0, count, clipGain);
            });
        }
    }
}

namespace
{
    /** Places track i in the mixing order after its keys, for ducking and sidechains (marks: 1
        placed, 2 a key, 4 being placed). The edits allow no loops; one here is just cut. */
    void place (const SessionState& state, Buffers& buffers, int i)
    {
        if ((buffers.marks[(size_t) i] & 5) != 0)
            return;

        buffers.marks[(size_t) i] |= 4;
        const auto& t = state.tracks[(size_t) i];

        for (size_t k = 0; k < state.tracks.size(); ++k)
        {
            const auto& other = state.tracks[k];

            if (other.isBus || other.isControl() || other.isPattern || other.id == t.id)
                continue;

            const auto isKey = (! t.isBus && t.ducking.isOn() && other.id == t.ducking.keyTrackId)
                               || std::any_of (t.sidechains.begin(), t.sidechains.end(), [&other] (auto& c) { return c.keyTrackId == other.id; });

            if (isKey)
            {
                buffers.marks[k] |= 2;
                place (state, buffers, (int) k);
            }
        }

        buffers.marks[(size_t) i] = (char) ((buffers.marks[(size_t) i] & ~4) | 1);
        buffers.order.push_back (i);
    }

    /** The tracks' places in mixing order: the session's order, but each ducked track after its
        key. Marks which tracks are keys (2) along the way. */
    void mixingOrder (const SessionState& state, Buffers& buffers)
    {
        buffers.order.clear();
        buffers.marks.assign (state.tracks.size(), 0);

        for (size_t i = 0; i < state.tracks.size(); ++i)
            place (state, buffers, (int) i);
    }

    /** The gains by which a ducked track comes down over frames [0, numFrames), from its key's
        output (two channels), into gains. */
    void duckGains (const Ducking& d, double sampleRate, Buffers::Duck& state, const torq::AudioBuffer<float>& key, float* gains, int numFrames)
    {
        if (key.getNumChannels() < 2 || key.getNumSamples() < numFrames)
        {
            torq::FloatVectorOperations::fill (gains, 1.0f, numFrames);
            return;
        }

        const auto hold = (float) std::exp (-1.0 / (0.02 * sampleRate));
        const auto attack = (float) (1.0 - std::exp (-1.0 / (d.attackMs * 0.001 * sampleRate)));
        const auto release = (float) (1.0 - std::exp (-1.0 / (d.releaseMs * 0.001 * sampleRate)));
        const auto threshold = torq::Decibels::decibelsToGain (d.thresholdDb);
        const auto* left = key.getReadPointer (0);
        const auto* right = key.getReadPointer (1);

        for (int i = 0; i < numFrames; ++i)
        {
            state.held = torq::jmax (std::abs (left[i]), std::abs (right[i]), state.held * hold);
            const auto target = state.held >= threshold ? d.amountDb : 0.0f;
            state.gainDb += (target - state.gainDb) * (target < state.gainDb ? attack : release);
            gains[i] = torq::Decibels::decibelsToGain (state.gainDb, -150.0f);
        }
    }
}

void render (const SessionState& state, torq::int64 start, torq::AudioBuffer<float>& dest, int destStart, int numFrames,
             Buffers& buffers, Inserts* inserts, const Live* live)
{
    if (numFrames <= 0 || destStart < 0 || destStart + numFrames > dest.getNumSamples())
        return;

    for (int ch = 0; ch < dest.getNumChannels(); ++ch)
        dest.clear (ch, destStart, numFrames);

    if (inserts != nullptr)
    {
        inserts->setClipNotes (live == nullptr || live->clips);
        inserts->setTiming (state.tempoMap(), live == nullptr || live->clips);
        inserts->setLoopInfo (buffers.loopFrom, buffers.loopTo);
        inserts->setPatternSource (&state, buffers.soloPatternId);
    }

    const bool loopActive = buffers.loopTo > buffers.loopFrom && start >= buffers.loopFrom && start < buffers.loopTo;
    const auto loopLen = loopActive ? (buffers.loopTo - buffers.loopFrom) : (torq::int64) 0;
    const auto foldLoop = [loopActive, loopLen, loopFrom = buffers.loopFrom] (torq::int64 f) noexcept -> torq::int64
    {
        if (! loopActive || f < loopFrom)
            return f;
        return loopFrom + ((f - loopFrom) % loopLen);
    };

    grow (buffers.track, numFrames);
    grow (buffers.automation, numFrames);
    grow (buffers.vca, numFrames);

    if (state.surround || state.spatial)
    {
        grow (buffers.panIn, numFrames);
        buffers.panIn.clear (0, numFrames);

        if (buffers.master.getNumChannels() < state.masterChannels() || buffers.master.getNumSamples() < numFrames)
            buffers.master.setSize (state.masterChannels(), numFrames, false, false, true);

        buffers.master.clear (0, numFrames);

        if (state.spatial)
        {
            if (! torq::exactlyEqual (buffers.spatialPreparedRate, state.sampleRate) || buffers.spatialPreparedBlock < numFrames)
            {
                buffers.spatialEngine.prepare (state.sampleRate, torq::jmax (numFrames, buffers.spatialPreparedBlock));
                buffers.spatialPreparedRate = state.sampleRate;
                buffers.spatialPreparedBlock = torq::jmax (numFrames, buffers.spatialPreparedBlock);
            }
            buffers.spatialEngine.beginBlock (numFrames, buffers.spatialTelemetry != nullptr);
        }
    }
    auto* pans = buffers.automation.getWritePointer (0);
    auto* volumes = buffers.automation.getWritePointer (1);
    auto* vcaVolumes = buffers.vca.getWritePointer (0);

    for (auto& bus : state.tracks)
    {
        if (bus.isBus)
        {
            auto& input = buffers.buses[bus.id];
            grow (input, numFrames);
            input.clear (0, numFrames);
        }
    }

    mixingOrder (state, buffers);

    // A key's output is silence until it is mixed (and stays so when it doesn't play).
    for (size_t i = 0; i < state.tracks.size(); ++i)
    {
        if ((buffers.marks[i] & 2) != 0)
        {
            auto& key = buffers.keys[state.tracks[i].id];
            grow (key, numFrames);
            key.clear (0, numFrames);
        }
    }

    // Tracks: into the mix and their buses.
    const auto patternSolo = state.anyPatternSolo();

    for (const auto index : buffers.order)
    {
        const auto& track = state.tracks[(size_t) index];

        if (track.isBus || track.isPattern || ! plays (state, track))
            continue;

        const auto own = latencyOf (inserts, track);
        const auto ahead = aheadOf (state, track, inserts);
        const auto fiveOne = track.isWide();   // a 5.1 or 7.1 track
        const auto width = track.wideChannels();
        const auto panAutomated = track.follows (AutomationParameter::pan) && ! fiveOne;
        const auto panWidth = fiveOne ? 2 : sourceWidth (track, live, inserts);
        const auto monoPlace = panWidth == 1 ? 1.0f : panGains (0.0f, 1).first;   // a mono clip among stereo sources: at the centre's level

        // A frozen track's audio already has its clips, pan and effects: it is the track's
        // output at start + ahead.
        if (fiveOne && (buffers.wide.getNumChannels() < 8 || buffers.wide.getNumSamples() < numFrames))
            buffers.wide.setSize (8, numFrames, false, false, true);

        // The wide track's own channels, and no more.
        auto& wideFrom = fiveOne ? buffers.wide : buffers.track;
        torq::AudioBuffer<float> wide (wideFrom.getArrayOfWritePointers(), fiveOne ? width : 2, wideFrom.getNumSamples());

        const auto playAudioClips = (live == nullptr || live->clips) && buffers.soloPatternId == 0 && ! (patternSolo && ! state.anySolo());
        const auto readOffset = track.isFrozen() ? ahead : (own + ahead);

        const auto renderClipSlice = [&] (torq::int64 pos, torq::AudioBuffer<float>& dst, int n)
        {
            if (! playAudioClips)
            {
                dst.clear (0, n);
                return;
            }
            if (track.isFrozen() && fiveOne)
                readFrozenWide (track, pos, dst, n, buffers.wideClip);
            else if (track.isFrozen())
                readFrozen (track, pos, dst, n);
            else if (fiveOne)
                renderWide (track, pos, dst, n, buffers.wideClip, buffers.clipGains, buffers.comp, state.layerClips);
            else
                renderTrack (track, pos, dst, n, buffers.clip, buffers.clipGains, buffers.comp, monoPlace, state.layerClips);
        };

        auto& targetBuf = fiveOne ? wide : buffers.track;
        const int targetCh = fiveOne ? width : 2;

        if (! loopActive)
        {
            renderClipSlice (start + readOffset, targetBuf, numFrames);
        }
        else
        {
            for (int done = 0; done < numFrames;)
            {
                const auto pos = foldLoop (start + readOffset + done);
                const auto n = (int) torq::jmin ((torq::int64) (numFrames - done), buffers.loopTo - pos);
                if (done == 0 && n == numFrames)
                {
                    renderClipSlice (pos, targetBuf, n);
                }
                else
                {
                    torq::AudioBuffer<float> sub (targetBuf.getArrayOfWritePointers(), targetCh, done, n);
                    renderClipSlice (pos, sub, n);
                }
                done += n;
            }
        }

        if (live != nullptr && live->audio != nullptr && ! track.isFrozen())
            for (int i = 0; i < live->count; ++i)
                if (const auto& in = live->inputs[(size_t) i]; in.trackId == track.id && in.numChannels > 0
                                                                && in.firstChannel + in.numChannels <= live->audio->getNumChannels())
                {
                    if (fiveOne)
                        for (int ch = 0; ch < torq::jlimit (1, 2, in.numChannels); ++ch)
                            wide.addFrom (wideChannel (torq::jlimit (1, 2, in.numChannels), ch, width), 0, *live->audio, in.firstChannel + ch, 0, numFrames);
                    else
                        addLive (in, *live->audio, buffers.track, numFrames, monoPlace);
                }

        if (inserts != nullptr && runsEffects (track) && inserts->isActive (track.id))
        {
            const auto& allKeys = sidechainKeys (state, track, own + ahead, numFrames, buffers, inserts);

            if (! loopActive)
            {
                inserts->process (track, start + own + ahead, targetBuf, numFrames, allKeys);
            }
            else
            {
                for (int done = 0; done < numFrames;)
                {
                    const auto pos = foldLoop (start + own + ahead + done);
                    const auto n = (int) torq::jmin ((torq::int64) (numFrames - done), buffers.loopTo - pos);

                    if (done == 0 && n == numFrames)
                    {
                        inserts->process (track, pos, targetBuf, n, allKeys);
                    }
                    else
                    {
                        torq::AudioBuffer<float> sub (targetBuf.getArrayOfWritePointers(), targetCh, done, n);
                        if (allKeys.empty())
                        {
                            inserts->process (track, pos, sub, n, allKeys);
                        }
                        else
                        {
                            std::vector<torq::AudioBuffer<float>> keyViews;
                            std::vector<KeyAudio> subKeys;
                            keyViews.reserve (allKeys.size());
                            subKeys.reserve (allKeys.size());
                            for (const auto& k : allKeys)
                            {
                                if (k.audio != nullptr && k.audio->getNumChannels() >= 2 && done + n <= k.audio->getNumSamples())
                                {
                                    keyViews.emplace_back (const_cast<float**> (k.audio->getArrayOfReadPointers()), 2, done, n);
                                    subKeys.push_back ({ k.slotId, &keyViews.back() });
                                }
                            }
                            inserts->process (track, pos, sub, n, subKeys);
                        }
                    }

                    // Fire clean note-offs at this track's exact PDC-compensated loop boundary
                    // (never late into pass 2, and never resetting downstream bus effect tails).
                    if (pos + n >= buffers.loopTo)
                        inserts->endHeldNotes (track.id);

                    done += n;
                }
            }
        }

        if (track.invertPolarity)
            for (int ch = 0; ch < (fiveOne ? width : 2); ++ch)
            {
                auto& b = fiveOne ? wide : buffers.track;
                torq::FloatVectorOperations::negate (b.getWritePointer (ch), b.getReadPointer (ch), numFrames);
            }

        // A 5.1 or 7.1 track: folded down into the track buffer for all it feeds but a surround
        // master, its volume and ducking applied to both.
        if (fiveOne)
            Surround::foldDown (wide.getArrayOfReadPointers(), width, buffers.track.getWritePointer (0), buffers.track.getWritePointer (1), numFrames);

        // The pan, after the effects, so an instrument's output and what a stereo effect spreads
        // follow it: mono sources with the constant-power law, stereo ones by balance. The output
        // here is the audio at start + ahead, so that is where the envelope is read. A frozen
        // track's audio was panned when it was frozen.
        if (! fiveOne && ! track.isFrozen())
        {
            auto* left = buffers.track.getWritePointer (0);
            auto* right = buffers.track.getWritePointer (1);

            if (panAutomated)
            {
                track.panEnvelope.fill (start + ahead, pans, numFrames);

                for (int i = 0; i < numFrames; ++i)
                {
                    const auto [l, r] = panGains (pans[i], panWidth);
                    left[i] *= l;
                    right[i] *= r;
                }
            }
            else if (const auto [l, r] = panGains (track.pan, panWidth); ! torq::exactlyEqual (l, 1.0f) || ! torq::exactlyEqual (r, 1.0f))
            {
                torq::FloatVectorOperations::multiply (left, l, numFrames);
                torq::FloatVectorOperations::multiply (right, r, numFrames);
            }
        }

        const auto applyGains = [&] (const float* gains)
        {
            for (int ch = 0; ch < 2; ++ch)
                torq::FloatVectorOperations::multiply (buffers.track.getWritePointer (ch), gains, numFrames);

            if (fiveOne)
                for (int ch = 0; ch < width; ++ch)
                    torq::FloatVectorOperations::multiply (wide.getWritePointer (ch), gains, numFrames);
        };

        // The track's output is now the audio at start + ahead.
        const auto send = [&] (const SessionSend& s, float volume)
        {
            const auto* bus = state.findTrack (s.busId);

            if (bus == nullptr || ! bus->takesBusInput() || ! plays (state, *bus))
                return;

            const auto gain = torq::Decibels::decibelsToGain (s.gainDb, -150.0f) * (s.preFader ? 1.0f : volume);
            addHeld (buffers, { track.id, bus->id }, ahead - pathLatency (state, *bus, inserts), buffers.track, numFrames,
                     buffers.buses[bus->id], 0, gain);
        };

        // A VCA fader's volume is added to the track's, in dB.
        const auto* vca = state.vcaOf (track);
        const auto vcaAutomated = vca != nullptr && vca->follows (AutomationParameter::volume);
        auto volume = torq::Decibels::decibelsToGain (track.gainDb + (vca != nullptr ? vca->gainDb : 0.0f), -150.0f);
        const auto volumeAutomated = track.follows (AutomationParameter::volume) || vcaAutomated;
        const auto* key = track.ducking.isOn() ? state.findTrack (track.ducking.keyTrackId) : nullptr;
        const auto keyIt = (key != nullptr && ! key->isBus && ! key->isControl() && ! key->isPattern)
                               ? buffers.keys.find (key->id)
                               : buffers.keys.end();
        const auto ducked = keyIt != buffers.keys.end()
                         && keyIt->second.getNumChannels() >= 2
                         && keyIt->second.getNumSamples() >= numFrames;

        // Pre-fader sends take the signal before the envelope and the ducking, which then act in place.
        if (volumeAutomated || ducked)
            for (auto& s : track.sends)
                if (s.preFader)
                    send (s, 1.0f);

        if (volumeAutomated)
        {
            if (track.follows (AutomationParameter::volume))
                track.volumeEnvelope.fill (start + ahead, volumes, numFrames);
            else
                torq::FloatVectorOperations::fill (volumes, track.gainDb, numFrames);

            if (vca != nullptr)
                addVca (*vca, start + ahead, volumes, vcaVolumes, numFrames);

            for (int i = 0; i < numFrames; ++i)
                volumes[i] = torq::Decibels::decibelsToGain (volumes[i], -150.0f);

            applyGains (volumes);
            volume = 1.0f;
        }

        if (ducked)
        {
            // The key as it was at this track's time: held back by how much further ahead it is
            // read than this track.
            const auto& keyOut = keyIt->second;
            const auto behind = aheadOf (state, *key, inserts) - ahead;
            const torq::AudioBuffer<float>* lined = &keyOut;
            grow (buffers.duckGains, numFrames);

            if (behind > 0)
            {
                grow (buffers.keyHeld, numFrames);
                buffers.keyHeld.clear (0, numFrames);
                addHeld (buffers, { key->id, track.id }, behind, keyOut, numFrames, buffers.keyHeld, 0, 1.0f);
                lined = &buffers.keyHeld;
            }

            auto* gains = buffers.duckGains.getWritePointer (0);
            duckGains (track.ducking, state.sampleRate, buffers.ducks[track.id], *lined, gains, numFrames);
            applyGains (gains);
        }

        // Its folder's volume scales what it sends on after its own.
        if (const auto folder = state.folderGain (track); ! torq::exactlyEqual (folder, 1.0f))
            volume *= folder;

        if (buffers.levels != nullptr)
            buffers.levels->raise ((int) (&track - state.tracks.data()), peakOf (buffers.track, 0, numFrames) * volume,
                                   peakOf (buffers.track, 1, numFrames) * volume);

        // What a track ducking under this one listens to: its output after its volume.
        if ((buffers.marks[(size_t) index] & 2) != 0)
        {
            auto& keyOut = buffers.keys[track.id];

            for (int ch = 0; ch < 2; ++ch)
                keyOut.copyFrom (ch, 0, buffers.track.getReadPointer (ch), numFrames, volume);
        }

        // Its output: the mix, or a bus in its place (nothing when that bus doesn't play).
        if (const auto* bus = outputBus (state, track))
        {
            if (plays (state, *bus))
                addHeld (buffers, { track.id, 0 }, ahead - pathLatency (state, *bus, inserts), buffers.track, numFrames,
                         buffers.buses[bus->id], 0, volume);
        }
        else if (state.spatial && track.deviceOutput < 0)
        {
            const auto held = ahead - mixLatency (state, inserts);
            const auto atFrame = start + ahead - held;

            if (fiveOne)
            {
                // Wide 5.1/7.1 tracks map directly into the 7.1.2 spatial bed using a dedicated
                // non-aliasing staging buffer (spatialBedIn) so addHeld's internal buffers.wideHeld
                // scratch never aliases dest under latency compensation (REN-011).
                if (buffers.spatialBedIn.getNumChannels() < Surround::sevenOneTwoChannels || buffers.spatialBedIn.getNumSamples() < numFrames)
                    buffers.spatialBedIn.setSize (Surround::sevenOneTwoChannels, numFrames, false, false, true);
                buffers.spatialBedIn.clear (0, numFrames);
                static constexpr int fiveInto712[]  { 0, 1, 2, 3, 4, 5 };
                static constexpr int sevenInto712[] { 0, 1, 2, 3, 6, 7, 4, 5 };   // WAV 7.1 (Lrs,Rrs,Lss,Rss) -> 7.1.2 (Lss,Rss,Lrs,Rrs)
                addHeld (buffers, { track.id, 0 }, held, wide, numFrames, buffers.spatialBedIn, 0, volume, 0, width,
                         width == 8 ? sevenInto712 : fiveInto712);
                buffers.spatialEngine.addBed712 (buffers.spatialBedIn.getArrayOfReadPointers(), numFrames, track.binauralMode);
            }
            else
            {
                buffers.panIn.clear (0, numFrames);
                addHeld (buffers, { track.id, 0 }, held, buffers.track, numFrames, buffers.panIn, 0, volume);
                routeSpatialSource (buffers, state, track, atFrame, numFrames);
            }
        }
        else if (state.surround && track.deviceOutput < 0)
        {
            const auto held = ahead - mixLatency (state, inserts);   // to the master's input

            // A 5.1 or 7.1 track's channels go to their own: a 5.1 track's surrounds to a 7.1
            // master's sides, a 7.1 track's rears and sides both to a 5.1 master's surrounds at
            // -3 dB. As it starts, a pan is left to L and right to R: straight there, as in a stereo master.
            if (fiveOne)
            {
                static constexpr int fiveIntoSeven[] { 0, 1, 2, 3, 6, 7 }, sevenIntoFive[] { 0, 1, 2, 3, 4, 5, 4, 5 };
                static constexpr float sevenIntoFiveGains[] { 1.0f, 1.0f, 1.0f, 1.0f, Surround::foldGain, Surround::foldGain,
                                                              Surround::foldGain, Surround::foldGain };
                const auto fiveToSeven = width == 6 && state.sevenOne, sevenToFive = width == 8 && ! state.sevenOne;
                addHeld (buffers, { track.id, 0 }, held, wide, numFrames, buffers.master, 0, volume, 0, width,
                         fiveToSeven ? fiveIntoSeven : sevenToFive ? sevenIntoFive : nullptr, sevenToFive ? sevenIntoFiveGains : nullptr);
            }
            else if (plainSurround (track))
            {
                addHeld (buffers, { track.id, 0 }, held, buffers.track, numFrames, buffers.master, 0, volume);
            }
            else
            {
                addHeld (buffers, { track.id, 0 }, held, buffers.track, numFrames, buffers.panIn, 0, volume);
                addPanned (buffers, state, track, start + ahead - held, numFrames);
            }
        }
        else if (const auto channel = outputChannel (track, dest, buffers); channel >= 0)
        {
            addHeld (buffers, { track.id, 0 }, ahead - (track.deviceOutput < 0 ? mixLatency (state, inserts) : 0), buffers.track, numFrames,
                     dest, destStart, volume, channel);
        }

        for (auto& s : track.sends)
            if (! ((volumeAutomated || ducked) && s.preFader))
                send (s, volume);
    }

    // Buses, each before all buses it plays or sends into: their input is the audio at start +
    // pathLatency, so their effects bring it to start + outAhead, and each outgoing path (output
    // and sends) is held back by what it lacks to stay sample-aligned.
    buffers.busOrder.clear();

    for (size_t i = 0; i < state.tracks.size(); ++i)
        if (state.tracks[i].takesBusInput())
            buffers.busOrder.emplace_back (-depthOf (state, state.tracks[i]), (int) i);

    std::sort (buffers.busOrder.begin(), buffers.busOrder.end());

    for (const auto [negativeDepth, busIndex] : buffers.busOrder)
    {
        torq::ignoreUnused (negativeDepth);
        const auto& bus = state.tracks[(size_t) busIndex];

        if (! plays (state, bus))
            continue;

        auto& input = buffers.buses[bus.id];

        // Its output is the audio at outAt (start + outAhead), where its pan and volume envelopes
        // are read: its input's read-ahead less its own insert latency.
        const auto inAhead = pathLatency (state, bus, inserts);
        const auto outAhead = inAhead - latencyOf (inserts, bus.id);
        const auto outAt = foldLoop (start + outAhead);

        if (inserts != nullptr && inserts->isActive (bus.id))
            inserts->process (bus, foldLoop (start + inAhead), input, numFrames,
                              sidechainKeys (state, bus, inAhead, numFrames, buffers, inserts));

        if (bus.invertPolarity)
            for (int ch = 0; ch < 2; ++ch)
                torq::FloatVectorOperations::negate (input.getWritePointer (ch), input.getReadPointer (ch), numFrames);

        const auto sendBus = [&] (const SessionSend& s, const torq::AudioBuffer<float>& src, float vol, const float* weights)
        {
            const auto* destBus = state.findTrack (s.busId);

            if (destBus == nullptr || ! destBus->takesBusInput() || destBus->id == bus.id || ! plays (state, *destBus))
                return;

            const auto gain = torq::Decibels::decibelsToGain (s.gainDb, -150.0f) * (s.preFader ? 1.0f : vol);
            const auto hold = torq::jmax (0, outAhead - pathLatency (state, *destBus, inserts));
            addHeld (buffers, { bus.id, destBus->id }, hold, src, numFrames, buffers.buses[destBus->id], 0, gain, 0, 2, nullptr, weights);
        };

        const auto* vca = state.vcaOf (bus);
        const auto panAutomated = bus.follows (AutomationParameter::pan);
        const auto volumeAutomated = bus.follows (AutomationParameter::volume) || (vca != nullptr && vca->follows (AutomationParameter::volume));
        const auto folder = state.folderGain (bus);

        const auto [panL, panR] = panAutomated ? std::pair { 1.0f, 1.0f } : panGains (bus.pan, 2);
        const float panPair[2] { panL, panR };
        const float* panWeights = (! torq::exactlyEqual (panL, 1.0f) || ! torq::exactlyEqual (panR, 1.0f)) ? panPair : nullptr;

        // Primary output target and hold-back frames (non-zero when a downstream bus send
        // requires more read-ahead than the primary output path).
        const auto* next = outputBus (state, bus);
        const auto channel = next == nullptr ? outputChannel (bus, dest, buffers) : -1;
        auto* out = next != nullptr ? (plays (state, *next) ? &buffers.buses[next->id] : nullptr)
                                    : (channel >= 0 ? &dest : nullptr);
        auto outStart = next != nullptr ? 0 : destStart;
        auto outChannel = next != nullptr ? 0 : torq::jmax (0, channel);
        const auto outHold = next != nullptr ? torq::jmax (0, outAhead - pathLatency (state, *next, inserts))
                                             : torq::jmax (0, outAhead - (bus.deviceOutput < 0 ? mixLatency (state, inserts) : 0));

        const auto toSpatial = next == nullptr && state.spatial && out == &dest && bus.deviceOutput < 0;
        const auto toMaster = next == nullptr && state.surround && out == &dest && bus.deviceOutput < 0;
        const auto panned = toMaster && ! plainSurround (bus);

        if (toSpatial)
        {
            buffers.panIn.clear (0, numFrames);
            out = &buffers.panIn;
            outStart = outChannel = 0;
        }
        else if (toMaster)
        {
            if (panned)
                buffers.panIn.clear (0, numFrames);

            out = panned ? &buffers.panIn : &buffers.master;
            outStart = outChannel = 0;
        }

        if (! panAutomated && ! volumeAutomated)
        {
            const auto volume = torq::Decibels::decibelsToGain (bus.gainDb + (vca != nullptr ? vca->gainDb : 0.0f), -150.0f) * folder;

            if (out != nullptr)
                addHeld (buffers, { bus.id, 0 }, outHold, input, numFrames, *out, outStart, volume, outChannel, 2, nullptr, panWeights);

            if (buffers.levels != nullptr)
                buffers.levels->raise (busIndex, peakOf (input, 0, numFrames) * (volume * panL), peakOf (input, 1, numFrames) * (volume * panR));

            if (panned)
                addPanned (buffers, state, bus, start + outAhead - outHold, numFrames);

            if (toSpatial)
                routeSpatialSource (buffers, state, bus, start + outAhead - outHold, numFrames);

            for (auto& s : bus.sends)
                sendBus (s, input, volume, panWeights);

            continue;
        }

        for (auto [parameter, values] : { std::pair { AutomationParameter::volume, volumes }, std::pair { AutomationParameter::pan, pans } })
        {
            if (bus.follows (parameter))
                bus.envelope (parameter).fill (outAt, values, numFrames);
            else
                torq::FloatVectorOperations::fill (values, parameter == AutomationParameter::volume ? bus.gainDb : bus.pan, numFrames);
        }

        if (vca != nullptr)
            addVca (*vca, outAt, volumes, vcaVolumes, numFrames);

        // Pre-fader bus sends tap after effects, polarity and pan, and before volume/VCA/folder.
        const auto hasPreFader = std::any_of (bus.sends.begin(), bus.sends.end(), [] (auto& s) { return s.preFader; });

        if (hasPreFader)
        {
            if (panAutomated)
            {
                const auto* inL = input.getReadPointer (0);
                const auto* inR = input.getReadPointer (1);
                auto* preL = buffers.track.getWritePointer (0);
                auto* preR = buffers.track.getWritePointer (1);

                for (int i = 0; i < numFrames; ++i)
                {
                    const auto [l, r] = panGains (pans[i], 2);
                    preL[i] = inL[i] * l;
                    preR[i] = inR[i] * r;
                }

                for (auto& s : bus.sends)
                    if (s.preFader)
                        sendBus (s, buffers.track, 1.0f, nullptr);
            }
            else
            {
                for (auto& s : bus.sends)
                    if (s.preFader)
                        sendBus (s, input, 1.0f, panWeights);
            }
        }

        auto* inLeft = input.getWritePointer (0);
        auto* inRight = input.getWritePointer (1);
        const auto directOut = out != nullptr && outHold == 0
                            && outChannel >= 0 && outChannel + 1 < out->getNumChannels()
                            && outStart >= 0 && outStart + numFrames <= out->getNumSamples();
        auto* outLeft = directOut ? out->getWritePointer (outChannel, outStart) : nullptr;
        auto* outRight = directOut ? out->getWritePointer (outChannel + 1, outStart) : nullptr;
        auto peakLeft = 0.0f, peakRight = 0.0f;

        for (int i = 0; i < numFrames; ++i)
        {
            const auto vol = torq::Decibels::decibelsToGain (volumes[i], -150.0f) * folder;
            const auto [left, right] = panGains (pans[i], 2);
            const auto gl = vol * left, gr = vol * right;
            const auto sl = inLeft[i], sr = inRight[i];

            if (outLeft != nullptr)
            {
                outLeft[i] += sl * gl;
                outRight[i] += sr * gr;
            }

            inLeft[i] = sl * gl;
            inRight[i] = sr * gr;
            peakLeft = torq::jmax (peakLeft, std::abs (inLeft[i]));
            peakRight = torq::jmax (peakRight, std::abs (inRight[i]));
        }

        if (out != nullptr && ! directOut)
            addHeld (buffers, { bus.id, 0 }, outHold, input, numFrames, *out, outStart, 1.0f, outChannel);

        if (buffers.levels != nullptr)
            buffers.levels->raise (busIndex, peakLeft, peakRight);

        if (panned)
            addPanned (buffers, state, bus, start + outAhead - outHold, numFrames);

        if (toSpatial)
            routeSpatialSource (buffers, state, bus, start + outAhead - outHold, numFrames);

        for (auto& s : bus.sends)
            if (! s.preFader)
                sendBus (s, input, 1.0f, nullptr);
    }

    if (state.spatial)
        buffers.spatialEngine.finishBlock (buffers.master, state.spatialMonitor, numFrames, nullptr);

    // The master: the mix (or the 5.1, 7.1, or 3D spatial master's channels) through its effects, then its volume.
    const bool usesMasterBuf = state.surround || state.spatial;
    float masterStaticGain = 1.0f;
    const float* masterGainCurve = nullptr;
    bool masterMuted = false;
    bool masterInvertPolarity = false;

    if (const auto* master = state.findMaster())
    {
        const int mixChannels = usesMasterBuf ? torq::jmin (state.masterChannels(), buffers.master.getNumChannels())
                                              : torq::jmin (2, dest.getNumChannels());

        if (mixChannels > 0)
        {
            const auto latency = mixLatency (state, inserts);
            torq::AudioBuffer<float> mix (usesMasterBuf ? buffers.master.getArrayOfWritePointers() : dest.getArrayOfWritePointers(),
                                          mixChannels, usesMasterBuf ? 0 : destStart, numFrames);

            if (inserts != nullptr && inserts->isActive (master->id))
                inserts->process (*master, start + latency, mix, numFrames, sidechainKeys (state, *master, latency, numFrames, buffers, inserts));

            if (master->invertPolarity)
            {
                masterInvertPolarity = true;
                for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                    torq::FloatVectorOperations::negate (mix.getWritePointer (ch), mix.getReadPointer (ch), numFrames);
            }

            if (master->mute)
            {
                masterMuted = true;
                mix.clear();
            }
            else if (master->follows (AutomationParameter::volume))
            {
                master->volumeEnvelope.fill (start, volumes, numFrames);

                for (int i = 0; i < numFrames; ++i)
                    volumes[i] = torq::Decibels::decibelsToGain (volumes[i], -150.0f);

                for (int ch = 0; ch < mix.getNumChannels(); ++ch)
                    torq::FloatVectorOperations::multiply (mix.getWritePointer (ch), volumes, numFrames);

                masterGainCurve = volumes;
            }
            else if (! torq::exactlyEqual (master->gainDb, 0.0f))
            {
                masterStaticGain = torq::Decibels::decibelsToGain (master->gainDb, -150.0f);
                mix.applyGain (masterStaticGain);
            }

            if (buffers.levels != nullptr)
                buffers.levels->raise ((int) (master - state.tracks.data()), peakOf (mix, 0, numFrames), peakOf (mix, 1, numFrames));
        }
    }

    // A 5.1, 7.1, or 3D spatial master: metered, then L and R to the mix, and the rest to their channels, or folded down.
    if (usesMasterBuf)
    {
        const auto first = buffers.surroundChannel;
        const auto channels = state.masterChannels();
        const int hardwareCh = channels <= 2
            ? torq::jmin (channels, dest.getNumChannels())
            : (first >= 0 && first + channels - 2 <= dest.getNumChannels() ? channels : 2);

        if (state.spatial && buffers.spatialTelemetry != nullptr)
            buffers.spatialEngine.publishTelemetry (buffers.master, state.spatialMonitor, numFrames,
                                                    buffers.spatialTelemetry, hardwareCh,
                                                    masterStaticGain, masterGainCurve,
                                                    masterMuted, masterInvertPolarity);

        if (buffers.levels != nullptr)
            for (int ch = 0; ch < torq::jmin (Surround::maxPlayedChannels, channels); ++ch)
                buffers.levels->raiseMaster (ch, peakOf (buffers.master, ch, numFrames));

        if (channels <= 2)
        {
            for (int ch = 0; ch < torq::jmin (channels, dest.getNumChannels()); ++ch)
                dest.addFrom (ch, destStart, buffers.master, ch, 0, numFrames);
        }
        else if (first >= 0 && first + channels - 2 <= dest.getNumChannels())
        {
            for (int ch = 0; ch < channels; ++ch)
                dest.addFrom (ch < 2 ? ch : first + ch - 2, destStart, buffers.master, ch, 0, numFrames);
        }
        else if (dest.getNumChannels() >= 2)
        {
            Surround::foldDown (buffers.master.getArrayOfReadPointers(), state.masterLayout(), dest.getWritePointer (0, destStart),
                                dest.getWritePointer (1, destStart), numFrames);
        }
    }
}

std::map<torq::uint32, int> wideChannels (const SessionState& state)
{
    std::map<torq::uint32, int> wide;

    for (auto& t : state.tracks)
        if (t.isWide() && ! t.isFrozen())
            wide[t.id] = t.wideChannels();

    if (const auto* master = state.findMaster(); master != nullptr && (state.surround || (state.spatial && state.masterChannels() > 2)))
        wide[master->id] = state.masterChannels();

    return wide;
}

void prime (const SessionState& state, torq::int64 start, Buffers& buffers, Inserts& inserts)
{
    const auto savedLoopFrom = std::exchange (buffers.loopFrom, (torq::int64) 0);
    const auto savedLoopTo   = std::exchange (buffers.loopTo,   (torq::int64) 0);

    for (auto& track : state.tracks)
        inserts.reset (track.id);

    for (auto& [path, delay] : buffers.delays)
    {
        delay.ring.clear();
        delay.write = 0;
    }

    buffers.ducks.clear();

    // The longest path: a track's own latency plus that of the buses it feeds (through outputs
    // and bus-to-bus sends), or any active bus's full path latency.
    int longest = 0;

    for (auto& track : state.tracks)
    {
        if (! plays (state, track))
            continue;

        if (! track.isBus)
            longest = torq::jmax (longest, latencyOf (&inserts, track) + aheadOf (state, track, &inserts));
        else if (track.takesBusInput())
            longest = torq::jmax (longest, pathLatency (state, track, &inserts));
    }

    const auto chunk = torq::jmax (1, buffers.discard.getNumSamples());

    for (int done = 0; done < longest;)
    {
        const auto n = torq::jmin (chunk, longest - done);
        grow (buffers.discard, n);
        render (state, start - longest + done, buffers.discard, 0, n, buffers, &inserts);
        done += n;
    }

    buffers.loopFrom = savedLoopFrom;
    buffers.loopTo   = savedLoopTo;
}
}
