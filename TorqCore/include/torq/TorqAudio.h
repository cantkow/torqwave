#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqIo.h"
#include "torq/TorqEvents.h"
#include "tq/AudioBuffer.h"
#include "tq/AudioDeviceManager.h"
#include "tq/AudioDevices.h"
#include "tq/AudioFormats.h"
#include "tq/DspExtras.h"
#include "tq/Fft.h"
#include "tq/Midi.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace torq
{
    using tq::AudioBuffer;
    using tq::MidiMessage;
    using tq::MidiBuffer;
    using tq::LagrangeInterpolator;
    using tq::SmoothedValue;
    using tq::MidiMessageCollector;
    using Reverb = tq::SchroederReverb;

    /** Clean-room MIDI message sequence with matched note-on/note-off pairs. */
    class MidiMessageSequence
    {
    public:
        struct MidiEventHolder
        {
            MidiMessage message;
            MidiEventHolder* noteOffObject = nullptr;
            explicit MidiEventHolder (const MidiMessage& m) : message (m) {}
        };

        MidiMessageSequence() = default;
        MidiMessageSequence (const MidiMessageSequence& o)
        {
            for (auto* e : o.events) events.add (new MidiEventHolder (e->message));
            updateMatchedPairs();
        }
        MidiMessageSequence& operator= (const MidiMessageSequence& o)
        {
            if (this != &o)
            {
                events.clear();
                for (auto* e : o.events) events.add (new MidiEventHolder (e->message));
                updateMatchedPairs();
            }
            return *this;
        }
        MidiMessageSequence (MidiMessageSequence&&) noexcept = default;
        MidiMessageSequence& operator= (MidiMessageSequence&&) noexcept = default;

        MidiEventHolder* addEvent (const MidiMessage& m, double timeAdjustment = 0.0)
        {
            auto copy = m;
            copy.setTimeStamp (copy.getTimeStamp() + timeAdjustment);
            return events.add (new MidiEventHolder (copy));
        }
        void clear() { events.clear(); }
        void sort()
        {
            std::stable_sort (events.begin(), events.end(), [] (const MidiEventHolder* a, const MidiEventHolder* b) {
                return a->message.getTimeStamp() < b->message.getTimeStamp();
            });
        }
        void updateMatchedPairs()
        {
            for (auto* e : events) e->noteOffObject = nullptr;
            for (int i = 0; i < events.size(); ++i)
            {
                if (! events[i]->message.isNoteOn()) continue;
                const int ch = events[i]->message.getChannel();
                const int note = events[i]->message.getNoteNumber();
                for (int j = i + 1; j < events.size(); ++j)
                {
                    if (events[j]->message.isNoteOff() && events[j]->message.getChannel() == ch && events[j]->message.getNoteNumber() == note)
                    {
                        events[i]->noteOffObject = events[j];
                        break;
                    }
                }
            }
        }
        [[nodiscard]] int getNumEvents() const noexcept { return events.size(); }
        [[nodiscard]] MidiEventHolder* getEventPointer (int i) const noexcept { return events[i]; }
        [[nodiscard]] double getEventTime (int i) const noexcept { auto* e = getEventPointer (i); return e ? e->message.getTimeStamp() : 0.0; }
        [[nodiscard]] double getStartTime() const noexcept { return events.isEmpty() ? 0.0 : events.getFirst()->message.getTimeStamp(); }
        [[nodiscard]] double getEndTime() const noexcept   { return events.isEmpty() ? 0.0 : events.getLast()->message.getTimeStamp(); }

        auto begin() noexcept       { return events.begin(); }
        auto end() noexcept         { return events.end(); }
        auto begin() const noexcept { return events.begin(); }
        auto end() const noexcept   { return events.end(); }

    private:
        OwnedArray<MidiEventHolder> events;
    };

    /** Clean-room Standard MIDI File wrapper over tq::MidiFile using torq::MidiMessageSequence. */
    class MidiFile
    {
    public:
        void setTicksPerQuarterNote (int ticks) noexcept { inner.ticksPerQuarterNote = static_cast<short> (jmax (1, ticks)); }
        [[nodiscard]] short getTimeFormat() const noexcept { return inner.ticksPerQuarterNote; }
        void setSmpteTimeFormat (int, int) noexcept {}
        [[nodiscard]] int getNumTracks() const noexcept { return static_cast<int> (tracks.size()); }
        [[nodiscard]] const MidiMessageSequence* getTrack (int i) const noexcept
        {
            return isPositiveAndBelow (i, getNumTracks()) ? &tracks[static_cast<size_t> (i)] : nullptr;
        }
        void addTrack (const MidiMessageSequence& seq)
        {
            tracks.push_back (seq);
            tq::MidiFile::Track t;
            for (const auto& e : seq) t.events.push_back (e->message);
            inner.tracks.push_back (std::move (t));
        }
        void clear() { tracks.clear(); inner.tracks.clear(); }
        void convertTimestampTicksToSeconds()
        {
            inner.convertTimestampTicksToSeconds();
            syncFromInner();
        }
        bool readFrom (InputStream& in, bool = true, int* = nullptr)
        {
            MemoryBlock mb; in.readIntoMemoryBlock (mb);
            if (! inner.readFromMemory (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize())))
                return false;
            syncFromInner();
            return true;
        }
        bool writeTo (OutputStream& out, int = 1) const
        {
            const auto bytes = inner.writeToMemory();
            return ! bytes.empty() && out.write (bytes.data(), bytes.size());
        }
    private:
        tq::MidiFile inner;
        std::vector<MidiMessageSequence> tracks;
        void syncFromInner()
        {
            tracks.clear();
            for (const auto& tr : inner.tracks)
            {
                MidiMessageSequence seq;
                for (const auto& m : tr.events) seq.addEvent (m);
                seq.updateMatchedPairs();
                tracks.push_back (std::move (seq));
            }
        }
    };

    //==========================================================================
    // Clean-room IIRCoefficients & IIRFilter (RBJ biquad)
    struct IIRCoefficients
    {
        float coefficients[5] { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };

        static IIRCoefficients makeLowPass (double sampleRate, double frequency, double q = 0.70710678)
        {
            const double w0 = MathConstants<double>::twoPi * jlimit (1.0, sampleRate * 0.49, frequency) / jmax (1.0, sampleRate);
            const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * jmax (0.01, q));
            const double a0 = 1.0 + alpha;
            IIRCoefficients c;
            c.coefficients[0] = static_cast<float> (((1.0 - cw) * 0.5) / a0);
            c.coefficients[1] = static_cast<float> ((1.0 - cw) / a0);
            c.coefficients[2] = c.coefficients[0];
            c.coefficients[3] = static_cast<float> ((-2.0 * cw) / a0);
            c.coefficients[4] = static_cast<float> ((1.0 - alpha) / a0);
            return c;
        }
        static IIRCoefficients makeHighPass (double sampleRate, double frequency, double q = 0.70710678)
        {
            const double w0 = MathConstants<double>::twoPi * jlimit (1.0, sampleRate * 0.49, frequency) / jmax (1.0, sampleRate);
            const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * jmax (0.01, q));
            const double a0 = 1.0 + alpha;
            IIRCoefficients c;
            c.coefficients[0] = static_cast<float> (((1.0 + cw) * 0.5) / a0);
            c.coefficients[1] = static_cast<float> (-(1.0 + cw) / a0);
            c.coefficients[2] = c.coefficients[0];
            c.coefficients[3] = static_cast<float> ((-2.0 * cw) / a0);
            c.coefficients[4] = static_cast<float> ((1.0 - alpha) / a0);
            return c;
        }
        static IIRCoefficients makeBandPass (double sampleRate, double frequency, double q = 0.70710678)
        {
            const double w0 = MathConstants<double>::twoPi * jlimit (1.0, sampleRate * 0.49, frequency) / jmax (1.0, sampleRate);
            const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * jmax (0.01, q));
            const double a0 = 1.0 + alpha;
            IIRCoefficients c;
            c.coefficients[0] = static_cast<float> (alpha / a0);
            c.coefficients[1] = 0.0f;
            c.coefficients[2] = static_cast<float> (-alpha / a0);
            c.coefficients[3] = static_cast<float> ((-2.0 * cw) / a0);
            c.coefficients[4] = static_cast<float> ((1.0 - alpha) / a0);
            return c;
        }
        static IIRCoefficients makeLowShelf (double sampleRate, double frequency, double q, float gainFactor)
        {
            const double A = std::sqrt (jmax (1.0e-6, static_cast<double> (gainFactor)));
            const double w0 = MathConstants<double>::twoPi * jlimit (1.0, sampleRate * 0.49, frequency) / jmax (1.0, sampleRate);
            const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * jmax (0.01, q));
            const double tsa = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) + (A - 1.0) * cw + tsa;
            IIRCoefficients c;
            c.coefficients[0] = static_cast<float> ((A * ((A + 1.0) - (A - 1.0) * cw + tsa)) / a0);
            c.coefficients[1] = static_cast<float> ((2.0 * A * ((A - 1.0) - (A + 1.0) * cw)) / a0);
            c.coefficients[2] = static_cast<float> ((A * ((A + 1.0) - (A - 1.0) * cw - tsa)) / a0);
            c.coefficients[3] = static_cast<float> ((-2.0 * ((A - 1.0) + (A + 1.0) * cw)) / a0);
            c.coefficients[4] = static_cast<float> (((A + 1.0) + (A - 1.0) * cw - tsa) / a0);
            return c;
        }
        static IIRCoefficients makeHighShelf (double sampleRate, double frequency, double q, float gainFactor)
        {
            const double A = std::sqrt (jmax (1.0e-6, static_cast<double> (gainFactor)));
            const double w0 = MathConstants<double>::twoPi * jlimit (1.0, sampleRate * 0.49, frequency) / jmax (1.0, sampleRate);
            const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * jmax (0.01, q));
            const double tsa = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * cw + tsa;
            IIRCoefficients c;
            c.coefficients[0] = static_cast<float> ((A * ((A + 1.0) + (A - 1.0) * cw + tsa)) / a0);
            c.coefficients[1] = static_cast<float> ((-2.0 * A * ((A - 1.0) + (A + 1.0) * cw)) / a0);
            c.coefficients[2] = static_cast<float> ((A * ((A + 1.0) + (A - 1.0) * cw - tsa)) / a0);
            c.coefficients[3] = static_cast<float> ((2.0 * ((A - 1.0) - (A + 1.0) * cw)) / a0);
            c.coefficients[4] = static_cast<float> (((A + 1.0) - (A - 1.0) * cw - tsa) / a0);
            return c;
        }
    };

    class IIRFilter
    {
    public:
        void setCoefficients (const IIRCoefficients& c) noexcept { coeff = c; active = true; }
        void reset() noexcept { v1 = v2 = 0.0f; }
        float processSingleSampleRaw (float in) noexcept
        {
            if (! active) return in;
            const float out = coeff.coefficients[0] * in + v1;
            v1 = coeff.coefficients[1] * in - coeff.coefficients[3] * out + v2;
            v2 = coeff.coefficients[2] * in - coeff.coefficients[4] * out;
            return out;
        }
        void processSamples (float* samples, int numSamples) noexcept
        {
            if (! active || ! samples) return;
            for (int i = 0; i < numSamples; ++i)
                samples[i] = processSingleSampleRaw (samples[i]);
        }
    private:
        IIRCoefficients coeff;
        float v1 = 0.0f, v2 = 0.0f;
        bool active = false;
    };

    //==========================================================================
    // AudioChannelSet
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
        static AudioChannelSet disabled()     { return {}; }
        static AudioChannelSet mono()         { return channelSetWithChannels ({ centre }); }
        static AudioChannelSet stereo()       { return channelSetWithChannels ({ left, right }); }
        static AudioChannelSet createLCR()    { return channelSetWithChannels ({ left, right, centre }); }
        static AudioChannelSet createLRS()    { return channelSetWithChannels ({ left, right, centreSurround }); }
        static AudioChannelSet quadraphonic() { return channelSetWithChannels ({ left, right, leftSurround, rightSurround }); }
        static AudioChannelSet create5point0() { return channelSetWithChannels ({ left, right, centre, leftSurround, rightSurround }); }
        static AudioChannelSet create5point1() { return channelSetWithChannels ({ left, right, centre, LFE, leftSurround, rightSurround }); }
        static AudioChannelSet create7point0() { return channelSetWithChannels ({ left, right, centre, leftSurround, rightSurround, leftSurroundSide, rightSurroundSide }); }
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
                case 5: return create5point0();
                case 6: return create5point1();
                case 7: return create7point0();
                case 8: return create7point1();
                default: return discreteChannels (n);
            }
        }
        static AudioChannelSet channelSetWithChannels (const Array<ChannelType>& types)
        {
            AudioChannelSet s; s.channels = types; return s;
        }
        static AudioChannelSet fromWaveChannelMask (uint32 mask, int numChannels)
        {
            if (mask == 0) return canonicalChannelSet (numChannels);
            Array<ChannelType> types;
            auto addIf = [&] (uint32 bit, ChannelType t) { if ((mask & bit) != 0) types.add (t); };
            addIf (0x0001u, left); addIf (0x0002u, right); addIf (0x0004u, centre); addIf (0x0008u, LFE);
            addIf (0x0010u, leftSurround); addIf (0x0020u, rightSurround);
            addIf (0x0040u, leftCentre); addIf (0x0080u, rightCentre);
            addIf (0x0100u, centreSurround); addIf (0x0200u, leftSurroundSide); addIf (0x0400u, rightSurroundSide);
            addIf (0x0800u, topMiddle); addIf (0x1000u, topFrontLeft); addIf (0x2000u, topFrontCentre); addIf (0x4000u, topFrontRight);
            addIf (0x8000u, topRearLeft); addIf (0x10000u, topRearCentre); addIf (0x20000u, topRearRight);
            return types.size() == numChannels ? channelSetWithChannels (types) : canonicalChannelSet (numChannels);
        }
        [[nodiscard]] uint32 getWaveChannelMask() const noexcept
        {
            uint32 mask = 0;
            for (const auto t : channels)
            {
                if (t == left) mask |= 0x0001u;
                else if (t == right) mask |= 0x0002u;
                else if (t == centre) mask |= 0x0004u;
                else if (t == LFE) mask |= 0x0008u;
                else if (t == leftSurround) mask |= 0x0010u;
                else if (t == rightSurround) mask |= 0x0020u;
                else if (t == leftCentre) mask |= 0x0040u;
                else if (t == rightCentre) mask |= 0x0080u;
                else if (t == centreSurround) mask |= 0x0100u;
                else if (t == leftSurroundSide) mask |= 0x0200u;
                else if (t == rightSurroundSide) mask |= 0x0400u;
                else if (t == topMiddle) mask |= 0x0800u;
                else if (t == topFrontLeft) mask |= 0x1000u;
                else if (t == topFrontCentre) mask |= 0x2000u;
                else if (t == topFrontRight) mask |= 0x4000u;
                else if (t == topRearLeft) mask |= 0x8000u;
                else if (t == topRearCentre) mask |= 0x10000u;
                else if (t == topRearRight) mask |= 0x20000u;
            }
            return mask;
        }

        [[nodiscard]] int size() const noexcept        { return channels.size(); }
        [[nodiscard]] bool isDisabled() const noexcept { return channels.isEmpty(); }
        [[nodiscard]] bool isDiscreteLayout() const noexcept { return ! channels.isEmpty() && channels[0] >= discreteChannel0; }
        [[nodiscard]] const Array<ChannelType>& getChannelTypes() const noexcept { return channels; }
        [[nodiscard]] ChannelType getTypeOfChannel (int idx) const noexcept { return channels[idx]; }
        [[nodiscard]] int getChannelIndexForType (ChannelType t) const noexcept { return channels.indexOf (t); }
        [[nodiscard]] String getDescription() const
        {
            if (*this == mono()) return "Mono";
            if (*this == stereo()) return "Stereo";
            if (*this == create5point1()) return "5.1 Surround";
            if (*this == create7point1()) return "7.1 Surround";
            return String (size()) + " ch";
        }
        static String getAbbreviatedChannelTypeName (ChannelType t)
        {
            switch (t)
            {
                case left: return "L"; case right: return "R"; case centre: return "C"; case LFE: return "LFE";
                case leftSurround: return "Ls"; case rightSurround: return "Rs";
                case leftSurroundSide: return "Lss"; case rightSurroundSide: return "Rss";
                default: return String (static_cast<int> (t));
            }
        }
        bool operator== (const AudioChannelSet& o) const { return channels == o.channels; }
        bool operator!= (const AudioChannelSet& o) const { return channels != o.channels; }

    private:
        Array<ChannelType> channels;
    };

    //==========================================================================
    // MidiKeyboardState
    class MidiKeyboardState
    {
    public:
        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void handleNoteOn (MidiKeyboardState* source, int midiChannel, int midiNoteNumber, float velocity) = 0;
            virtual void handleNoteOff (MidiKeyboardState* source, int midiChannel, int midiNoteNumber, float velocity) = 0;
        };

        void reset() { std::lock_guard<std::mutex> l (mu); noteStates.fill (0); }
        [[nodiscard]] bool isNoteOn (int midiChannel, int note) const noexcept
        {
            if (note < 0 || note >= 128) return false;
            return (noteStates[static_cast<size_t> (note)] & (1u << jlimit (0, 15, midiChannel - 1))) != 0;
        }
        [[nodiscard]] bool isNoteOnForChannels (int channelMask, int note) const noexcept
        {
            if (note < 0 || note >= 128) return false;
            return (noteStates[static_cast<size_t> (note)] & static_cast<uint16> (channelMask)) != 0;
        }
        void noteOn (int midiChannel, int note, float velocity)
        {
            if (note < 0 || note >= 128) return;
            std::vector<Listener*> snap;
            {
                std::lock_guard<std::mutex> l (mu);
                noteStates[static_cast<size_t> (note)] |= static_cast<uint16> (1u << jlimit (0, 15, midiChannel - 1));
                pending.addEvent (MidiMessage::noteOn (midiChannel, note, velocity), 0);
                snap = listeners;
            }
            for (auto* li : snap) li->handleNoteOn (this, midiChannel, note, velocity);
        }
        void noteOff (int midiChannel, int note, float velocity)
        {
            if (note < 0 || note >= 128) return;
            std::vector<Listener*> snap;
            {
                std::lock_guard<std::mutex> l (mu);
                noteStates[static_cast<size_t> (note)] &= static_cast<uint16> (~(1u << jlimit (0, 15, midiChannel - 1)));
                pending.addEvent (MidiMessage::noteOff (midiChannel, note, static_cast<uint8_t> (jlimit (0, 127, roundToInt (velocity * 127.0f)))), 0);
                snap = listeners;
            }
            for (auto* li : snap) li->handleNoteOff (this, midiChannel, note, velocity);
        }
        void allNotesOff (int midiChannel)
        {
            for (int n = 0; n < 128; ++n)
                if (midiChannel == 0 ? (noteStates[static_cast<size_t> (n)] != 0) : isNoteOn (midiChannel, n))
                    noteOff (midiChannel == 0 ? 1 : midiChannel, n, 0.0f);
        }
        void processNextMidiBuffer (MidiBuffer& buffer, int startSample, int, bool injectIndirectEvents)
        {
            std::lock_guard<std::mutex> l (mu);
            for (const auto& ev : buffer)
            {
                const auto& m = ev.message;
                if (m.isNoteOn()) noteStates[static_cast<size_t> (m.getNoteNumber())] |= static_cast<uint16> (1u << jlimit (0, 15, m.getChannel() - 1));
                else if (m.isNoteOff()) noteStates[static_cast<size_t> (m.getNoteNumber())] &= static_cast<uint16> (~(1u << jlimit (0, 15, m.getChannel() - 1)));
            }
            if (injectIndirectEvents && ! pending.isEmpty())
            {
                for (const auto& ev : pending) buffer.addEvent (ev.message, startSample);
                pending.clear();
            }
        }
        void addListener (Listener* li)
        {
            if (! li) return;
            std::lock_guard<std::mutex> l (mu);
            if (std::find (listeners.begin(), listeners.end(), li) == listeners.end()) listeners.push_back (li);
        }
        void removeListener (Listener* li)
        {
            std::lock_guard<std::mutex> l (mu);
            listeners.erase (std::remove (listeners.begin(), listeners.end(), li), listeners.end());
        }

    private:
        mutable std::mutex mu;
        std::array<uint16, 128> noteStates {};
        MidiBuffer pending;
        std::vector<Listener*> listeners;
    };

    //==========================================================================
    // Clean-room AudioFormat / Reader / Writer / Manager (backed directly by tq::AudioCodec)
    class AudioFormatReader
    {
    public:
        AudioFormatReader (InputStream* sourceStream, const String& formatName_)
            : input (sourceStream), formatName (formatName_) {}
        virtual ~AudioFormatReader() { delete input; }

        [[nodiscard]] const String& getFormatName() const noexcept { return formatName; }
        virtual AudioChannelSet getChannelLayout() { return AudioChannelSet::canonicalChannelSet (static_cast<int> (numChannels)); }
        virtual bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                                  int64 startSampleInFile, int numSamples) = 0;

        static void clearSamplesBeyondAvailableLength (int* const* destChannels, int numDestChannels,
                                                       int& startOffsetInDestBuffer, int64& startSampleInFile,
                                                       int& numSamples, int64 fileLengthInSamples) noexcept
        {
            if (destChannels == nullptr || numDestChannels <= 0 || numSamples <= 0)
            {
                numSamples = 0;
                return;
            }
            auto zeroRange = [&] (int offset, int count) noexcept {
                if (count <= 0) return;
                for (int c = 0; c < numDestChannels; ++c)
                    if (destChannels[c] != nullptr)
                        std::memset (destChannels[c] + offset, 0, static_cast<size_t> (count) * sizeof (int));
            };
            if (startSampleInFile < 0)
            {
                const int lead = static_cast<int> (jmin<int64> (numSamples, -startSampleInFile));
                zeroRange (startOffsetInDestBuffer, lead);
                startOffsetInDestBuffer += lead;
                startSampleInFile += lead;
                numSamples -= lead;
            }
            if (numSamples <= 0) return;
            if (startSampleInFile >= fileLengthInSamples)
            {
                zeroRange (startOffsetInDestBuffer, numSamples);
                numSamples = 0;
                return;
            }
            const int64 avail = fileLengthInSamples - startSampleInFile;
            if (numSamples > avail)
            {
                const int keep = static_cast<int> (avail);
                zeroRange (startOffsetInDestBuffer + keep, numSamples - keep);
                numSamples = keep;
            }
        }

        virtual bool readFloatSamples (AudioBuffer<float>&, int, int, int64) { return false; }

        bool read (AudioBuffer<float>* buffer, int startSampleInDestBuffer, int numSamples,
                   int64 readerStartSample, bool useReaderLeftChan, bool useReaderRightChan)
        {
            if (! buffer || numSamples <= 0) return true;
            const int destCh = buffer->getNumChannels();
            if (destCh <= 0) return true;

            if (readFloatSamples (*buffer, startSampleInDestBuffer, numSamples, readerStartSample))
            {
                if (numChannels == 1 && destCh >= 2 && useReaderLeftChan && useReaderRightChan)
                    buffer->copyFrom (1, startSampleInDestBuffer, *buffer, 0, startSampleInDestBuffer, numSamples);
                return true;
            }

            if (usesFloatingPointData)
            {
                std::vector<int*> ptrs (static_cast<size_t> (destCh), nullptr);
                for (int c = 0; c < destCh; ++c)
                    ptrs[static_cast<size_t> (c)] = reinterpret_cast<int*> (buffer->getWritePointer (c));
                const bool ok = readSamples (ptrs.data(), destCh, startSampleInDestBuffer, readerStartSample, numSamples);
                if (ok && numChannels == 1 && destCh >= 2 && useReaderLeftChan && useReaderRightChan)
                    buffer->copyFrom (1, startSampleInDestBuffer, *buffer, 0, startSampleInDestBuffer, numSamples);
                return ok;
            }

            std::vector<std::vector<int>> intBufs (static_cast<size_t> (destCh), std::vector<int> (static_cast<size_t> (numSamples), 0));
            std::vector<int*> ptrs (static_cast<size_t> (destCh), nullptr);
            for (int c = 0; c < destCh; ++c) ptrs[static_cast<size_t> (c)] = intBufs[static_cast<size_t> (c)].data();
            if (! readSamples (ptrs.data(), destCh, 0, readerStartSample, numSamples))
                return false;

            constexpr float scale = 1.0f / 2147483648.0f;
            for (int c = 0; c < destCh; ++c)
            {
                float* dst = buffer->getWritePointer (c, startSampleInDestBuffer);
                for (int i = 0; i < numSamples; ++i)
                    dst[i] = static_cast<float> (intBufs[static_cast<size_t> (c)][static_cast<size_t> (i)]) * scale;
            }
            if (numChannels == 1 && destCh >= 2 && useReaderLeftChan && useReaderRightChan)
                buffer->copyFrom (1, startSampleInDestBuffer, *buffer, 0, startSampleInDestBuffer, numSamples);
            return true;
        }

        bool read (float* const* destChannels, int numDestChannels, int64 startSampleInFile, int numSamples)
        {
            if (! destChannels || numDestChannels <= 0 || numSamples <= 0) return true;
            AudioBuffer<float> view (destChannels, numDestChannels, numSamples);
            return read (&view, 0, numSamples, startSampleInFile, true, true);
        }

        void readMaxLevels (int64 startSample, int64 numSamples, Range<float>* results, int numChannelsToRead)
        {
            if (! results || numChannelsToRead <= 0) return;
            for (int c = 0; c < numChannelsToRead; ++c) results[c] = Range<float> (0.0f, 0.0f);
            if (numSamples <= 0) return;
            constexpr int chunk = 4096;
            AudioBuffer<float> tmp (numChannelsToRead, chunk);
            bool first = true;
            int64 rem = numSamples;
            int64 pos = startSample;
            while (rem > 0)
            {
                const int n = static_cast<int> (jmin<int64> (chunk, rem));
                if (! read (&tmp, 0, n, pos, true, true)) break;
                for (int c = 0; c < numChannelsToRead; ++c)
                {
                    const auto r = FloatVectorOperations::findMinAndMax (tmp.getReadPointer (c), n);
                    if (first) results[c] = r;
                    else results[c] = Range<float> (jmin (results[c].getStart(), r.getStart()), jmax (results[c].getEnd(), r.getEnd()));
                }
                first = false;
                pos += n;
                rem -= n;
            }
        }

        double sampleRate = 0.0;
        unsigned int bitsPerSample = 0;
        int64 lengthInSamples = 0;
        unsigned int numChannels = 0;
        bool usesFloatingPointData = false;
        StringPairArray metadataValues;
        InputStream* input = nullptr;

    private:
        String formatName;
    };

    class AudioFormatWriterOptions
    {
    public:
        enum class SampleFormat { integral = 0, floatingPoint };

        [[nodiscard]] AudioFormatWriterOptions withSampleRate (double sr) const { auto o = *this; o.sampleRate = sr; return o; }
        [[nodiscard]] AudioFormatWriterOptions withNumChannels (int ch) const { auto o = *this; o.numChannels = ch; return o; }
        [[nodiscard]] AudioFormatWriterOptions withChannelLayout (const AudioChannelSet& cs) const { auto o = *this; o.layout = cs; o.numChannels = cs.size(); return o; }
        [[nodiscard]] AudioFormatWriterOptions withBitsPerSample (int b) const { auto o = *this; o.bitsPerSample = b; return o; }
        [[nodiscard]] AudioFormatWriterOptions withSampleFormat (SampleFormat sf) const { auto o = *this; o.sampleFormat = sf; return o; }
        [[nodiscard]] AudioFormatWriterOptions withMetadataValues (const StringPairArray& m) const { auto o = *this; o.metadata = m; return o; }
        [[nodiscard]] AudioFormatWriterOptions withQualityOptionIndex (int q) const { auto o = *this; o.qualityIdx = q; return o; }

        [[nodiscard]] double getSampleRate() const noexcept { return sampleRate; }
        [[nodiscard]] int getNumChannels() const noexcept { return numChannels; }
        [[nodiscard]] Optional<AudioChannelSet> getChannelLayout() const { return layout; }
        [[nodiscard]] int getBitsPerSample() const noexcept { return bitsPerSample; }
        [[nodiscard]] SampleFormat getSampleFormat() const noexcept { return sampleFormat; }
        [[nodiscard]] const StringPairArray& getMetadataValues() const noexcept { return metadata; }
        [[nodiscard]] int getQualityOptionIndex() const noexcept { return qualityIdx; }

    private:
        double sampleRate = 44100.0;
        int numChannels = 2;
        Optional<AudioChannelSet> layout;
        int bitsPerSample = 16;
        SampleFormat sampleFormat = SampleFormat::integral;
        StringPairArray metadata;
        int qualityIdx = 0;
    };

    class AudioFormatWriter
    {
    public:
        AudioFormatWriter (OutputStream* destStream, const String& fmtName, double sr,
                           const AudioChannelSet& cs, unsigned int bits)
            : output (destStream), sampleRate (sr), numChannels (static_cast<unsigned int> (cs.size())),
              bitsPerSample (bits), channelLayout (cs), formatName (fmtName) {}
        AudioFormatWriter (OutputStream* destStream, const String& fmtName, double sr,
                           unsigned int ch, unsigned int bits)
            : AudioFormatWriter (destStream, fmtName, sr, AudioChannelSet::canonicalChannelSet (static_cast<int> (ch)), bits) {}
        virtual ~AudioFormatWriter() { delete output; }

        virtual bool write (const int** samplesToWrite, int numSamples) = 0;
        virtual bool flush() { if (output) output->flush(); return true; }

        bool writeFromAudioSampleBuffer (const AudioBuffer<float>& source, int startSample, int numSamples)
        {
            if (numSamples <= 0) return true;
            const int chs = source.getNumChannels();
            if (usesFloatingPointData)
            {
                std::vector<const int*> ptrs (static_cast<size_t> (chs));
                for (int c = 0; c < chs; ++c)
                    ptrs[static_cast<size_t> (c)] = reinterpret_cast<const int*> (source.getReadPointer (c, startSample));
                return write (ptrs.data(), numSamples);
            }
            std::vector<std::vector<int>> intBufs (static_cast<size_t> (chs), std::vector<int> (static_cast<size_t> (numSamples)));
            std::vector<const int*> ptrs (static_cast<size_t> (chs));
            for (int c = 0; c < chs; ++c)
            {
                const float* src = source.getReadPointer (c, startSample);
                for (int i = 0; i < numSamples; ++i)
                    intBufs[static_cast<size_t> (c)][static_cast<size_t> (i)] =
                        static_cast<int> (std::llround (jlimit (-2147483648.0, 2147483647.0, static_cast<double> (src[i]) * 2147483648.0)));
                ptrs[static_cast<size_t> (c)] = intBufs[static_cast<size_t> (c)].data();
            }
            return write (ptrs.data(), numSamples);
        }

        bool writeFromAudioReader (AudioFormatReader& reader, int64 startSample, int64 numSamplesToRead)
        {
            if (numSamplesToRead < 0) numSamplesToRead = jmax<int64> (0, reader.lengthInSamples - startSample);
            const int chs = static_cast<int> (jmax (1u, numChannels));
            constexpr int chunk = 4096;
            AudioBuffer<float> tmp (chs, chunk);
            int64 pos = startSample;
            int64 rem = numSamplesToRead;
            while (rem > 0)
            {
                const int n = static_cast<int> (jmin<int64> (chunk, rem));
                if (! reader.read (&tmp, 0, n, pos, true, true)) return false;
                if (! writeFromAudioSampleBuffer (tmp, 0, n)) return false;
                pos += n;
                rem -= n;
            }
            return true;
        }

        [[nodiscard]] double getSampleRate() const noexcept { return sampleRate; }
        [[nodiscard]] unsigned int getNumChannels() const noexcept { return numChannels; }
        [[nodiscard]] unsigned int getBitsPerSample() const noexcept { return bitsPerSample; }
        [[nodiscard]] bool isFloatingPoint() const noexcept { return usesFloatingPointData; }

    protected:
        OutputStream* output = nullptr;
        double sampleRate = 0.0;
        unsigned int numChannels = 0;
        unsigned int bitsPerSample = 0;
        bool usesFloatingPointData = false;
        AudioChannelSet channelLayout;
        String formatName;
    };

    class AudioFormat
    {
    public:
        AudioFormat (const String& name, const StringArray& extensions)
            : formatName (name), fileExtensions (extensions) {}
        AudioFormat (const String& name, const String& extensionsSpaceOrSemi)
            : formatName (name), fileExtensions (StringArray::fromTokens (extensionsSpaceOrSemi, " ;,", "\"")) {}
        AudioFormat (const String& name, const char* const* extensions)
            : formatName (name)
        {
            if (extensions) for (int i = 0; extensions[i] != nullptr; ++i) fileExtensions.add (extensions[i]);
        }
        virtual ~AudioFormat() = default;

        [[nodiscard]] const String& getFormatName() const noexcept { return formatName; }
        [[nodiscard]] const StringArray& getFileExtensions() const noexcept { return fileExtensions; }
        virtual bool canHandleFile (const File& fileToTest)
        {
            const auto ext = fileToTest.getFileExtension().toLowerCase();
            for (const auto& e : fileExtensions)
                if (e.equalsIgnoreCase (ext)) return true;
            return false;
        }
        virtual Array<int> getPossibleSampleRates() = 0;
        virtual Array<int> getPossibleBitDepths() = 0;
        virtual bool canDoStereo() = 0;
        virtual bool canDoMono() = 0;
        virtual bool isCompressed() { return false; }
        virtual StringArray getQualityOptions() { return {}; }
        virtual AudioFormatReader* createReaderFor (InputStream* sourceStream, bool deleteStreamIfOpeningFails) = 0;
        virtual std::unique_ptr<AudioFormatWriter> createWriterFor (std::unique_ptr<OutputStream>&, const AudioFormatWriterOptions&) { return nullptr; }
        virtual AudioFormatWriter* createWriterFor (OutputStream*, double, unsigned int, int, const StringPairArray&, int) { return nullptr; }

    private:
        String formatName;
        StringArray fileExtensions;
    };

    // Clean-room AudioFormat backed by any tq::AudioCodec
    class TorqCodecAudioFormat : public AudioFormat
    {
    public:
        explicit TorqCodecAudioFormat (std::unique_ptr<tq::AudioCodec> c)
            : AudioFormat (String (c->getFormatName()), toSa (c->getFileExtensions())), codec (std::move (c)) {}

        Array<int> getPossibleSampleRates() override { Array<int> a; for (int r : codec->getPossibleSampleRates()) a.add (r); return a; }
        Array<int> getPossibleBitDepths() override   { Array<int> a; for (int b : codec->getPossibleBitDepths()) a.add (b); return a; }
        bool canDoStereo() override { return true; }
        bool canDoMono() override   { return true; }
        bool isCompressed() override { return ! getFormatName().containsIgnoreCase ("WAV") && ! getFormatName().containsIgnoreCase ("AIFF"); }

        AudioFormatReader* createReaderFor (InputStream* in, bool deleteIfFail) override
        {
            if (! in) return nullptr;
            std::unique_ptr<InputStream> owned (in);
            const auto startPos = in->getPosition();
            std::unique_ptr<tq::AudioFileReader> r;

            if (auto* fis = dynamic_cast<FileInputStream*> (in))
                r = codec->openFile (fis->getFile().nativePath());

            if (! r)
            {
                in->setPosition (startPos);
                MemoryBlock mb;
                in->readIntoMemoryBlock (mb);
                if (! mb.isEmpty())
                    r = codec->openMemory (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize()));
            }
            if (r) return new Reader (std::move (r));

            in->setPosition (startPos);
            if (! deleteIfFail) owned.release();
            return nullptr;
        }

        std::unique_ptr<AudioFormatWriter> createWriterFor (std::unique_ptr<OutputStream>& stream,
                                                            const AudioFormatWriterOptions& opt) override
        {
            if (! codec->canWrite() || ! stream) return nullptr;
            tq::AudioWriteOptions wo;
            wo.sampleRate = opt.getSampleRate();
            wo.numChannels = opt.getChannelLayout().has_value() ? opt.getChannelLayout()->size() : opt.getNumChannels();
            wo.bitsPerSample = opt.getBitsPerSample();
            wo.floatingPoint = (opt.getSampleFormat() == AudioFormatWriterOptions::SampleFormat::floatingPoint)
                               || (wo.bitsPerSample == 32 && getFormatName().containsIgnoreCase ("WAV"));
            wo.channelMask = opt.getChannelLayout().has_value() ? opt.getChannelLayout()->getWaveChannelMask() : 0u;
            wo.qualityOptionIndex = opt.getQualityOptionIndex();
            const auto& meta = opt.getMetadataValues();
            for (int i = 0; i < meta.size(); ++i)
                wo.metadata[meta.getAllKeys()[i].toStdString()] = meta.getAllValues()[i].toStdString();

            if (auto* fos = dynamic_cast<FileOutputStream*> (stream.get()))
            {
                const File target = fos->getFile();
                stream.reset();
                auto w = codec->createFileWriter (target.nativePath(), wo);
                if (! w) return nullptr;
                return std::make_unique<Writer> (std::move (w), getFormatName(), opt);
            }
            auto tmp = std::make_unique<TemporaryFile> ();
            auto w = codec->createFileWriter (tmp->getFile().nativePath(), wo);
            if (! w) return nullptr;
            return std::make_unique<Writer> (std::move (w), getFormatName(), opt, std::move (stream), std::move (tmp));
        }

        AudioFormatWriter* createWriterFor (OutputStream* streamToWriteTo, double sampleRateToUse, unsigned int numberOfChannels,
                                            int bitsPerSample, const StringPairArray& metadataValues, int qualityOptionIndex) override
        {
            if (! streamToWriteTo) return nullptr;
            std::unique_ptr<OutputStream> s (streamToWriteTo);
            auto w = createWriterFor (s, AudioFormatWriterOptions()
                                             .withSampleRate (sampleRateToUse)
                                             .withNumChannels (static_cast<int> (numberOfChannels))
                                             .withBitsPerSample (bitsPerSample)
                                             .withMetadataValues (metadataValues)
                                             .withQualityOptionIndex (qualityOptionIndex));
            if (! w) { s.release(); return nullptr; }
            return w.release();
        }

    private:
        class Reader final : public AudioFormatReader
        {
        public:
            explicit Reader (std::unique_ptr<tq::AudioFileReader> r)
                : AudioFormatReader (nullptr, String (r->formatName)), inner (std::move (r))
            {
                sampleRate = inner->sampleRate;
                bitsPerSample = static_cast<unsigned int> (inner->bitsPerSample);
                lengthInSamples = static_cast<int64> (inner->lengthInSamples);
                numChannels = static_cast<unsigned int> (inner->numChannels);
                usesFloatingPointData = inner->usesFloatingPointData;
                for (const auto& [k, v] : inner->metadata)
                    metadataValues.set (String::fromUTF8 (k.c_str()), String::fromUTF8 (v.c_str()));
            }
            AudioChannelSet getChannelLayout() override { return AudioChannelSet::fromWaveChannelMask (inner->channelMask, static_cast<int> (numChannels)); }
            bool readFloatSamples (AudioBuffer<float>& buffer, int startOff, int count, int64 startInFile) override
            {
                const int destCh = buffer.getNumChannels();
                std::vector<float*> ptrs (static_cast<size_t> (destCh), nullptr);
                for (int c = 0; c < destCh; ++c) ptrs[static_cast<size_t> (c)] = buffer.getWritePointer (c);
                return inner->readSamples (ptrs.data(), destCh, startOff, startInFile, count);
            }
            bool readSamples (int* const* dst, int numDst, int startOff, int64 startInFile, int count) override
            {
                if (usesFloatingPointData)
                    return inner->readSamples (reinterpret_cast<float* const*> (dst), numDst, startOff, startInFile, count);
                if (numDst <= 0 || count <= 0) return true;
                AudioBuffer<float> tmp (numDst, count);
                std::vector<float*> ptrs (static_cast<size_t> (numDst), nullptr);
                for (int c = 0; c < numDst; ++c) ptrs[static_cast<size_t> (c)] = tmp.getWritePointer (c);
                if (! inner->readSamples (ptrs.data(), numDst, 0, startInFile, count)) return false;
                for (int c = 0; c < numDst; ++c)
                {
                    if (! dst[c]) continue;
                    const float* s = tmp.getReadPointer (c);
                    for (int i = 0; i < count; ++i)
                    {
                        const double clamped = jlimit (-1.0, 1.0 - (1.0 / 2147483648.0), static_cast<double> (s[i]));
                        dst[c][startOff + i] = static_cast<int> (std::llround (clamped * 2147483648.0));
                    }
                }
                return true;
            }
        private:
            std::unique_ptr<tq::AudioFileReader> inner;
        };

        class Writer final : public AudioFormatWriter
        {
        public:
            Writer (std::unique_ptr<tq::AudioFileWriter> w, const String& fmt, const AudioFormatWriterOptions& opt,
                    std::unique_ptr<OutputStream> pass = {}, std::unique_ptr<TemporaryFile> tmp = {})
                : AudioFormatWriter (nullptr, fmt, opt.getSampleRate(),
                                     opt.getChannelLayout().has_value() ? *opt.getChannelLayout() : AudioChannelSet::canonicalChannelSet (opt.getNumChannels()),
                                     static_cast<unsigned int> (opt.getBitsPerSample())),
                  inner (std::move (w)), passthrough (std::move (pass)), tempFile (std::move (tmp))
            {
                usesFloatingPointData = true;
            }
            ~Writer() override
            {
                if (inner) inner->finalize();
                inner.reset();
                if (passthrough && tempFile)
                {
                    MemoryBlock b;
                    if (tempFile->getFile().loadFileAsData (b) && ! b.isEmpty())
                    {
                        passthrough->write (b.getData(), b.getSize());
                        passthrough->flush();
                    }
                }
            }
            bool write (const int** samples, int n) override { return inner && inner->write (reinterpret_cast<const float* const*> (samples), n); }
            bool flush() override { return inner != nullptr; }
        private:
            std::unique_ptr<tq::AudioFileWriter> inner;
            std::unique_ptr<OutputStream> passthrough;
            std::unique_ptr<TemporaryFile> tempFile;
        };

        static StringArray toSa (const std::vector<std::string>& v) { StringArray s; for (const auto& x : v) s.add (String (x)); return s; }
        std::unique_ptr<tq::AudioCodec> codec;
    };

    class WavAudioFormat final : public TorqCodecAudioFormat
    {
    public:
        WavAudioFormat() : TorqCodecAudioFormat (tq::createWavCodec()) {}
        static inline const char* const bwavDescription = "bwav description";
        static inline const char* const bwavOriginator = "bwav originator";
        static inline const char* const bwavOriginatorRef = "bwav originator ref";
        static inline const char* const bwavOriginationDate = "bwav origination date";
        static inline const char* const bwavOriginationTime = "bwav origination time";
        static inline const char* const bwavTimeReference = "bwav time reference";
        static inline const char* const bwfDescription = "bwav description";
        static inline const char* const bwfOriginator = "bwav originator";
        static inline const char* const bwfOriginatorRef = "bwav originator ref";
        static inline const char* const bwfOriginationDate = "bwav origination date";
        static inline const char* const bwfOriginationTime = "bwav origination time";
        static inline const char* const aswgCatId = "aswg catId";
        static inline const char* const bwfTimeReference = "bwav time reference";
        static inline const char* const riffInfoTitle = "INAM";
        static inline const char* const riffInfoArtist = "IART";
        static inline const char* const riffInfoComment = "ICMT";
        static inline const char* const riffInfoDate = "ICRD";
        static inline const char* const riffInfoGenre = "IGNR";
        static inline const char* const riffInfoSoftware = "ISFT";
        static inline const char* const riffInfoCopyright = "ICOP";
        static inline const char* const riffInfoKeywords = "IKEY";
        static inline const char* const riffInfoProduct = "IPRD";
        static inline const char* const riffInfoTrackNumber = "ITRK";
        static inline const char* const iXML = "iXML";

        static StringPairArray createBWAVMetadata (const String& desc, const String& orig, const String& origRef,
                                                   Time date, int64 timeRef, const String& codingHist)
        {
            StringPairArray m;
            if (desc.isNotEmpty()) m.set (bwfDescription, desc);
            if (orig.isNotEmpty()) m.set (bwfOriginator, orig);
            if (origRef.isNotEmpty()) m.set (bwfOriginatorRef, origRef);
            m.set (bwfOriginationDate, date.formatted ("%Y-%m-%d"));
            m.set (bwfOriginationTime, date.formatted ("%H:%M:%S"));
            m.set (bwfTimeReference, String (timeRef));
            if (codingHist.isNotEmpty()) m.set ("bwav coding history", codingHist);
            return m;
        }
    };

    class AiffAudioFormat final : public TorqCodecAudioFormat
    {
    public:
        AiffAudioFormat() : TorqCodecAudioFormat (tq::createAiffCodec()) {}
    };

    class FlacAudioFormat final : public TorqCodecAudioFormat
    {
    public:
        FlacAudioFormat() : TorqCodecAudioFormat (tq::createFlacCodec()) {}
    };

    class OggVorbisAudioFormat final : public TorqCodecAudioFormat
    {
    public:
        OggVorbisAudioFormat() : TorqCodecAudioFormat (tq::createOggVorbisCodec()) {}
    };

   #if TORQ_APPLE
    class CoreAudioFormat final : public TorqCodecAudioFormat
    {
    public:
        CoreAudioFormat() : TorqCodecAudioFormat (tq::createMacExtAudioCodec()) {}
    };
   #endif

    class AudioFormatManager
    {
    public:
        void registerFormat (AudioFormat* newFormat, bool makeDefault)
        {
            if (! newFormat) return;
            if (makeDefault) defaultIdx = formats.size();
            formats.add (newFormat);
        }
        void registerBasicFormats()
        {
            registerFormat (new WavAudioFormat(), true);
            registerFormat (new AiffAudioFormat(), false);
            registerFormat (new FlacAudioFormat(), false);
            registerFormat (new OggVorbisAudioFormat(), false);
           #if TORQ_APPLE
            registerFormat (new CoreAudioFormat(), false);
           #endif
        }
        void clearFormats() { formats.clear(); defaultIdx = 0; }
        [[nodiscard]] int getNumKnownFormats() const noexcept { return formats.size(); }
        [[nodiscard]] AudioFormat* getKnownFormat (int i) const noexcept { return formats[i]; }
        [[nodiscard]] AudioFormat* getDefaultFormat() const noexcept { return formats[defaultIdx]; }
        [[nodiscard]] AudioFormat* findFormatForFileExtension (const String& ext) const
        {
            const String norm = ext.startsWithChar ('.') ? ext : ("." + ext);
            for (auto* f : formats)
                for (const auto& e : f->getFileExtensions())
                    if (e.equalsIgnoreCase (norm)) return f;
            return nullptr;
        }
        [[nodiscard]] String getWildcardForAllFormats() const
        {
            StringArray exts;
            for (auto* f : formats)
                for (const auto& e : f->getFileExtensions())
                    exts.addIfNotAlreadyThere ("*" + e, true);
            return exts.joinIntoString (";");
        }
        [[nodiscard]] AudioFormatReader* createReaderFor (const File& file) const
        {
            if (! file.existsAsFile()) return nullptr;
            for (auto* f : formats)
            {
                if (f->canHandleFile (file))
                {
                    if (auto in = file.createInputStream())
                        if (auto* r = f->createReaderFor (in.release(), true))
                            return r;
                }
            }
            for (auto* f : formats)
            {
                if (! f->canHandleFile (file))
                {
                    if (auto in = file.createInputStream())
                        if (auto* r = f->createReaderFor (in.release(), true))
                            return r;
                }
            }
            return nullptr;
        }
        [[nodiscard]] AudioFormatReader* createReaderFor (std::unique_ptr<InputStream> stream) const
        {
            if (! stream) return nullptr;
            const auto pos = stream->getPosition();
            for (auto* f : formats)
            {
                stream->setPosition (pos);
                if (auto* r = f->createReaderFor (stream.get(), false))
                {
                    stream.release();
                    return r;
                }
            }
            return nullptr;
        }

        auto begin() const noexcept { return formats.begin(); }
        auto end() const noexcept   { return formats.end(); }

    private:
        OwnedArray<AudioFormat> formats;
        int defaultIdx = 0;
    };

    class BufferingAudioReader final : public AudioFormatReader
    {
    public:
        BufferingAudioReader (AudioFormatReader* src, TimeSliceThread&, int)
            : AudioFormatReader (nullptr, src ? src->getFormatName() : String()), inner (src)
        {
            if (inner)
            {
                sampleRate = inner->sampleRate;
                bitsPerSample = inner->bitsPerSample;
                lengthInSamples = inner->lengthInSamples;
                numChannels = inner->numChannels;
                usesFloatingPointData = inner->usesFloatingPointData;
                metadataValues = inner->metadataValues;
            }
        }
        void setReadTimeout (int) {}
        AudioChannelSet getChannelLayout() override { return inner ? inner->getChannelLayout() : AudioChannelSet::stereo(); }
        bool readSamples (int* const* dst, int nCh, int off, int64 start, int count) override
        {
            return inner && inner->readSamples (dst, nCh, off, start, count);
        }
    private:
        std::unique_ptr<AudioFormatReader> inner;
    };

    //==========================================================================
    // AudioSource hierarchy & AudioThumbnail
    struct AudioSourceChannelInfo
    {
        AudioSourceChannelInfo() = default;
        AudioSourceChannelInfo (AudioBuffer<float>* b, int start, int count) noexcept : buffer (b), startSample (start), numSamples (count) {}
        explicit AudioSourceChannelInfo (AudioBuffer<float>& b) noexcept : buffer (&b), startSample (0), numSamples (b.getNumSamples()) {}
        AudioBuffer<float>* buffer = nullptr;
        int startSample = 0;
        int numSamples = 0;
        void clearActiveBufferRegion() const { if (buffer) buffer->clear (startSample, numSamples); }
    };

    class AudioSource
    {
    public:
        virtual ~AudioSource() = default;
        virtual void prepareToPlay (int samplesPerBlockExpected, double sampleRate) = 0;
        virtual void releaseResources() = 0;
        virtual void getNextAudioBlock (const AudioSourceChannelInfo& info) = 0;
    };

    class PositionableAudioSource : public AudioSource
    {
    public:
        virtual void setNextReadPosition (int64 newPos) = 0;
        virtual int64 getNextReadPosition() const = 0;
        virtual int64 getTotalLength() const = 0;
        virtual bool isLooping() const = 0;
        virtual void setLooping (bool) {}
    };

    class AudioFormatReaderSource final : public PositionableAudioSource
    {
    public:
        AudioFormatReaderSource (AudioFormatReader* r, bool deleteReader) : reader (r), owns (deleteReader) {}
        ~AudioFormatReaderSource() override { if (owns) delete reader; }
        [[nodiscard]] AudioFormatReader* getAudioFormatReader() const noexcept { return reader; }
        void prepareToPlay (int, double) override {}
        void releaseResources() override {}
        void setNextReadPosition (int64 p) override { pos = jmax<int64> (0, p); }
        int64 getNextReadPosition() const override { return pos; }
        int64 getTotalLength() const override { return reader ? reader->lengthInSamples : 0; }
        bool isLooping() const override { return looping; }
        void setLooping (bool l) override { looping = l; }
        void getNextAudioBlock (const AudioSourceChannelInfo& info) override
        {
            if (! reader || ! info.buffer || info.numSamples <= 0) { info.clearActiveBufferRegion(); return; }
            const int64 total = reader->lengthInSamples;
            if (total <= 0) { info.clearActiveBufferRegion(); return; }
            if (pos >= total)
            {
                if (looping) pos = 0;
                else { info.clearActiveBufferRegion(); return; }
            }
            const int avail = static_cast<int> (jmin<int64> (info.numSamples, total - pos));
            reader->read (info.buffer, info.startSample, avail, pos, true, true);
            if (avail < info.numSamples)
                info.buffer->clear (info.startSample + avail, info.numSamples - avail);
            pos += avail;
            if (looping && pos >= total) pos = 0;
        }
    private:
        AudioFormatReader* reader = nullptr;
        bool owns = false;
        bool looping = false;
        int64 pos = 0;
    };

    class ResamplingAudioSource final : public AudioSource
    {
    public:
        ResamplingAudioSource (AudioSource* input, bool deleteInput, int numCh = 2)
            : source (input), owns (deleteInput), numChannels (jmax (1, numCh))
        {
            interps.resize (static_cast<size_t> (numChannels));
        }
        ~ResamplingAudioSource() override { if (owns) delete source; }
        void setResamplingRatio (double r) noexcept { ratio = jmax (0.01, r); }
        [[nodiscard]] double getResamplingRatio() const noexcept { return ratio; }
        [[nodiscard]] int getBufferedInputSamples() const noexcept { return inBufValid; }
        void flushBuffers() { for (auto& x : interps) x.reset(); inBufValid = 0; }
        void prepareToPlay (int blk, double sr) override
        {
            flushBuffers();
            inBuf.setSize (numChannels, jmax (64, static_cast<int> (std::ceil (blk * ratio)) + 32));
            if (source) source->prepareToPlay (blk, sr);
        }
        void releaseResources() override { flushBuffers(); if (source) source->releaseResources(); }
        void getNextAudioBlock (const AudioSourceChannelInfo& info) override
        {
            if (! source || ! info.buffer || info.numSamples <= 0) { info.clearActiveBufferRegion(); return; }
            if (approximatelyEqual (ratio, 1.0, 1e-7) && inBufValid == 0) { source->getNextAudioBlock (info); return; }

            const int outChs = info.buffer->getNumChannels();
            const int chs = jmax (outChs, numChannels);
            if (static_cast<int> (interps.size()) < chs) interps.resize (static_cast<size_t> (chs));
            const int needed = jmax (8, static_cast<int> (std::ceil (info.numSamples * ratio)) + 8);
            if (inBuf.getNumSamples() < needed || inBuf.getNumChannels() < chs)
                inBuf.setSize (chs, jmax (needed, inBuf.getNumSamples()), true, true, false);

            if (inBufValid < needed)
            {
                const int toRead = needed - inBufValid;
                AudioSourceChannelInfo sub (&inBuf, inBufValid, toRead);
                source->getNextAudioBlock (sub);
                inBufValid += toRead;
            }

            int consumed = 0;
            for (int c = 0; c < outChs; ++c)
                consumed = interps[static_cast<size_t> (c)].process (ratio, inBuf.getReadPointer (c),
                                                                     info.buffer->getWritePointer (c, info.startSample),
                                                                     info.numSamples);

            const int rem = jmax (0, inBufValid - consumed);
            if (rem > 0 && consumed > 0)
            {
                for (int c = 0; c < chs; ++c)
                    std::memmove (inBuf.getWritePointer (c), inBuf.getReadPointer (c, consumed),
                                  static_cast<size_t> (rem) * sizeof (float));
            }
            inBufValid = rem;
        }
    private:
        AudioSource* source = nullptr;
        bool owns = false;
        int numChannels = 2;
        double ratio = 1.0;
        int inBufValid = 0;
        AudioBuffer<float> inBuf;
        std::vector<LagrangeInterpolator> interps;
    };

    class AudioTransportSource final : public PositionableAudioSource, public ChangeBroadcaster
    {
    public:
        void setSource (PositionableAudioSource* newSrc, int = 0, TimeSliceThread* = nullptr, double srcSr = 0.0, int maxCh = 2)
        {
            stop();
            resampler.reset();
            source = newSrc;
            srcRate = srcSr > 0.0 ? srcSr : deviceRate;
            numCh = jmax (1, maxCh);
            streamFinished.store (false);
            if (source)
            {
                resampler = std::make_unique<ResamplingAudioSource> (source, false, numCh);
                if (deviceRate > 0.0)
                {
                    resampler->setResamplingRatio (srcRate / deviceRate);
                    resampler->prepareToPlay (blockSize, deviceRate);
                }
            }
        }
        void start() { pendingStop = false; if (! playing.exchange (true)) sendChangeMessage(); }
        void stop()  { pendingStop = false; if (playing.exchange (false)) sendChangeMessage(); }
        [[nodiscard]] bool isPlaying() const noexcept { return playing.load(); }
        void setGain (float g) noexcept { gain = g; }
        [[nodiscard]] float getGain() const noexcept { return gain; }
        void setPosition (double secs)
        {
            if (source && srcRate > 0.0)
            {
                source->setNextReadPosition (static_cast<int64> (secs * srcRate));
                if (resampler) resampler->flushBuffers();
            }
        }
        [[nodiscard]] double getCurrentPosition() const { return (source && srcRate > 0.0) ? static_cast<double> (source->getNextReadPosition()) / srcRate : 0.0; }
        [[nodiscard]] double getLengthInSeconds() const { return (source && srcRate > 0.0) ? static_cast<double> (source->getTotalLength()) / srcRate : 0.0; }
        [[nodiscard]] bool hasStreamFinished() const noexcept { return streamFinished.load(); }
        void setNextReadPosition (int64 p) override { if (source) source->setNextReadPosition (p); if (resampler) resampler->flushBuffers(); }
        int64 getNextReadPosition() const override { return source ? source->getNextReadPosition() : 0; }
        int64 getTotalLength() const override { return source ? source->getTotalLength() : 0; }
        bool isLooping() const override { return source && source->isLooping(); }
        void prepareToPlay (int blk, double sr) override
        {
            blockSize = blk; deviceRate = sr > 0.0 ? sr : 48000.0;
            if (resampler)
            {
                resampler->setResamplingRatio ((srcRate > 0.0 ? srcRate : deviceRate) / deviceRate);
                resampler->prepareToPlay (blk, deviceRate);
            }
            else if (source)
                source->prepareToPlay (blk, srcRate > 0.0 ? srcRate : deviceRate);
        }
        void releaseResources() override
        {
            if (resampler) resampler->releaseResources();
            else if (source) source->releaseResources();
        }
        void getNextAudioBlock (const AudioSourceChannelInfo& info) override
        {
            if (! source || ! playing.load())
            {
                info.clearActiveBufferRegion();

                // De-click a mid-waveform Stop by ramping the last played sample smoothly to 0 over
                // ~64 samples (~1.3 ms at 48 kHz) without advancing the source position.
                if (wasPlayingBlock && info.buffer != nullptr && info.numSamples > 0)
                {
                    wasPlayingBlock = false;
                    const int fadeN = jmin (64, info.numSamples);
                    const int chCount = jmin (static_cast<int> (lastSamples.size()), info.buffer->getNumChannels());

                    for (int ch = 0; ch < chCount; ++ch)
                    {
                        const float startVal = lastSamples[static_cast<size_t> (ch)];
                        lastSamples[static_cast<size_t> (ch)] = 0.0f;

                        if (std::abs (startVal) > 1.0e-5f)
                        {
                            float* dst = info.buffer->getWritePointer (ch, info.startSample);
                            for (int i = 0; i < fadeN; ++i)
                            {
                                const float t = static_cast<float> (fadeN - 1 - i) / static_cast<float> (fadeN);
                                dst[i] = startVal * t;
                            }
                        }
                    }
                }
                return;
            }
            if (resampler) resampler->getNextAudioBlock (info);
            else           source->getNextAudioBlock (info);
            if (info.buffer && gain != 1.0f) info.buffer->applyGain (info.startSample, info.numSamples, gain);
            if (info.buffer != nullptr && info.numSamples > 0)
            {
                const int chCount = jmin (static_cast<int> (lastSamples.size()), info.buffer->getNumChannels());
                for (int ch = 0; ch < chCount; ++ch)
                    lastSamples[static_cast<size_t> (ch)] = info.buffer->getSample (ch, info.startSample + info.numSamples - 1);
                wasPlayingBlock = true;
            }
            const int64 effectivePos = source->getNextReadPosition() - (resampler ? resampler->getBufferedInputSamples() : 0);
            if (! source->isLooping() && effectivePos >= source->getTotalLength())
            {
                const bool isResampling = resampler != nullptr && ! approximatelyEqual (resampler->getResamplingRatio(), 1.0, 1.0e-7);
                if (! isResampling || pendingStop)
                {
                    streamFinished.store (true);
                    stop();
                }
                else
                {
                    pendingStop = true;
                }
            }
        }
    private:
        PositionableAudioSource* source = nullptr;
        std::unique_ptr<ResamplingAudioSource> resampler;
        double srcRate = 48000.0, deviceRate = 48000.0;
        int blockSize = 512, numCh = 2;
        float gain = 1.0f;
        bool pendingStop = false;
        bool wasPlayingBlock = false;
        std::array<float, 32> lastSamples {};
        std::atomic<bool> playing { false };
        std::atomic<bool> streamFinished { false };
    };

    //==========================================================================
    // AudioIODevice, MidiInput, MidiOutput, AudioDeviceManager, AudioSourcePlayer
    struct AudioIODeviceCallbackContext {};

    class AudioIODeviceCallback;

    class AudioIODevice
    {
    public:
        AudioIODevice (const String& name = {}, const String& typeName = {}) : devName (name), devType (typeName) {}
        virtual ~AudioIODevice() = default;
        [[nodiscard]] virtual String getName() const { return devName; }
        [[nodiscard]] virtual String getTypeName() const { return devType; }
        [[nodiscard]] virtual StringArray getOutputChannelNames() = 0;
        [[nodiscard]] virtual StringArray getInputChannelNames() = 0;
        virtual Array<double> getAvailableSampleRates() = 0;
        virtual Array<int> getAvailableBufferSizes() = 0;
        [[nodiscard]] virtual int getDefaultBufferSize() = 0;
        virtual String open (const BigInteger&, const BigInteger&, double, int) { return {}; }
        virtual void close() {}
        virtual void start (AudioIODeviceCallback*) {}
        virtual void stop() {}
        [[nodiscard]] virtual String getLastError() { return {}; }
        [[nodiscard]] virtual double getCurrentSampleRate() = 0;
        [[nodiscard]] virtual int getCurrentBufferSizeSamples() = 0;
        [[nodiscard]] virtual int getCurrentBitDepth() { return 32; }
        [[nodiscard]] virtual BigInteger getActiveOutputChannels() const = 0;
        [[nodiscard]] virtual BigInteger getActiveInputChannels() const = 0;
        [[nodiscard]] virtual int getOutputLatencyInSamples() { return 0; }
        [[nodiscard]] virtual int getInputLatencyInSamples() { return 0; }
        [[nodiscard]] virtual bool isOpen() { return false; }
        [[nodiscard]] virtual bool isPlaying() { return false; }
    private:
        String devName, devType;
    };

    class AudioIODeviceCallback
    {
    public:
        virtual ~AudioIODeviceCallback() = default;
        virtual void audioDeviceIOCallbackWithContext (const float* const* inputChannelData, int numInputChannels,
                                                       float* const* outputChannelData, int numOutputChannels,
                                                       int numSamples, const AudioIODeviceCallbackContext&) = 0;
        virtual void audioDeviceAboutToStart (AudioIODevice* device) = 0;
        virtual void audioDeviceStopped() = 0;
        virtual void audioDeviceError (const String&) {}
    };

    enum class WASAPIDeviceMode { shared = 0, exclusive, sharedLowLatency };

    class AudioIODeviceType
    {
    public:
        explicit AudioIODeviceType (const String& n) : typeName (n) {}
        virtual ~AudioIODeviceType() = default;
        [[nodiscard]] const String& getTypeName() const noexcept { return typeName; }
        virtual void scanForDevices() { devices = tq::AudioDevice::enumerateDevices(); }
        virtual StringArray getDeviceNames (bool wantInputNames = false) const
        {
            StringArray out;
            for (const auto& d : devices)
            {
                if (wantInputNames && d.inputChannels <= 0) continue;
                if (! wantInputNames && d.outputChannels <= 0) continue;
                out.add (String (d.name));
            }
            return out;
        }
        virtual int getDefaultDeviceIndex (bool wantInput) const
        {
            int idx = 0;
            for (const auto& d : devices)
            {
                if (wantInput && d.inputChannels <= 0) continue;
                if (! wantInput && d.outputChannels <= 0) continue;
                if ((wantInput && d.isDefaultInput) || (! wantInput && d.isDefaultOutput))
                    return idx;
                ++idx;
            }
            return 0;
        }
        virtual int getIndexOfDevice (AudioIODevice* dev, bool wantInput) const
        {
            if (! dev) return -1;
            return getDeviceNames (wantInput).indexOf (dev->getName());
        }
        virtual bool hasSeparateInputsAndOutputs() const { return true; }

        virtual AudioIODevice* createDevice (const String& outputDeviceName, const String& inputDeviceName)
        {
            const String chosen = outputDeviceName.isNotEmpty() ? outputDeviceName : inputDeviceName;
            if (chosen.isEmpty()) return nullptr;
            if (devices.empty()) scanForDevices();

            int inCh = 0, outCh = 0;
            Array<double> rates;
            for (const auto& d : devices)
            {
                if (inputDeviceName.isNotEmpty() && (String (d.name) == inputDeviceName || String (d.id) == inputDeviceName))
                    inCh = jmax (inCh, d.inputChannels);
                if (outputDeviceName.isNotEmpty() && (String (d.name) == outputDeviceName || String (d.id) == outputDeviceName))
                {
                    outCh = jmax (outCh, d.outputChannels);
                    for (double r : d.sampleRates) rates.addIfNotAlreadyThere (r);
                }
                if (inputDeviceName.isEmpty() && (String (d.name) == chosen || String (d.id) == chosen))
                    inCh = jmax (inCh, d.inputChannels);
            }
            if (outCh == 0 && outputDeviceName.isNotEmpty()) outCh = 2;
            if (rates.isEmpty()) rates = { 44100.0, 48000.0, 88200.0, 96000.0 };

            class ProbeDevice final : public AudioIODevice
            {
            public:
                ProbeDevice (String n, String t, int ic, int oc, Array<double> r)
                    : devName (std::move (n)), devType (std::move (t)), inCount (ic), outCount (oc), sampleRates (std::move (r)) {}
                String getName() const override { return devName; }
                String getTypeName() const override { return devType; }
                StringArray getOutputChannelNames() override
                {
                    if (outCount == 2) return { "Left", "Right" };
                    StringArray out;
                    for (int i = 0; i < outCount; ++i) out.add ("Out " + String (i + 1));
                    return out;
                }
                StringArray getInputChannelNames() override
                {
                    if (inCount == 1) return { "In 1" };
                    if (inCount == 2) return { "Left", "Right" };
                    StringArray out;
                    for (int i = 0; i < inCount; ++i) out.add ("In " + String (i + 1));
                    return out;
                }
                Array<double> getAvailableSampleRates() override { return sampleRates; }
                Array<int> getAvailableBufferSizes() override { return { 64, 128, 256, 512, 1024, 2048 }; }
                int getDefaultBufferSize() override { return 512; }
                double getCurrentSampleRate() override { return sampleRates.isEmpty() ? 48000.0 : sampleRates[0]; }
                int getCurrentBufferSizeSamples() override { return 512; }
                BigInteger getActiveOutputChannels() const override { BigInteger b; b.setRange (0, outCount, true); return b; }
                BigInteger getActiveInputChannels() const override  { BigInteger b; b.setRange (0, inCount, true); return b; }
            private:
                String devName, devType;
                int inCount = 0, outCount = 0;
                Array<double> sampleRates;
            };
            return new ProbeDevice (chosen, typeName, inCh, outCh, std::move (rates));
        }

        static AudioIODeviceType* createAudioIODeviceType_CoreAudio() { return new AudioIODeviceType ("CoreAudio"); }
        static AudioIODeviceType* createAudioIODeviceType_DirectSound() { return new AudioIODeviceType ("DirectSound"); }
        static AudioIODeviceType* createAudioIODeviceType_WASAPI (WASAPIDeviceMode) { return new AudioIODeviceType ("Windows Audio"); }
        static AudioIODeviceType* createAudioIODeviceType_ALSA() { return new AudioIODeviceType ("ALSA"); }
        static AudioIODeviceType* createAudioIODeviceType_JACK() { return new AudioIODeviceType ("JACK"); }
        static AudioIODeviceType* createDefaultDeviceType()
        {
           #if TORQ_APPLE
            return createAudioIODeviceType_CoreAudio();
           #elif TORQ_WINDOWS
            return createAudioIODeviceType_WASAPI (WASAPIDeviceMode::shared);
           #else
            return createAudioIODeviceType_ALSA();
           #endif
        }

    private:
        String typeName;
        std::vector<tq::AudioDeviceInfo> devices;
    };

    struct MidiDeviceInfo
    {
        String name;
        String identifier;
        bool operator== (const MidiDeviceInfo& o) const { return identifier == o.identifier && name == o.name; }
        bool operator!= (const MidiDeviceInfo& o) const { return ! (*this == o); }
    };

    class MidiInput;

    class MidiInputCallback
    {
    public:
        virtual ~MidiInputCallback() = default;
        virtual void handleIncomingMidiMessage (MidiInput* source, const MidiMessage& message) = 0;
    };

    class MidiInput
    {
    public:
        MidiInput (String n, String id) : devName (std::move (n)), devId (std::move (id)) {}
        ~MidiInput() { stop(); }
        [[nodiscard]] const String& getName() const noexcept { return devName; }
        [[nodiscard]] const String& getIdentifier() const noexcept { return devId; }
        void start() { if (port) port->start(); }
        void stop()  { if (port) port->stop(); }

        static Array<MidiDeviceInfo> getAvailableDevices()
        {
            Array<MidiDeviceInfo> out;
            for (const auto& d : tq::MidiInputPort::enumerateInputs())
                out.add ({ String (d.name), String (d.id) });
            return out;
        }
        static std::unique_ptr<MidiInput> openDevice (const String& id, MidiInputCallback* callback)
        {
            auto in = std::make_unique<MidiInput> (id, id);
            auto* raw = in.get();
            in->port = tq::MidiInputPort::openDevice (id.toStdString(), [raw, callback] (const MidiMessage& m) {
                if (callback) callback->handleIncomingMidiMessage (raw, m);
            });
            return in->port ? std::move (in) : nullptr;
        }
        static std::unique_ptr<MidiInput> createNewDevice (const String& name, MidiInputCallback* callback)
        {
            auto in = std::make_unique<MidiInput> (name, name);
            auto* raw = in.get();
            in->port = tq::MidiInputPort::createVirtual (name.toStdString(), [raw, callback] (const MidiMessage& m) {
                if (callback) callback->handleIncomingMidiMessage (raw, m);
            });
            return in->port ? std::move (in) : nullptr;
        }
    private:
        String devName, devId;
        std::unique_ptr<tq::MidiInputPort> port;
    };

    class MidiOutput
    {
    public:
        MidiOutput (String n, String id) : devName (std::move (n)), devId (std::move (id)) {}
        ~MidiOutput() = default;
        [[nodiscard]] const String& getName() const noexcept { return devName; }
        [[nodiscard]] const String& getIdentifier() const noexcept { return devId; }
        void sendMessageNow (const MidiMessage& m) { if (port) port->sendMessageNow (m); }

        static Array<MidiDeviceInfo> getAvailableDevices()
        {
            Array<MidiDeviceInfo> out;
            for (const auto& d : tq::MidiOutputPort::enumerateOutputs())
                out.add ({ String (d.name), String (d.id) });
            return out;
        }
        static std::unique_ptr<MidiOutput> openDevice (const String& id)
        {
            auto out = std::make_unique<MidiOutput> (id, id);
            out->port = tq::MidiOutputPort::openDevice (id.toStdString());
            return out->port ? std::move (out) : nullptr;
        }
        static std::unique_ptr<MidiOutput> createNewDevice (const String& name)
        {
            auto out = std::make_unique<MidiOutput> (name, name);
            out->port = tq::MidiOutputPort::createVirtual (name.toStdString());
            return out->port ? std::move (out) : nullptr;
        }
    private:
        String devName, devId;
        std::unique_ptr<tq::MidiOutputPort> port;
    };

    class AudioDeviceManager : public ChangeBroadcaster
    {
    public:
        struct AudioDeviceSetup
        {
            String outputDeviceName;
            String inputDeviceName;
            double sampleRate = 48000.0;
            int bufferSize = 512;
            BigInteger inputChannels;
            bool useDefaultInputChannels = true;
            BigInteger outputChannels;
            bool useDefaultOutputChannels = true;
            bool operator== (const AudioDeviceSetup& o) const
            {
                return outputDeviceName == o.outputDeviceName && inputDeviceName == o.inputDeviceName
                       && approximatelyEqual (sampleRate, o.sampleRate, 0.5) && bufferSize == o.bufferSize
                       && inputChannels == o.inputChannels && outputChannels == o.outputChannels;
            }
            bool operator!= (const AudioDeviceSetup& o) const { return ! (*this == o); }
        };

        AudioDeviceManager()
        {
            deviceTypes.add (AudioIODeviceType::createDefaultDeviceType());
            currentDevice = std::make_unique<ManagedDevice> (*this);
            inner.addAudioCallback (&audioBridge);
        }
        ~AudioDeviceManager() override
        {
            closeAudioDevice();
            inner.removeAudioCallback (&audioBridge);
        }

        String initialise (int numInputCh, int numOutputCh, const XmlElement* savedState, bool selectDefaultOnFailure,
                           const String& preferredDefault = {}, const AudioDeviceSetup* preferredSetup = nullptr)
        {
            (void) preferredDefault;
            AudioDeviceSetup desired;
            desired.sampleRate = 0.0; // 0 = preserve device's current nominal sample rate unless explicitly specified
            desired.bufferSize = 512;
            desired.inputChannels.setRange (0, jmax (0, numInputCh), true);
            desired.outputChannels.setRange (0, jmax (0, numOutputCh), true);

            if (savedState)
            {
                desired.outputDeviceName = savedState->getStringAttribute ("audioOutputDeviceName");
                desired.inputDeviceName  = savedState->getStringAttribute ("audioInputDeviceName");
                const double sr = savedState->getDoubleAttribute ("audioDeviceRate", 0.0);
                const int blk   = savedState->getIntAttribute ("audioDeviceBufferSize", 512);
                if (sr > 0.0) desired.sampleRate = sr;
                if (blk > 0) desired.bufferSize = blk;
                const String inMask = savedState->getStringAttribute ("audioDeviceInChans");
                if (inMask.isNotEmpty())
                {
                    desired.inputChannels.parseString (inMask, 2);
                    desired.useDefaultInputChannels = false;
                }
                const String outMask = savedState->getStringAttribute ("audioDeviceOutChans");
                if (outMask.isNotEmpty())
                {
                    desired.outputChannels.parseString (outMask, 2);
                    desired.useDefaultOutputChannels = false;
                }
                for (auto* child : savedState->getChildWithTagNameIterator ("MIDIINPUT"))
                {
                    const String midiId = child->getStringAttribute ("name");
                    if (midiId.isNotEmpty())
                        setMidiInputDeviceEnabled (midiId, true);
                }
            }
            if (preferredSetup)
                desired = *preferredSetup;

            auto err = setAudioDeviceSetup (desired, true);
            if (err.isNotEmpty() && selectDefaultOnFailure)
            {
                desired.outputDeviceName = {};
                desired.inputDeviceName  = {};
                desired.sampleRate = 0.0;
                err = setAudioDeviceSetup (desired, false);
            }
            return err;
        }
        String initialiseWithDefaultDevices (int numIn, int numOut) { return initialise (numIn, numOut, nullptr, true); }
        void closeAudioDevice()
        {
            inner.closeAudioDevice();
            const bool wasOpen = open;
            open = false;
            if (wasOpen)
            {
                std::vector<AudioIODeviceCallback*> copy;
                {
                    std::lock_guard<std::mutex> l (cbMu);
                    copy = callbacks;
                }
                for (auto* c : copy) c->audioDeviceStopped();
            }
        }
        void restartLastAudioDevice() { setAudioDeviceSetup (setup, false); }

        [[nodiscard]] AudioIODevice* getCurrentAudioDevice() const noexcept { return open ? currentDevice.get() : nullptr; }
        [[nodiscard]] AudioIODeviceType* getCurrentDeviceTypeObject() const noexcept { return deviceTypes.getFirst(); }
        [[nodiscard]] const OwnedArray<AudioIODeviceType>& getAvailableDeviceTypes() const noexcept { return deviceTypes; }
        void addAudioDeviceType (std::unique_ptr<AudioIODeviceType> t) { deviceTypes.add (std::move (t)); }
        void setCurrentAudioDeviceType (const String&, bool) {}
        [[nodiscard]] String getCurrentAudioDeviceType() const { return deviceTypes.isEmpty() ? String() : deviceTypes[0]->getTypeName(); }

        [[nodiscard]] AudioDeviceSetup getAudioDeviceSetup() const { return setup; }
        void getAudioDeviceSetup (AudioDeviceSetup& out) const { out = setup; }
        String setAudioDeviceSetup (const AudioDeviceSetup& newSetup, bool treatAsChosen)
        {
            setup = newSetup;
            if (setup.bufferSize <= 0) setup.bufferSize = 512;

            tq::AudioDeviceSetup tqSetup;
            tqSetup.outputDeviceName        = setup.outputDeviceName.toStdString();
            tqSetup.inputDeviceName         = setup.inputDeviceName.toStdString();
            tqSetup.sampleRate              = setup.sampleRate; // 0.0 = keep hardware default rate
            tqSetup.bufferSize              = setup.bufferSize;
            tqSetup.useDefaultInputChannels  = setup.useDefaultInputChannels;
            tqSetup.useDefaultOutputChannels = setup.useDefaultOutputChannels;

            const std::string err = inner.setAudioDeviceSetup (tqSetup, treatAsChosen);
            if (err.empty())
            {
                if (auto* dev = inner.getCurrentAudioDevice())
                {
                    setup.sampleRate = dev->currentSampleRate() > 0.0 ? dev->currentSampleRate() : 48000.0;
                    setup.bufferSize = dev->currentBufferSize();
                    const int outCh = jmax (2, dev->activeOutputChannels());
                    const int inCh  = jmax (0, dev->activeInputChannels());
                    if (setup.useDefaultOutputChannels || setup.outputChannels.isZero())
                    {
                        setup.outputChannels.clear();
                        setup.outputChannels.setRange (0, jmin (2, outCh), true);
                    }
                    else
                    {
                        setup.outputChannels.setRange (outCh, jmax (0, setup.outputChannels.getHighestBit() + 1 - outCh), false);
                    }
                    if (setup.useDefaultInputChannels)
                    {
                        if (inCh > 0 && ! setup.inputChannels.isZero())
                        {
                            setup.inputChannels.clear();
                            setup.inputChannels.setRange (0, jmin (2, inCh), true);
                        }
                    }
                    else if (inCh >= 0)
                    {
                        setup.inputChannels.setRange (inCh, jmax (0, setup.inputChannels.getHighestBit() + 1 - inCh), false);
                    }
                }
                if (setup.outputDeviceName.isEmpty())
                {
                    for (const auto& d : tq::AudioDevice::enumerateDevices())
                        if (d.isDefaultOutput) { setup.outputDeviceName = String (d.name); break; }
                }
                open = true;
            }
            else
            {
                if (setup.sampleRate <= 0.0) setup.sampleRate = 48000.0;
                const bool hasHardware = ! tq::AudioDevice::enumerateDevices().empty();
                if (hasHardware && (newSetup.outputDeviceName.isNotEmpty() || newSetup.inputDeviceName.isNotEmpty()))
                {
                    open = (inner.getCurrentAudioDevice() != nullptr);
                    return String (err);
                }
                // Headless / no-audio-hardware fallback: stay virtually open so tests & offline processing still work
                open = true;
            }

            {
                std::vector<AudioIODeviceCallback*> copy;
                {
                    std::lock_guard<std::mutex> l (cbMu);
                    copy = callbacks;
                }
                for (auto* c : copy) c->audioDeviceAboutToStart (currentDevice.get());
            }
            sendChangeMessage();
            return {};
        }

        void addAudioCallback (AudioIODeviceCallback* cb)
        {
            if (! cb) return;
            bool shouldNotify = false;
            {
                std::lock_guard<std::mutex> l (cbMu);
                if (std::find (callbacks.begin(), callbacks.end(), cb) == callbacks.end())
                {
                    callbacks.push_back (cb);
                    shouldNotify = open;
                }
            }
            if (shouldNotify) cb->audioDeviceAboutToStart (currentDevice.get());
        }
        void removeAudioCallback (AudioIODeviceCallback* cb)
        {
            if (! cb) return;
            bool removed = false;
            {
                std::lock_guard<std::mutex> l (cbMu);
                auto it = std::find (callbacks.begin(), callbacks.end(), cb);
                if (it != callbacks.end())
                {
                    callbacks.erase (it);
                    removed = true;
                }
            }
            if (removed) cb->audioDeviceStopped();
        }

        void setMidiInputDeviceEnabled (const String& id, bool enabled)
        {
            if (enabled) enabledMidiInputs.addIfNotAlreadyThere (id);
            else enabledMidiInputs.removeString (id);
            inner.setMidiInputDeviceEnabled (id.toStdString(), enabled);
        }
        [[nodiscard]] bool isMidiInputDeviceEnabled (const String& id) const { return enabledMidiInputs.contains (id); }
        void addMidiInputDeviceCallback (const String& id, MidiInputCallback* cb)
        {
            if (! cb) return;
            MidiInput* srcPtr = nullptr;
            {
                std::lock_guard<std::mutex> l (cbMu);
                if (std::find (midiCallbacks.begin(), midiCallbacks.end(), cb) == midiCallbacks.end())
                    midiCallbacks.push_back (cb);
                if (id.isNotEmpty())
                {
                    auto& holder = midiSources[id.toStdString()];
                    if (! holder)
                    {
                        String devName = id;
                        for (const auto& d : MidiInput::getAvailableDevices())
                            if (d.identifier == id || d.name == id) { devName = d.name; break; }
                        holder = std::make_unique<MidiInput> (devName, id);
                    }
                    srcPtr = holder.get();
                }
            }
            inner.addMidiInputDeviceCallback (id.toStdString(), [this, srcPtr] (const tq::MidiMessage& msg) {
                std::vector<MidiInputCallback*> copy;
                {
                    std::lock_guard<std::mutex> l (cbMu);
                    copy = midiCallbacks;
                }
                for (auto* mcb : copy)
                    if (mcb) mcb->handleIncomingMidiMessage (srcPtr, msg);
            });
        }
        void removeMidiInputDeviceCallback (const String& id, MidiInputCallback* cb)
        {
            std::lock_guard<std::mutex> l (cbMu);
            midiCallbacks.erase (std::remove (midiCallbacks.begin(), midiCallbacks.end(), cb), midiCallbacks.end());
            if (midiCallbacks.empty())
                inner.removeMidiInputDeviceCallback (id.toStdString());
        }

        [[nodiscard]] double getCpuUsage() const noexcept { return inner.getCpuUsage(); }
        [[nodiscard]] int getXRunCount() const noexcept   { return 0; }
        void playTestSound() { inner.playTestSound(); }

        [[nodiscard]] std::unique_ptr<XmlElement> createStateXml() const
        {
            auto tqXml = inner.createStateXml();
            auto xml = tqXml ? XmlElement::fromTqXml (*tqXml) : std::make_unique<XmlElement> ("DEVICESETUP");
            xml->setAttribute ("audioOutputDeviceName", setup.outputDeviceName);
            xml->setAttribute ("audioInputDeviceName", setup.inputDeviceName);
            xml->setAttribute ("audioDeviceRate", setup.sampleRate);
            xml->setAttribute ("audioDeviceBufferSize", setup.bufferSize);
            if (! setup.useDefaultInputChannels)
                xml->setAttribute ("audioDeviceInChans", setup.inputChannels.toString (2));
            if (! setup.useDefaultOutputChannels)
                xml->setAttribute ("audioDeviceOutChans", setup.outputChannels.toString (2));
            for (const auto& midiId : enabledMidiInputs)
            {
                auto* m = xml->createNewChildElement ("MIDIINPUT");
                m->setAttribute ("name", midiId);
            }
            return xml;
        }

    private:
        class AudioBridge final : public tq::AudioCallback
        {
        public:
            explicit AudioBridge (AudioDeviceManager& o) : owner (o) {}
            void audioAboutToStart (double, int bufferSize, int, int numOutputChannels) override
            {
                const int ch = jmax (2, numOutputChannels);
                const int frames = jmax (4096, bufferSize * 4);
                scratch.setSize (ch, frames, false, true, false);
            }
            void audioProcess (const float* const* inCh, int numIn, float* const* outCh, int numOut, int numSamples) override
            {
                if (! outCh || numOut <= 0 || numSamples <= 0) return;
                for (int c = 0; c < numOut; ++c)
                    if (outCh[c]) std::memset (outCh[c], 0, static_cast<size_t> (numSamples) * sizeof (float));

                AudioIODeviceCallback* stackCbs[16];
                int nCbs = 0;
                {
                    std::unique_lock<std::mutex> lk (owner.cbMu, std::try_to_lock);
                    if (! lk.owns_lock()) return;
                    for (auto* cb : owner.callbacks)
                        if (cb && nCbs < 16) stackCbs[nCbs++] = cb;
                }
                if (nCbs == 0) return;

                // Compact active input and output channels in bit order to match getActiveInputChannels()/getActiveOutputChannels()
                const float* activeIn[64];
                int nActiveIn = 0;
                const auto& inMask = owner.setup.inputChannels;
                if (inCh && numIn > 0)
                {
                    if (! inMask.isZero())
                    {
                        for (int c = 0; c < numIn && nActiveIn < 64; ++c)
                            if (inMask[c]) activeIn[nActiveIn++] = inCh[c];
                    }
                    else
                    {
                        for (int c = 0; c < numIn && nActiveIn < 64; ++c)
                            activeIn[nActiveIn++] = inCh[c];
                    }
                }

                float* activeOut[64];
                int nActiveOut = 0;
                const auto& outMask = owner.setup.outputChannels;
                if (! outMask.isZero())
                {
                    for (int c = 0; c < numOut && nActiveOut < 64; ++c)
                        if (outMask[c]) activeOut[nActiveOut++] = outCh[c];
                }
                if (nActiveOut == 0)
                {
                    for (int c = 0; c < numOut && nActiveOut < 64; ++c)
                        activeOut[nActiveOut++] = outCh[c];
                }

                const AudioIODeviceCallbackContext ctx {};
                if (nCbs == 1)
                {
                    stackCbs[0]->audioDeviceIOCallbackWithContext (activeIn, nActiveIn, activeOut, nActiveOut, numSamples, ctx);
                    return;
                }

                const int mixCh = jmin (nActiveOut, scratch.getNumChannels());
                const int mixN  = jmin (numSamples, scratch.getNumSamples());
                if (mixCh <= 0 || mixN <= 0) return;
                for (int i = 0; i < nCbs; ++i)
                {
                    scratch.clear (0, mixN);
                    stackCbs[i]->audioDeviceIOCallbackWithContext (activeIn, nActiveIn, scratch.getArrayOfWritePointers(), mixCh, mixN, ctx);
                    for (int c = 0; c < mixCh; ++c)
                    {
                        if (! activeOut[c]) continue;
                        const float* src = scratch.getReadPointer (c);
                        float* dst = activeOut[c];
                        for (int s = 0; s < mixN; ++s) dst[s] += src[s];
                    }
                }
            }
            void audioStopped() override {}
            void audioRouteChanged() override
            {
                if (auto* d = owner.inner.getCurrentAudioDevice())
                {
                    owner.setup.sampleRate = d->currentSampleRate();
                    owner.setup.bufferSize = d->currentBufferSize();
                }
               #if TORQ_IOS
                for (const auto& info : tq::AudioDevice::enumerateDevices())
                {
                    if (info.isDefaultOutput && ! info.name.empty())
                    {
                        owner.setup.outputDeviceName = String (info.name);
                        break;
                    }
                }
               #endif
                owner.sendChangeMessage();
            }
        private:
            AudioDeviceManager& owner;
            AudioBuffer<float> scratch { 2, 4096 };
        };

        class ManagedDevice final : public AudioIODevice
        {
        public:
            explicit ManagedDevice (AudioDeviceManager& o) : owner (o) {}
            String getName() const override { return owner.setup.outputDeviceName.isNotEmpty() ? owner.setup.outputDeviceName : String ("Default Output"); }
            String getTypeName() const override { return owner.getCurrentAudioDeviceType(); }
            StringArray getOutputChannelNames() override
            {
                const int n = owner.inner.getCurrentAudioDevice() ? jmax (2, owner.inner.getCurrentAudioDevice()->activeOutputChannels()) : 2;
                if (n == 2) return { "Left", "Right" };
                StringArray out;
                for (int i = 0; i < n; ++i) out.add ("Out " + String (i + 1));
                return out;
            }
            StringArray getInputChannelNames() override
            {
                const int n = owner.inner.getCurrentAudioDevice() ? jmax (0, owner.inner.getCurrentAudioDevice()->activeInputChannels()) : 2;
                if (n == 2) return { "Left", "Right" };
                StringArray out;
                for (int i = 0; i < n; ++i) out.add ("In " + String (i + 1));
                return out;
            }
            Array<double> getAvailableSampleRates() override
            {
                const String targetName = getName();
                for (const auto& d : tq::AudioDevice::enumerateDevices())
                {
                    if ((targetName.isEmpty() && d.isDefaultOutput) || String (d.name) == targetName)
                    {
                        if (! d.sampleRates.empty())
                        {
                            Array<double> rates;
                            for (double r : d.sampleRates) rates.add (r);
                            return rates;
                        }
                        break;
                    }
                }
                return { 44100.0, 48000.0, 88200.0, 96000.0 };
            }
            Array<int> getAvailableBufferSizes() override { return { 64, 128, 256, 512, 1024, 2048 }; }
            int getDefaultBufferSize() override { return 512; }
            double getCurrentSampleRate() override
            {
                if (auto* d = owner.inner.getCurrentAudioDevice()) return d->currentSampleRate();
                return owner.setup.sampleRate > 0.0 ? owner.setup.sampleRate : 48000.0;
            }
            int getCurrentBufferSizeSamples() override
            {
                if (auto* d = owner.inner.getCurrentAudioDevice()) return d->currentBufferSize();
                return owner.setup.bufferSize > 0 ? owner.setup.bufferSize : 512;
            }
            int getOutputLatencyInSamples() override
            {
                if (auto* d = owner.inner.getCurrentAudioDevice()) return d->outputLatencySamples();
                return 0;
            }
            int getInputLatencyInSamples() override
            {
                if (auto* d = owner.inner.getCurrentAudioDevice()) return d->inputLatencySamples();
                return 0;
            }
            BigInteger getActiveOutputChannels() const override { return owner.setup.outputChannels.isZero() ? BigInteger (3u) : owner.setup.outputChannels; }
            BigInteger getActiveInputChannels() const override  { return owner.setup.inputChannels; }
            bool isOpen() override { return owner.open; }
            bool isPlaying() override { return owner.open; }
        private:
            AudioDeviceManager& owner;
        };

        tq::AudioDeviceManager inner;
        AudioBridge audioBridge { *this };
        OwnedArray<AudioIODeviceType> deviceTypes;
        AudioDeviceSetup setup;
        std::unique_ptr<ManagedDevice> currentDevice;
        bool open = false;
        std::mutex cbMu;
        std::vector<AudioIODeviceCallback*> callbacks;
        std::vector<MidiInputCallback*> midiCallbacks;
        std::map<std::string, std::unique_ptr<MidiInput>> midiSources;
        StringArray enabledMidiInputs;
    };

    class AudioSourcePlayer final : public AudioIODeviceCallback
    {
    public:
        void setSource (AudioSource* s)
        {
            if (source == s) return;
            if (source && activeRate > 0.0) source->releaseResources();
            source = s;
            if (source && activeRate > 0.0) source->prepareToPlay (activeBlock, activeRate);
        }
        void setGain (float g) noexcept { gain = g; }
        void audioDeviceAboutToStart (AudioIODevice* d) override
        {
            activeRate = d ? d->getCurrentSampleRate() : 48000.0;
            activeBlock = d ? d->getCurrentBufferSizeSamples() : 512;
            if (source) source->prepareToPlay (activeBlock, activeRate);
        }
        void audioDeviceStopped() override { if (source) source->releaseResources(); }
        void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int outCh, int n, const AudioIODeviceCallbackContext&) override
        {
            if (! source || outCh <= 0 || n <= 0) return;
            AudioBuffer<float> buf (out, outCh, n);
            AudioSourceChannelInfo info (&buf, 0, n);
            source->getNextAudioBlock (info);
            if (gain != 1.0f) buf.applyGain (gain);
        }
    private:
        AudioSource* source = nullptr;
        double activeRate = 0.0;
        int activeBlock = 512;
        float gain = 1.0f;
    };

    //==========================================================================
    // AudioThumbnailCache & AudioThumbnail (forward-declares Graphics for drawChannels)
    class Graphics;
    template <typename T> class Rectangle;

    class AudioThumbnailCache
    {
    public:
        explicit AudioThumbnailCache (int maxNumThumbsToStore) : capacity (maxNumThumbsToStore) {}
        void clear() {}
        [[nodiscard]] int getCapacity() const noexcept { return capacity; }
    private:
        int capacity = 16;
    };

    class AudioThumbnail : public ChangeBroadcaster
    {
    public:
        AudioThumbnail (int sourceSamplesPerThumbSample, AudioFormatManager& fm, AudioThumbnailCache&)
            : samplesPerPoint (jmax (1, sourceSamplesPerThumbSample)), formats (fm) {}

        void clear() { peaks.clear(); totalLengthSec = 0.0; numCh = 0; sendChangeMessage(); }
        bool setSource (FileInputSource* newSource)
        {
            std::unique_ptr<FileInputSource> owned (newSource);
            clear();
            if (! owned) return false;
            std::unique_ptr<AudioFormatReader> r (formats.createReaderFor (owned->getFile()));
            if (! r || r->sampleRate <= 0.0 || r->lengthInSamples <= 0) return false;
            numCh = static_cast<int> (r->numChannels);
            totalLengthSec = static_cast<double> (r->lengthInSamples) / r->sampleRate;
            const int numPts = static_cast<int> (jmax<int64> (1, (r->lengthInSamples + samplesPerPoint - 1) / samplesPerPoint));
            peaks.assign (static_cast<size_t> (numPts), { 0.0f, 0.0f });
            AudioBuffer<float> tmp (numCh, jmin (4096, samplesPerPoint * 16));
            int64 pos = 0;
            while (pos < r->lengthInSamples)
            {
                const int n = static_cast<int> (jmin<int64> (tmp.getNumSamples(), r->lengthInSamples - pos));
                if (! r->read (&tmp, 0, n, pos, true, true)) break;
                for (int i = 0; i < n; ++i)
                {
                    const size_t idx = static_cast<size_t> ((pos + i) / samplesPerPoint);
                    if (idx >= peaks.size()) break;
                    for (int c = 0; c < numCh; ++c)
                    {
                        const float s = tmp.getSample (c, i);
                        peaks[idx].first  = jmin (peaks[idx].first, s);
                        peaks[idx].second = jmax (peaks[idx].second, s);
                    }
                }
                pos += n;
            }
            sendChangeMessage();
            return true;
        }
        [[nodiscard]] double getTotalLength() const noexcept { return totalLengthSec; }
        [[nodiscard]] int getNumChannels() const noexcept    { return numCh; }
        [[nodiscard]] bool isFullyLoaded() const noexcept    { return true; }
        void drawChannels (Graphics& g, const Rectangle<int>& area, double startTime, double endTime, float verticalZoom) const;
        void drawChannel (Graphics& g, const Rectangle<int>& area, double startTime, double endTime, int ch, float verticalZoom) const;
        [[nodiscard]] const std::vector<std::pair<float, float>>& rawPeaks() const noexcept { return peaks; }

    private:
        int samplesPerPoint = 256;
        AudioFormatManager& formats;
        int numCh = 0;
        double totalLengthSec = 0.0;
        std::vector<std::pair<float, float>> peaks;
    };
}
