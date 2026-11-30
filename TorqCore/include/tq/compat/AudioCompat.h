#pragma once

#include "tq/compat/CoreCompat.h"
#include "tq/compat/EventsCompat.h"
#include "tq/AudioBuffer.h"
#include "tq/AudioDeviceManager.h"
#include "tq/AudioDevices.h"
#include "tq/AudioFormats.h"
#include "tq/DspExtras.h"
#include "tq/Fft.h"
#include "tq/Midi.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace tq
{
    //==========================================================================
    /** Clean-room AudioChannelSet (mono, stereo, LCR, quad, 5.1, 7.1, discrete). */
    class AudioChannelSet
    {
    public:
        enum ChannelType
        {
            unknown = 0,
            left, right, centre, LFE,
            leftSurround, rightSurround,
            leftCentre, rightCentre,
            centreSurround,
            leftSurroundSide, rightSurroundSide,
            topMiddle, topFrontLeft, topFrontCentre, topFrontRight,
            topRearLeft, topRearCentre, topRearRight,
            discreteChannel0 = 256
        };

        AudioChannelSet() = default;

        static AudioChannelSet disabled() { return {}; }
        static AudioChannelSet mono()     { return channelSetWithChannels ({ centre }); }
        static AudioChannelSet stereo()   { return channelSetWithChannels ({ left, right }); }
        static AudioChannelSet createLCR() { return channelSetWithChannels ({ left, right, centre }); }
        static AudioChannelSet quadraphonic() { return channelSetWithChannels ({ left, right, leftSurround, rightSurround }); }
        static AudioChannelSet create5point1() { return channelSetWithChannels ({ left, right, centre, LFE, leftSurround, rightSurround }); }
        static AudioChannelSet create7point1() { return channelSetWithChannels ({ left, right, centre, LFE, leftSurround, rightSurround, leftSurroundSide, rightSurroundSide }); }

        static AudioChannelSet discreteChannels (int n)
        {
            AudioChannelSet s;
            for (int i = 0; i < n; ++i) s.channels.add (static_cast<ChannelType> (discreteChannel0 + i));
            return s;
        }

        static AudioChannelSet canonicalChannelSet (int n)
        {
            switch (n)
            {
                case 0: return disabled();
                case 1: return mono();
                case 2: return stereo();
                case 3: return createLCR();
                case 4: return quadraphonic();
                case 6: return create5point1();
                case 8: return create7point1();
                default: return discreteChannels (n);
            }
        }

        static AudioChannelSet channelSetWithChannels (const Array<ChannelType>& types)
        {
            AudioChannelSet s;
            s.channels = types;
            return s;
        }

        [[nodiscard]] int size() const noexcept        { return channels.size(); }
        [[nodiscard]] bool isDisabled() const noexcept { return channels.isEmpty(); }
        [[nodiscard]] const Array<ChannelType>& getChannelTypes() const noexcept { return channels; }
        [[nodiscard]] ChannelType getTypeOfChannel (int idx) const noexcept { return channels[idx]; }
        [[nodiscard]] int getChannelIndexForType (ChannelType t) const noexcept { return channels.indexOf (t); }
        bool operator== (const AudioChannelSet& o) const { return channels == o.channels; }
        bool operator!= (const AudioChannelSet& o) const { return channels != o.channels; }

    private:
        Array<ChannelType> channels;
    };

    //==========================================================================
    /** Clean-room AudioSource / PositionableAudioSource / AudioTransportSource / ResamplingAudioSource. */
    struct AudioSourceChannelInfo
    {
        AudioSourceChannelInfo() = default;
        AudioSourceChannelInfo (AudioBuffer<float>* b, int start, int count) noexcept
            : buffer (b), startSample (start), numSamples (count) {}
        explicit AudioSourceChannelInfo (AudioBuffer<float>& b) noexcept
            : buffer (&b), startSample (0), numSamples (b.getNumSamples()) {}

        AudioBuffer<float>* buffer = nullptr;
        int startSample = 0;
        int numSamples = 0;

        void clearActiveBufferRegion() const
        {
            if (buffer) buffer->clear (startSample, numSamples);
        }
    };

    class AudioSource
    {
    public:
        virtual ~AudioSource() = default;
        virtual void prepareToPlay (int samplesPerBlockExpected, double sampleRate) = 0;
        virtual void releaseResources() = 0;
        virtual void getNextAudioBlock (const AudioSourceChannelInfo& bufferToFill) = 0;
    };

    class PositionableAudioSource : public AudioSource
    {
    public:
        virtual void setNextReadPosition (int64 newPosition) = 0;
        virtual int64 getNextReadPosition() const = 0;
        virtual int64 getTotalLength() const = 0;
        virtual bool isLooping() const = 0;
        virtual void setLooping (bool) {}
    };

    /** Clean-room ResamplingAudioSource backed by tq::LagrangeInterpolator. */
    class ResamplingAudioSource : public AudioSource
    {
    public:
        ResamplingAudioSource (AudioSource* input, bool deleteInputWhenDeleted, int numCh = 2)
            : source (input), ownsSource (deleteInputWhenDeleted), numChannels (jmax (1, numCh))
        {
            interps.resize (static_cast<size_t> (numChannels));
        }

        ~ResamplingAudioSource() override { if (ownsSource) delete source; }

        void setResamplingRatio (double ratio) noexcept { resamplingRatio = jmax (0.01, ratio); }
        [[nodiscard]] double getResamplingRatio() const noexcept { return resamplingRatio; }
        void flushBuffers() { for (auto& r : interps) r.reset(); }

        void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override
        {
            flushBuffers();
            inBuf.setSize (numChannels, jmax (64, static_cast<int> (std::ceil (samplesPerBlockExpected * resamplingRatio)) + 32));
            if (source) source->prepareToPlay (samplesPerBlockExpected, sampleRate);
        }

        void releaseResources() override { if (source) source->releaseResources(); }

        void getNextAudioBlock (const AudioSourceChannelInfo& info) override
        {
            if (! source || ! info.buffer || info.numSamples <= 0) { info.clearActiveBufferRegion(); return; }
            if (approximatelyEqual (resamplingRatio, 1.0, 1e-7))
            {
                source->getNextAudioBlock (info);
                return;
            }
            const int needed = jmax (1, static_cast<int> (std::ceil (info.numSamples * resamplingRatio)) + 8);
            if (inBuf.getNumSamples() < needed || inBuf.getNumChannels() < info.buffer->getNumChannels())
                inBuf.setSize (info.buffer->getNumChannels(), needed);
            AudioSourceChannelInfo sub (&inBuf, 0, needed);
            source->getNextAudioBlock (sub);
            const int chs = jmin (info.buffer->getNumChannels(), static_cast<int> (interps.size()));
            for (int c = 0; c < chs; ++c)
                interps[static_cast<size_t> (c)].process (resamplingRatio, inBuf.getReadPointer (c),
                                                          info.buffer->getWritePointer (c, info.startSample), info.numSamples);
        }

    private:
        AudioSource* source = nullptr;
        bool ownsSource = false;
        int numChannels = 2;
        double resamplingRatio = 1.0;
        AudioBuffer<float> inBuf;
        std::vector<LagrangeInterpolator> interps;
    };

    /** Clean-room AudioTransportSource (play/stop/seek/gain/resampling). */
    class AudioTransportSource : public PositionableAudioSource, public ChangeBroadcaster
    {
    public:
        void setSource (PositionableAudioSource* newSource, int = 0, void* = nullptr, double sourceSampleRate = 0.0, int maxCh = 2)
        {
            stop();
            source = newSource;
            srcRate = sourceSampleRate > 0.0 ? sourceSampleRate : deviceRate;
            numCh = jmax (1, maxCh);
            if (source && deviceRate > 0.0)
                source->prepareToPlay (blockSize, srcRate);
        }

        void start() { if (! playing.exchange (true)) sendChangeMessage(); }
        void stop()  { if (playing.exchange (false)) sendChangeMessage(); }
        [[nodiscard]] bool isPlaying() const noexcept { return playing.load(); }
        void setGain (float g) noexcept { gain = g; }
        [[nodiscard]] float getGain() const noexcept { return gain; }

        void setPosition (double seconds) { if (source && srcRate > 0.0) source->setNextReadPosition (static_cast<int64> (seconds * srcRate)); }
        [[nodiscard]] double getCurrentPosition() const { return (source && srcRate > 0.0) ? static_cast<double> (source->getNextReadPosition()) / srcRate : 0.0; }
        [[nodiscard]] double getLengthInSeconds() const { return (source && srcRate > 0.0) ? static_cast<double> (source->getTotalLength()) / srcRate : 0.0; }
        [[nodiscard]] bool hasStreamFinished() const noexcept { return streamFinished.load(); }

        void setNextReadPosition (int64 pos) override { if (source) source->setNextReadPosition (pos); }
        int64 getNextReadPosition() const override    { return source ? source->getNextReadPosition() : 0; }
        int64 getTotalLength() const override         { return source ? source->getTotalLength() : 0; }
        bool isLooping() const override               { return source && source->isLooping(); }

        void prepareToPlay (int samplesPerBlockExpected, double sr) override
        {
            blockSize = samplesPerBlockExpected;
            deviceRate = sr > 0.0 ? sr : 48000.0;
            if (source) source->prepareToPlay (samplesPerBlockExpected, srcRate > 0.0 ? srcRate : deviceRate);
        }

        void releaseResources() override { if (source) source->releaseResources(); }

        void getNextAudioBlock (const AudioSourceChannelInfo& info) override
        {
            if (! source || ! playing.load())
            {
                info.clearActiveBufferRegion();
                return;
            }
            source->getNextAudioBlock (info);
            if (info.buffer && gain != 1.0f)
                info.buffer->applyGain (info.startSample, info.numSamples, gain);
            if (! source->isLooping() && source->getNextReadPosition() >= source->getTotalLength())
            {
                streamFinished.store (true);
                stop();
            }
        }

    private:
        PositionableAudioSource* source = nullptr;
        double srcRate = 48000.0, deviceRate = 48000.0;
        int blockSize = 512, numCh = 2;
        float gain = 1.0f;
        std::atomic<bool> playing { false };
        std::atomic<bool> streamFinished { false };
    };

    using Reverb = SchroederReverb;
}
