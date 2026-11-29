#pragma once

#include "tq/Math.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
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

        [[nodiscard]] static double getMidiNoteInHertz (int noteNumber, double freqA4 = 440.0) noexcept
        {
            return freqA4 * std::pow (2.0, (noteNumber - 69) / 12.0);
        }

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
        [[nodiscard]] float getFloatVelocity() const noexcept { return static_cast<float> (getVelocity()) / 127.0f; }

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
        };

        void clear() noexcept { events.clear(); }
        [[nodiscard]] bool isEmpty() const noexcept { return events.empty(); }
        [[nodiscard]] int getNumEvents() const noexcept { return static_cast<int> (events.size()); }

        void addEvent (const MidiMessage& msg, int samplePosition)
        {
            auto it = events.begin();
            while (it != events.end() && it->samplePosition <= samplePosition)
                ++it;
            events.insert (it, { samplePosition, msg });
        }

        void addEvents (const MidiBuffer& other, int startSample, int numSamples, int sampleDeltaToAdd)
        {
            const int endSample = (numSamples < 0) ? std::numeric_limits<int>::max() : (startSample + numSamples);
            for (const auto& e : other.events)
                if (e.samplePosition >= startSample && e.samplePosition < endSample)
                    addEvent (e.message, e.samplePosition + sampleDeltaToAdd);
        }

        [[nodiscard]] auto begin() const noexcept { return events.begin(); }
        [[nodiscard]] auto end() const noexcept   { return events.end(); }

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
