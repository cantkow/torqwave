#pragma once

#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace tq
{
    /** Clean-room MIDI 1.0 message (short channel/system messages + SysEx/meta events). */
    class MidiMessage
    {
    public:
        MidiMessage() noexcept = default;

        MidiMessage (uint8_t status, uint8_t data1 = 0, uint8_t data2 = 0, double ts = 0.0) noexcept
            : timestamp (ts)
        {
            const int len = getMessageLengthFromFirstByte (status);
            raw.resize (static_cast<size_t> (len));
            if (len >= 1) raw[0] = status;
            if (len >= 2) raw[1] = data1;
            if (len >= 3) raw[2] = data2;
        }

        MidiMessage (const void* data, int numBytes, double ts = 0.0)
            : timestamp (ts)
        {
            if (data != nullptr && numBytes > 0)
            {
                const auto* b = static_cast<const uint8_t*> (data);
                raw.assign (b, b + numBytes);
            }
        }

        [[nodiscard]] static int getMessageLengthFromFirstByte (uint8_t status) noexcept
        {
            if (status < 0x80u) return 0;
            switch (status & 0xf0u)
            {
                case 0x80u: case 0x90u: case 0xa0u: case 0xb0u: case 0xe0u: return 3;
                case 0xc0u: case 0xd0u: return 2;
                case 0xf0u:
                    if (status == 0xf1u || status == 0xf3u) return 2;
                    if (status == 0xf2u) return 3;
                    return 1;
                default: return 1;
            }
        }

        [[nodiscard]] static MidiMessage noteOn (int channel, int note, float velocity) noexcept
        {
            const uint8_t v = static_cast<uint8_t> (clamp (0, 127, roundToInt (velocity * 127.0f)));
            return noteOn (channel, note, v);
        }

        [[nodiscard]] static MidiMessage noteOn (int channel, int note, uint8_t velocity) noexcept
        {
            const uint8_t ch = static_cast<uint8_t> (clamp (1, 16, channel) - 1);
            return MidiMessage (static_cast<uint8_t> (0x90u | ch),
                                static_cast<uint8_t> (clamp (0, 127, note)),
                                static_cast<uint8_t> (clamp<uint8_t> (0, 127, velocity)));
        }

        [[nodiscard]] static MidiMessage noteOff (int channel, int note, uint8_t velocity = 0) noexcept
        {
            const uint8_t ch = static_cast<uint8_t> (clamp (1, 16, channel) - 1);
            return MidiMessage (static_cast<uint8_t> (0x80u | ch),
                                static_cast<uint8_t> (clamp (0, 127, note)),
                                static_cast<uint8_t> (clamp<uint8_t> (0, 127, velocity)));
        }

        [[nodiscard]] static MidiMessage controllerEvent (int channel, int cc, int value) noexcept
        {
            const uint8_t ch = static_cast<uint8_t> (clamp (1, 16, channel) - 1);
            return MidiMessage (static_cast<uint8_t> (0xb0u | ch),
                                static_cast<uint8_t> (clamp (0, 127, cc)),
                                static_cast<uint8_t> (clamp (0, 127, value)));
        }

        [[nodiscard]] static MidiMessage pitchWheel (int channel, int position14Bit) noexcept
        {
            const uint8_t ch = static_cast<uint8_t> (clamp (1, 16, channel) - 1);
            const int v = clamp (0, 16383, position14Bit);
            return MidiMessage (static_cast<uint8_t> (0xe0u | ch),
                                static_cast<uint8_t> (v & 0x7f),
                                static_cast<uint8_t> ((v >> 7) & 0x7f));
        }

        [[nodiscard]] static MidiMessage programChange (int channel, int program) noexcept
        {
            const uint8_t ch = static_cast<uint8_t> (clamp (1, 16, channel) - 1);
            return MidiMessage (static_cast<uint8_t> (0xc0u | ch),
                                static_cast<uint8_t> (clamp (0, 127, program)));
        }

        [[nodiscard]] static MidiMessage allNotesOff (int channel) noexcept
        {
            return controllerEvent (channel, 123, 0);
        }

        [[nodiscard]] static MidiMessage allSoundOff (int channel) noexcept
        {
            return controllerEvent (channel, 120, 0);
        }

        [[nodiscard]] static MidiMessage midiStart() noexcept    { return MidiMessage (uint8_t (0xfau)); }
        [[nodiscard]] static MidiMessage midiContinue() noexcept { return MidiMessage (uint8_t (0xfbu)); }
        [[nodiscard]] static MidiMessage midiStop() noexcept     { return MidiMessage (uint8_t (0xfcu)); }
        [[nodiscard]] static MidiMessage midiClock() noexcept    { return MidiMessage (uint8_t (0xf8u)); }

        [[nodiscard]] static MidiMessage createSysExMessage (const void* sysexData, int dataSize)
        {
            std::vector<uint8_t> buf;
            buf.reserve (static_cast<size_t> (max (0, dataSize)) + 2u);
            buf.push_back (0xf0u);
            if (sysexData && dataSize > 0)
            {
                const auto* b = static_cast<const uint8_t*> (sysexData);
                buf.insert (buf.end(), b, b + dataSize);
            }
            buf.push_back (0xf7u);
            return MidiMessage (buf.data(), static_cast<int> (buf.size()));
        }

        void setChannel (int newChannel) noexcept
        {
            if (! raw.empty() && raw[0] >= 0x80u && raw[0] < 0xf0u)
                raw[0] = static_cast<uint8_t> ((raw[0] & 0xf0u) | static_cast<uint8_t> (clamp (1, 16, newChannel) - 1));
        }
        void setNoteNumber (int newNoteNumber) noexcept
        {
            if (raw.size() >= 2 && (isNoteOnOrOff() || isAftertouch()))
                raw[1] = static_cast<uint8_t> (clamp (0, 127, newNoteNumber));
        }
        [[nodiscard]] MidiMessage withTimeStamp (double newTimestamp) const noexcept
        {
            MidiMessage copy (*this);
            copy.setTimeStamp (newTimestamp);
            return copy;
        }

        [[nodiscard]] bool isChannelPressure() const noexcept { return raw.size() >= 2 && (raw[0] & 0xf0u) == 0xd0u; }
        [[nodiscard]] int getChannelPressureValue() const noexcept { return raw.size() >= 2 ? raw[1] : 0; }
        [[nodiscard]] static MidiMessage channelPressureChange (int channel, int pressure) noexcept
        {
            return MidiMessage (static_cast<uint8_t> (0xd0u | static_cast<uint8_t> (clamp (1, 16, channel) - 1)),
                                static_cast<uint8_t> (clamp (0, 127, pressure)));
        }
        [[nodiscard]] bool isAftertouch() const noexcept { return raw.size() >= 3 && (raw[0] & 0xf0u) == 0xa0u; }
        [[nodiscard]] int getAfterTouchValue() const noexcept { return raw.size() >= 3 ? raw[2] : 0; }
        [[nodiscard]] bool isMidiClock() const noexcept    { return ! raw.empty() && raw[0] == 0xf8u; }
        [[nodiscard]] bool isMidiStart() const noexcept    { return ! raw.empty() && raw[0] == 0xfau; }
        [[nodiscard]] bool isMidiContinue() const noexcept { return ! raw.empty() && raw[0] == 0xfbu; }
        [[nodiscard]] bool isMidiStop() const noexcept     { return ! raw.empty() && raw[0] == 0xfcu; }
        [[nodiscard]] bool isSongPositionPointer() const noexcept { return raw.size() >= 3 && raw[0] == 0xf2u; }
        [[nodiscard]] int getSongPositionPointerMidiBeat() const noexcept
        {
            return isSongPositionPointer() ? (static_cast<int> (raw[1] & 0x7fu) | (static_cast<int> (raw[2] & 0x7fu) << 7)) : 0;
        }
        [[nodiscard]] bool isSysEx() const noexcept { return ! raw.empty() && raw[0] == 0xf0u; }
        [[nodiscard]] const uint8_t* getSysExData() const noexcept
        {
            return (isSysEx() && raw.size() > 1) ? (raw.data() + 1) : nullptr;
        }
        [[nodiscard]] int getSysExDataSize() const noexcept
        {
            if (! isSysEx() || raw.size() < 2) return 0;
            const size_t end = (raw.back() == 0xf7u) ? (raw.size() - 1) : raw.size();
            return static_cast<int> (end - 1);
        }

        [[nodiscard]] static MidiMessage endOfTrack()
        {
            const uint8_t b[3] { 0xffu, 0x2fu, 0x00u };
            return MidiMessage (b, 3);
        }

        [[nodiscard]] static MidiMessage tempoMetaEvent (int microsecondsPerQuarterNote)
        {
            const uint32_t u = static_cast<uint32_t> (max (1, microsecondsPerQuarterNote));
            const uint8_t b[6] { 0xffu, 0x51u, 0x03u,
                                 static_cast<uint8_t> ((u >> 16) & 0xffu),
                                 static_cast<uint8_t> ((u >> 8) & 0xffu),
                                 static_cast<uint8_t> (u & 0xffu) };
            return MidiMessage (b, 6);
        }

        [[nodiscard]] static MidiMessage timeSignatureMetaEvent (int numerator, int denominator)
        {
            uint8_t dd = 0;
            int d = max (1, denominator);
            while (d > 1) { d >>= 1; ++dd; }
            const uint8_t b[7] { 0xffu, 0x58u, 0x04u, static_cast<uint8_t> (numerator), dd, 24u, 8u };
            return MidiMessage (b, 7);
        }

        [[nodiscard]] static MidiMessage keySignatureMetaEvent (int numberOfSharpsOrFlats, bool isMinorKey)
        {
            const uint8_t b[5] { 0xffu, 0x59u, 0x02u, static_cast<uint8_t> (static_cast<int8_t> (numberOfSharpsOrFlats)),
                                 static_cast<uint8_t> (isMinorKey ? 1u : 0u) };
            return MidiMessage (b, 5);
        }

        [[nodiscard]] static MidiMessage textMetaEvent (int type, std::string_view text)
        {
            std::vector<uint8_t> b;
            b.push_back (0xffu);
            b.push_back (static_cast<uint8_t> (type & 0x7fu));
            size_t len = text.size();
            uint8_t vlq[5] {};
            int vlqN = 0;
            vlq[vlqN++] = static_cast<uint8_t> (len & 0x7fu);
            while ((len >>= 7) > 0) vlq[vlqN++] = static_cast<uint8_t> ((len & 0x7fu) | 0x80u);
            for (int i = vlqN - 1; i >= 0; --i) b.push_back (vlq[i]);
            b.insert (b.end(), text.begin(), text.end());
            return MidiMessage (b.data(), static_cast<int> (b.size()));
        }
        template <typename S, typename = decltype (std::declval<const S&>().view())>
        [[nodiscard]] static MidiMessage textMetaEvent (int type, const S& text)
        {
            return textMetaEvent (type, std::string_view (text.view()));
        }

        [[nodiscard]] static MidiMessage noteOff (int channel, int note, float velocity) noexcept
        {
            return noteOff (channel, note, static_cast<uint8_t> (clamp (0, 127, roundToInt (velocity * 127.0f))));
        }

        [[nodiscard]] bool isEndOfTrackMetaEvent() const noexcept { return raw.size() >= 3 && raw[0] == 0xffu && raw[1] == 0x2fu; }
        [[nodiscard]] bool isKeySignatureMetaEvent() const noexcept { return raw.size() >= 5 && raw[0] == 0xffu && raw[1] == 0x59u; }
        [[nodiscard]] int getKeySignatureNumberOfSharpsOrFlats() const noexcept { return isKeySignatureMetaEvent() ? static_cast<int> (static_cast<int8_t> (raw[3])) : 0; }
        [[nodiscard]] bool isKeySignatureMajorKey() const noexcept { return ! isKeySignatureMetaEvent() || raw[4] == 0; }
        [[nodiscard]] static MidiMessage songPositionPointer (int positionInMidiBeats) noexcept
        {
            const int p = clamp (0, 16383, positionInMidiBeats);
            return MidiMessage (uint8_t (0xf2u), static_cast<uint8_t> (p & 0x7f), static_cast<uint8_t> ((p >> 7) & 0x7f));
        }
        [[nodiscard]] bool isTimeSignatureMetaEvent() const noexcept { return raw.size() >= 7 && raw[0] == 0xffu && raw[1] == 0x58u; }
        void getTimeSignatureInfo (int& numerator, int& denominator) const noexcept
        {
            if (isTimeSignatureMetaEvent()) { numerator = raw[3]; denominator = 1 << raw[4]; }
        }
        [[nodiscard]] bool isTrackNameEvent() const noexcept { return raw.size() >= 3 && raw[0] == 0xffu && raw[1] == 0x03u; }
        [[nodiscard]] std::string getTextFromTextMetaEvent() const
        {
            if (raw.size() < 3 || raw[0] != 0xffu) return {};
            size_t pos = 2;
            while (pos < raw.size() && (raw[pos] & 0x80u) != 0) ++pos;
            if (pos < raw.size()) ++pos;
            return pos < raw.size() ? std::string (reinterpret_cast<const char*> (raw.data() + pos), raw.size() - pos) : std::string();
        }

        [[nodiscard]] static double getMidiNoteInHertz (int noteNumber, double freqA4 = 440.0) noexcept
        {
            return freqA4 * std::pow (2.0, (noteNumber - 69) / 12.0);
        }

        [[nodiscard]] static std::string getMidiNoteName (int noteNumber, bool useSharps, bool includeOctaveNumber, int octaveNumForMiddleC = 3)
        {
            static constexpr const char* kSharp[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            static constexpr const char* kFlat[12]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
            if (noteNumber < 0) return {};
            std::string name = (useSharps ? kSharp : kFlat)[noteNumber % 12];
            if (includeOctaveNumber)
                name += std::to_string ((noteNumber / 12) + (octaveNumForMiddleC - 5));
            return name;
        }

        [[nodiscard]] bool isAllNotesOff() const noexcept { return isController() && getControllerNumber() == 123; }
        [[nodiscard]] bool isAllSoundOff() const noexcept { return isController() && getControllerNumber() == 120; }
        [[nodiscard]] bool isNoteOnOrOff() const noexcept { return isNoteOn (true) || isNoteOff (true); }

        [[nodiscard]] const uint8_t* getRawData() const noexcept { return raw.data(); }
        [[nodiscard]] int getRawDataSize() const noexcept        { return static_cast<int> (raw.size()); }
        [[nodiscard]] bool isEmpty() const noexcept              { return raw.empty(); }

        [[nodiscard]] double getTimeStamp() const noexcept       { return timestamp; }
        void setTimeStamp (double ts) noexcept                   { timestamp = ts; }

        [[nodiscard]] int getChannel() const noexcept
        {
            if (raw.empty() || raw[0] < 0x80u || raw[0] >= 0xf0u) return 0;
            return static_cast<int> ((raw[0] & 0x0fu) + 1u);
        }

        [[nodiscard]] bool isNoteOn (bool returnTrueForVelocityZero = false) const noexcept
        {
            if (raw.size() < 3 || (raw[0] & 0xf0u) != 0x90u) return false;
            return returnTrueForVelocityZero || raw[2] != 0;
        }

        [[nodiscard]] bool isNoteOff (bool returnTrueForNoteOnVelocityZero = true) const noexcept
        {
            if (raw.size() < 3) return false;
            if ((raw[0] & 0xf0u) == 0x80u) return true;
            return returnTrueForNoteOnVelocityZero && (raw[0] & 0xf0u) == 0x90u && raw[2] == 0;
        }

        [[nodiscard]] int getNoteNumber() const noexcept     { return raw.size() >= 2 ? raw[1] : 0; }
        [[nodiscard]] uint8_t getVelocity() const noexcept   { return raw.size() >= 3 ? raw[2] : 0; }
        [[nodiscard]] float getFloatVelocity() const noexcept { return static_cast<float> (getVelocity()) * (1.0f / 127.0f); }

        [[nodiscard]] bool isController() const noexcept     { return raw.size() >= 3 && (raw[0] & 0xf0u) == 0xb0u; }
        [[nodiscard]] int getControllerNumber() const noexcept { return raw.size() >= 2 ? raw[1] : 0; }
        [[nodiscard]] int getControllerValue() const noexcept  { return raw.size() >= 3 ? raw[2] : 0; }

        [[nodiscard]] bool isPitchWheel() const noexcept     { return raw.size() >= 3 && (raw[0] & 0xf0u) == 0xe0u; }
        [[nodiscard]] int getPitchWheelValue() const noexcept { return raw.size() >= 3 ? (raw[1] | (raw[2] << 7)) : 8192; }

        [[nodiscard]] bool isProgramChange() const noexcept  { return raw.size() >= 2 && (raw[0] & 0xf0u) == 0xc0u; }
        [[nodiscard]] int getProgramChangeNumber() const noexcept { return raw.size() >= 2 ? raw[1] : 0; }

        [[nodiscard]] bool isMetaEvent() const noexcept      { return raw.size() >= 2 && raw[0] == 0xffu; }
        [[nodiscard]] uint8_t getMetaEventType() const noexcept { return raw.size() >= 2 ? raw[1] : 0; }
        [[nodiscard]] bool isTempoMetaEvent() const noexcept { return raw.size() >= 6 && raw[0] == 0xffu && raw[1] == 0x51u && raw[2] == 3; }
        [[nodiscard]] double getTempoSecondsPerQuarterNote() const noexcept
        {
            if (! isTempoMetaEvent()) return 0.5;
            const uint32_t usec = (static_cast<uint32_t> (raw[3]) << 16) | (static_cast<uint32_t> (raw[4]) << 8) | raw[5];
            return static_cast<double> (usec) * 1.0e-6;
        }

    private:
        std::vector<uint8_t> raw;
        double timestamp = 0.0;
    };

    //==========================================================================
    /** Sample-stamped block MIDI event buffer (sorted by samplePosition). */
    class MidiBuffer
    {
    public:
        struct Event
        {
            int samplePosition = 0;
            MidiMessage message;
            const uint8_t* data = nullptr;
            int numBytes = 0;

            Event() = default;
            Event (int pos, MidiMessage msg)
                : samplePosition (pos), message (std::move (msg)),
                  data (message.getRawData()), numBytes (message.getRawDataSize()) {}
            Event (const Event& o)
                : samplePosition (o.samplePosition), message (o.message),
                  data (message.getRawData()), numBytes (message.getRawDataSize()) {}
            Event& operator= (const Event& o)
            {
                if (this != &o) { samplePosition = o.samplePosition; message = o.message; data = message.getRawData(); numBytes = message.getRawDataSize(); }
                return *this;
            }
            Event (Event&& o) noexcept
                : samplePosition (o.samplePosition), message (std::move (o.message)),
                  data (message.getRawData()), numBytes (message.getRawDataSize()) {}
            Event& operator= (Event&& o) noexcept
            {
                if (this != &o) { samplePosition = o.samplePosition; message = std::move (o.message); data = message.getRawData(); numBytes = message.getRawDataSize(); }
                return *this;
            }

            [[nodiscard]] const MidiMessage& getMessage() const noexcept { return message; }
        };

        void clear() noexcept { events.clear(); }
        void clear (int startSample, int numSamples)
        {
            const int endSample = startSample + numSamples;
            events.erase (std::remove_if (events.begin(), events.end(), [&] (const Event& e) {
                return e.samplePosition >= startSample && e.samplePosition < endSample;
            }), events.end());
        }
        void swapWith (MidiBuffer& other) noexcept { events.swap (other.events); }
        void ensureSize (size_t numBytes) { events.reserve (numBytes / 8u + 16u); }
        [[nodiscard]] bool isEmpty() const noexcept { return events.empty(); }
        [[nodiscard]] int getNumEvents() const noexcept { return static_cast<int> (events.size()); }

        void addEvent (const MidiMessage& msg, int samplePosition)
        {
            auto it = events.begin();
            while (it != events.end() && it->samplePosition <= samplePosition)
                ++it;
            events.emplace (it, samplePosition, msg);
        }

        void addEvent (const void* rawData, int maxBytes, int samplePosition)
        {
            addEvent (MidiMessage (rawData, maxBytes), samplePosition);
        }

        void addEvents (const MidiBuffer& other, int startSample, int numSamples, int sampleDeltaToAdd)
        {
            const int endSample = (numSamples < 0) ? std::numeric_limits<int>::max() : (startSample + numSamples);
            for (const auto& e : other.events)
                if (e.samplePosition >= startSample && e.samplePosition < endSample)
                    addEvent (e.message, e.samplePosition + sampleDeltaToAdd);
        }

        [[nodiscard]] auto begin() const noexcept  { return events.begin(); }
        [[nodiscard]] auto end() const noexcept    { return events.end(); }
        [[nodiscard]] auto cbegin() const noexcept { return events.cbegin(); }
        [[nodiscard]] auto cend() const noexcept   { return events.cend(); }

    private:
        std::vector<Event> events;
    };

    //==========================================================================
    /** Standard MIDI File (SMF format 0 / 1) reader & writer. */
    class MidiFile
    {
    public:
        struct Track
        {
            std::vector<MidiMessage> events;   // timestamps in ticks (or seconds after convertTimestampTicksToSeconds)
        };

        short ticksPerQuarterNote = 960;
        std::vector<Track> tracks;

        [[nodiscard]] bool readFromMemory (std::span<const uint8_t> bytes);
        [[nodiscard]] std::vector<uint8_t> writeToMemory() const;
        void convertTimestampTicksToSeconds();
    };
}
