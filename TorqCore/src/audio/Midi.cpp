#include "tq/Midi.h"

#include <algorithm>
#include <cstring>

namespace tq
{
namespace
{
    bool readVlq (std::span<const uint8_t> data, size_t& pos, uint32_t& out) noexcept
    {
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i)
        {
            if (pos >= data.size())
                return false;
            const uint8_t b = data[pos++];
            val = (val << 7) | (b & 0x7fu);
            if ((b & 0x80u) == 0)
            {
                out = val;
                return true;
            }
        }
        return false;
    }

    void writeVlq (std::vector<uint8_t>& out, uint32_t value)
    {
        uint8_t buf[5] {};
        int count = 0;
        buf[count++] = static_cast<uint8_t> (value & 0x7fu);
        while ((value >>= 7) > 0)
            buf[count++] = static_cast<uint8_t> ((value & 0x7fu) | 0x80u);
        for (int i = count - 1; i >= 0; --i)
            out.push_back (buf[i]);
    }
}

bool MidiFile::readFromMemory (std::span<const uint8_t> bytes)
{
    tracks.clear();
    if (bytes.size() < 14 || std::memcmp (bytes.data(), "MThd", 4) != 0)
        return false;

    const uint32_t hdrLen = ByteOrder::readBE32 (bytes.data() + 4);
    if (hdrLen < 6 || static_cast<size_t> (hdrLen) > bytes.size() - 8u)
        return false;

    const uint16_t numTracks = ByteOrder::readBE16 (bytes.data() + 10);
    ticksPerQuarterNote = static_cast<short> (ByteOrder::readBE16 (bytes.data() + 12));
    if (ticksPerQuarterNote <= 0)
        ticksPerQuarterNote = 480;

    size_t pos = 8u + static_cast<size_t> (hdrLen);
    for (uint16_t t = 0; t < numTracks && pos + 8u <= bytes.size(); ++t)
    {
        if (std::memcmp (bytes.data() + pos, "MTrk", 4) != 0)
        {
            const uint32_t skip = ByteOrder::readBE32 (bytes.data() + pos + 4);
            if (static_cast<size_t> (skip) > bytes.size() - (pos + 8u))
                break;
            pos += 8u + static_cast<size_t> (skip);
            continue;
        }
        const uint32_t trkLen = ByteOrder::readBE32 (bytes.data() + pos + 4);
        pos += 8u;
        if (static_cast<size_t> (trkLen) > bytes.size() - pos)
            return false;

        const std::span<const uint8_t> trkBytes = bytes.subspan (pos, trkLen);
        pos += trkLen;

        Track trk;
        size_t p = 0;
        double tick = 0.0;
        uint8_t runningStatus = 0;

        while (p < trkBytes.size())
        {
            uint32_t delta = 0;
            if (! readVlq (trkBytes, p, delta))
                break;
            tick += static_cast<double> (delta);
            if (p >= trkBytes.size())
                break;

            uint8_t status = trkBytes[p];
            if (status >= 0x80u)
            {
                ++p;
                if (status < 0xf0u)
                    runningStatus = status;
            }
            else
            {
                if (runningStatus == 0)
                    break;
                status = runningStatus;
            }

            if (status == 0xffu) // Meta event
            {
                if (p >= trkBytes.size()) break;
                const uint8_t metaType = trkBytes[p++];
                uint32_t metaLen = 0;
                if (! readVlq (trkBytes, p, metaLen) || static_cast<size_t> (metaLen) > trkBytes.size() - p)
                    break;
                std::vector<uint8_t> raw;
                raw.reserve (3u + static_cast<size_t> (metaLen));
                raw.push_back (0xffu);
                raw.push_back (metaType);
                writeVlq (raw, metaLen);
                raw.insert (raw.end(), trkBytes.data() + p, trkBytes.data() + p + metaLen);
                trk.events.emplace_back (raw.data(), static_cast<int> (raw.size()), tick);
                p += metaLen;
            }
            else if (status == 0xf0u || status == 0xf7u) // SysEx
            {
                uint32_t sxLen = 0;
                if (! readVlq (trkBytes, p, sxLen) || static_cast<size_t> (sxLen) > trkBytes.size() - p)
                    break;
                std::vector<uint8_t> raw;
                raw.reserve (1u + static_cast<size_t> (sxLen));
                raw.push_back (status);
                raw.insert (raw.end(), trkBytes.data() + p, trkBytes.data() + p + sxLen);
                trk.events.emplace_back (raw.data(), static_cast<int> (raw.size()), tick);
                p += sxLen;
            }
            else
            {
                const int msgLen = MidiMessage::getMessageLengthFromFirstByte (status);
                const int dataBytes = msgLen - 1;
                if (p + static_cast<size_t> (dataBytes) > trkBytes.size())
                    break;
                const uint8_t d1 = dataBytes >= 1 ? trkBytes[p++] : 0;
                const uint8_t d2 = dataBytes >= 2 ? trkBytes[p++] : 0;
                trk.events.emplace_back (status, d1, d2, tick);
            }
        }

        tracks.push_back (std::move (trk));
    }

    return ! tracks.empty();
}

std::vector<uint8_t> MidiFile::writeToMemory() const
{
    std::vector<uint8_t> out;
    auto push4 = [&out] (const char s[4]) { out.insert (out.end(), s, s + 4); };
    auto pushBE16 = [&out] (uint16_t v) { uint8_t b[2]; ByteOrder::writeBE16 (b, v); out.insert (out.end(), b, b + 2); };
    auto pushBE32 = [&out] (uint32_t v) { uint8_t b[4]; ByteOrder::writeBE32 (b, v); out.insert (out.end(), b, b + 4); };

    push4 ("MThd");
    pushBE32 (6);
    pushBE16 (tracks.size() <= 1 ? 0u : 1u);
    pushBE16 (static_cast<uint16_t> (tracks.size()));
    pushBE16 (static_cast<uint16_t> (ticksPerQuarterNote > 0 ? ticksPerQuarterNote : 480));

    for (const auto& trk : tracks)
    {
        auto sorted = trk.events;
        std::stable_sort (sorted.begin(), sorted.end(), [] (const MidiMessage& a, const MidiMessage& b) {
            return a.getTimeStamp() < b.getTimeStamp();
        });

        std::vector<uint8_t> body;
        int64_t lastTick = 0;
        bool hasEot = false;

        for (const auto& ev : sorted)
        {
            if (ev.isEmpty()) continue;
            const int64_t t = max (lastTick, static_cast<int64_t> (std::llround (ev.getTimeStamp())));
            writeVlq (body, static_cast<uint32_t> (t - lastTick));
            lastTick = t;

            const uint8_t* raw = ev.getRawData();
            const int sz = ev.getRawDataSize();
            if (raw[0] == 0xffu && sz >= 2 && raw[1] == 0x2fu)
                hasEot = true;
            body.insert (body.end(), raw, raw + sz);
        }

        if (! hasEot)
        {
            body.push_back (0x00u);
            body.push_back (0xffu);
            body.push_back (0x2fu);
            body.push_back (0x00u);
        }

        push4 ("MTrk");
        pushBE32 (static_cast<uint32_t> (body.size()));
        out.insert (out.end(), body.begin(), body.end());
    }

    return out;
}

void MidiFile::convertTimestampTicksToSeconds()
{
    struct TempoChange { double tick; double secPerQuarter; };
    std::vector<TempoChange> tempos;
    for (const auto& trk : tracks)
        for (const auto& ev : trk.events)
            if (ev.isTempoMetaEvent())
                tempos.push_back ({ ev.getTimeStamp(), ev.getTempoSecondsPerQuarterNote() });

    std::stable_sort (tempos.begin(), tempos.end(), [] (const auto& a, const auto& b) { return a.tick < b.tick; });
    const double tpq = ticksPerQuarterNote > 0 ? static_cast<double> (ticksPerQuarterNote) : 480.0;

    auto ticksToSec = [&] (double targetTick) -> double {
        double sec = 0.0;
        double curTick = 0.0;
        double spq = 0.5;   // default 120 BPM
        for (const auto& tc : tempos)
        {
            if (tc.tick >= targetTick)
                break;
            sec += ((tc.tick - curTick) / tpq) * spq;
            curTick = tc.tick;
            spq = tc.secPerQuarter;
        }
        sec += ((targetTick - curTick) / tpq) * spq;
        return sec;
    };

    for (auto& trk : tracks)
        for (auto& ev : trk.events)
            ev.setTimeStamp (ticksToSec (ev.getTimeStamp()));
}
}
