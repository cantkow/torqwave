#include "FlpImport.h"

#include "AudioFileIO.h"
#include "FlpEffectMap.h"
#include "SampleRateConverter.h"
#include "TrackColours.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace FlpImport
{
namespace
{
    //==========================================================================
    // Bounds-checked little-endian binary reader (zero UB, zero OOB)

    class ByteReader
    {
    public:
        explicit ByteReader (std::span<const uint8_t> s) noexcept : data (s) {}

        size_t size() const noexcept      { return data.size(); }
        size_t position() const noexcept  { return pos; }
        size_t remaining() const noexcept { return pos <= data.size() ? (data.size() - pos) : 0; }
        bool exhausted() const noexcept   { return pos >= data.size(); }

        bool skip (size_t n) noexcept
        {
            if (n > remaining())
                return false;
            pos += n;
            return true;
        }

        bool readU8 (uint8_t& out) noexcept
        {
            if (remaining() < 1)
                return false;
            out = data[pos++];
            return true;
        }

        bool readU16 (uint16_t& out) noexcept
        {
            if (remaining() < 2)
                return false;
            out = static_cast<uint16_t> (static_cast<uint16_t> (data[pos])
                                         | (static_cast<uint16_t> (data[pos + 1]) << 8));
            pos += 2;
            return true;
        }

        bool readI16 (int16_t& out) noexcept
        {
            uint16_t u = 0;
            if (! readU16 (u))
                return false;
            out = static_cast<int16_t> (u);
            return true;
        }

        bool readU32 (uint32_t& out) noexcept
        {
            if (remaining() < 4)
                return false;
            out = static_cast<uint32_t> (data[pos])
                | (static_cast<uint32_t> (data[pos + 1]) << 8)
                | (static_cast<uint32_t> (data[pos + 2]) << 16)
                | (static_cast<uint32_t> (data[pos + 3]) << 24);
            pos += 4;
            return true;
        }

        bool readI32 (int32_t& out) noexcept
        {
            uint32_t u = 0;
            if (! readU32 (u))
                return false;
            out = static_cast<int32_t> (u);
            return true;
        }

        bool readF32 (float& out) noexcept
        {
            uint32_t u = 0;
            if (! readU32 (u))
                return false;
            std::memcpy (&out, &u, sizeof (float));
            return true;
        }

        bool readF64 (double& out) noexcept
        {
            uint32_t lo = 0, hi = 0;
            if (! readU32 (lo) || ! readU32 (hi))
                return false;
            const uint64_t u = static_cast<uint64_t> (lo) | (static_cast<uint64_t> (hi) << 32);
            std::memcpy (&out, &u, sizeof (double));
            return true;
        }

        bool readSpan (size_t n, std::span<const uint8_t>& out) noexcept
        {
            if (n > remaining())
                return false;
            out = data.subspan (pos, n);
            pos += n;
            return true;
        }

        bool readVlq (size_t& out) noexcept
        {
            uint64_t acc = 0;
            for (unsigned i = 0; i < 5; ++i)
            {
                uint8_t b = 0;
                if (! readU8 (b))
                    return false;

                acc |= static_cast<uint64_t> (b & 0x7Fu) << (i * 7u);
                if ((b & 0x80u) == 0)
                {
                    if (acc > static_cast<uint64_t> (maxEventPayloadBytes))
                        return false;
                    out = static_cast<size_t> (acc);
                    return true;
                }
            }
            return false; // More than 5 VLQ bytes
        }

    private:
        std::span<const uint8_t> data;
        size_t pos = 0;
    };

    //==========================================================================
    // UTF-8 encoding helpers for ANSI/Win-1252 and UTF-16LE strings

    void appendUtf8 (std::string& dst, uint32_t cp)
    {
        if (cp == 0 || cp > 0x10FFFFu)
            return;

        if (cp <= 0x7Fu)
        {
            dst.push_back (static_cast<char> (cp));
        }
        else if (cp <= 0x7FFu)
        {
            dst.push_back (static_cast<char> (0xC0u | (cp >> 6)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
        else if (cp <= 0xFFFFu)
        {
            dst.push_back (static_cast<char> (0xE0u | (cp >> 12)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
        else
        {
            dst.push_back (static_cast<char> (0xF0u | (cp >> 18)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
    }

    // Windows-1252 mapping for 0x80..0x9F
    constexpr std::array<uint16_t, 32> kWin1252High {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
    };

    torq::String decodeAnsiString (std::span<const uint8_t> bytes)
    {
        std::string out;
        out.reserve (bytes.size());

        for (uint8_t b : bytes)
        {
            if (b == 0)
                break;

            if (b < 0x80u)
                out.push_back (static_cast<char> (b));
            else if (b <= 0x9Fu)
                appendUtf8 (out, kWin1252High[static_cast<size_t> (b - 0x80u)]);
            else
                appendUtf8 (out, static_cast<uint32_t> (b));
        }

        return torq::String (out);
    }

    torq::String decodeUtf16LeString (std::span<const uint8_t> bytes)
    {
        std::string out;
        out.reserve (bytes.size() / 2);

        const size_t units = bytes.size() / 2;
        for (size_t i = 0; i < units; ++i)
        {
            const uint16_t u = static_cast<uint16_t> (static_cast<uint16_t> (bytes[i * 2])
                                                      | (static_cast<uint16_t> (bytes[i * 2 + 1]) << 8));
            if (u == 0)
                break;

            if (u >= 0xD800u && u <= 0xDBFFu)
            {
                if (i + 1 < units)
                {
                    const uint16_t low = static_cast<uint16_t> (static_cast<uint16_t> (bytes[(i + 1) * 2])
                                                                | (static_cast<uint16_t> (bytes[(i + 1) * 2 + 1]) << 8));
                    if (low >= 0xDC00u && low <= 0xDFFFu)
                    {
                        const uint32_t cp = 0x10000u + ((static_cast<uint32_t> (u - 0xD800u) << 10)
                                                        | static_cast<uint32_t> (low - 0xDC00u));
                        appendUtf8 (out, cp);
                        ++i;
                        continue;
                    }
                }
                appendUtf8 (out, 0xFFFDu);
            }
            else if (u >= 0xDC00u && u <= 0xDFFFu)
            {
                appendUtf8 (out, 0xFFFDu);
            }
            else
            {
                appendUtf8 (out, static_cast<uint32_t> (u));
            }
        }

        return torq::String (out);
    }

    torq::String decodeFlpString (std::span<const uint8_t> bytes, bool useUtf16)
    {
        return useUtf16 ? decodeUtf16LeString (bytes) : decodeAnsiString (bytes);
    }

    void parseVersionNumbers (const torq::String& ver, int& major, int& minor, bool& useUtf16)
    {
        major = 0;
        minor = 0;
        const auto parts = torq::StringArray::fromTokens (ver.trim(), ".", "");
        if (parts.size() >= 1)
            major = parts[0].getIntValue();
        if (parts.size() >= 2)
            minor = parts[1].getIntValue();
        useUtf16 = (major > 11) || (major == 11 && minor >= 5);
    }

    //==========================================================================
    // Colour and level conversion helpers

    int nearestPaletteColour (uint32_t flBgr) noexcept
    {
        const int r = static_cast<int> (flBgr & 0xFFu);
        const int g = static_cast<int> ((flBgr >> 8) & 0xFFu);
        const int b = static_cast<int> ((flBgr >> 16) & 0xFFu);

        int bestIdx = 0;
        int bestDist = std::numeric_limits<int>::max();

        for (size_t i = 0; i < TrackColours::palette.size(); ++i)
        {
            const uint32_t argb = TrackColours::palette[i].argb;
            const int pr = static_cast<int> ((argb >> 16) & 0xFFu);
            const int pg = static_cast<int> ((argb >> 8) & 0xFFu);
            const int pb = static_cast<int> (argb & 0xFFu);
            const int dr = r - pr;
            const int dg = g - pg;
            const int db = b - pb;
            const int dist = dr * dr + dg * dg + db * db;
            if (dist < bestDist)
            {
                bestDist = dist;
                bestIdx = static_cast<int> (i);
            }
        }

        return bestIdx;
    }

    // FL mixer fader: 0..16000, unity (0 dB) at 12800, +5.6 dB at 16000.
    float flMixerVolumeToDb (int32_t value) noexcept
    {
        if (value <= 0)
            return -60.0f;

        const double ratio = std::clamp (static_cast<double> (value) / 12800.0, 0.0, 2.0);
        const double linear = std::pow (ratio, 2.9);
        const double db = 20.0 * std::log10 (std::max (linear, 1.0e-6));
        return static_cast<float> (std::clamp (db, -60.0, 12.0));
    }

    // FL channel rack volume: 0..12800, default 10000 -> 0.0 dB zone level.
    float flChannelVolumeToDb (int32_t value) noexcept
    {
        if (value <= 0)
            return -48.0f;

        const double ratio = std::clamp (static_cast<double> (value) / 10000.0, 0.0, 2.0);
        const double db = 20.0 * std::log10 (std::max (ratio, 1.0e-6));
        return static_cast<float> (std::clamp (db, -48.0, 12.0));
    }

    float flChannelPanNormalized (int32_t pan) noexcept
    {
        return static_cast<float> (std::clamp ((static_cast<double> (pan) - 6400.0) / 6400.0, -1.0, 1.0));
    }

    float flMixerPanNormalized (int32_t pan) noexcept
    {
        return static_cast<float> (std::clamp (static_cast<double> (pan) / 6400.0, -1.0, 1.0));
    }

    //==========================================================================
    // ZIP path validation & safe extraction

    bool isSafeZipRelativePath (const torq::String& rawEntryName, torq::String& normalizedOut)
    {
        torq::String norm = rawEntryName.replaceCharacter ('\\', '/');
        if (norm.isEmpty())
            return false;

        // Reject NUL bytes
        const auto stdStr = norm.toStdString();
        if (stdStr.find ('\0') != std::string::npos)
            return false;

        // Reject leading slash or Windows drive letter (e.g. "C:/...")
        if (norm.startsWithChar ('/'))
            return false;

        if (stdStr.size() >= 2 && stdStr[1] == ':' && std::isalpha (static_cast<unsigned char> (stdStr[0])))
            return false;

        // Check every path component
        const auto parts = torq::StringArray::fromTokens (norm, "/", "");
        torq::StringArray cleanParts;
        for (const auto& part : parts)
        {
            if (part.isEmpty() || part == ".")
                continue;
            if (part == "..")
                return false;
            cleanParts.add (part);
        }

        if (cleanParts.isEmpty())
            return false;

        normalizedOut = cleanParts.joinIntoString ("/");
        return true;
    }

    bool isMacOsMetadataPath (const torq::String& normalizedPath)
    {
        return normalizedPath.startsWithIgnoreCase ("__MACOSX/")
            || normalizedPath.equalsIgnoreCase ("__MACOSX")
            || normalizedPath.endsWithIgnoreCase ("/.DS_Store")
            || normalizedPath.equalsIgnoreCase (".DS_Store");
    }

    //==========================================================================
    // Stage 1 parser helpers

    FlpChannel* getOrCreateChannel (FlpProject& proj, int index)
    {
        if (index < 0 || static_cast<size_t> (index) >= maxChannels)
            return nullptr;

        for (auto& ch : proj.channels)
            if (ch.index == index)
                return &ch;

        if (proj.channels.size() >= maxChannels)
            return nullptr;

        FlpChannel ch;
        ch.index = index;
        proj.channels.push_back (std::move (ch));
        return &proj.channels.back();
    }

    FlpPattern* getOrCreatePattern (FlpProject& proj, int id)
    {
        if (id <= 0 || static_cast<size_t> (id) > maxPatterns)
            return nullptr;

        for (auto& p : proj.patterns)
            if (p.id == id)
                return &p;

        if (proj.patterns.size() >= maxPatterns)
            return nullptr;

        FlpPattern p;
        p.id = id;
        proj.patterns.push_back (std::move (p));
        return &proj.patterns.back();
    }

    FlpArrangement& getOrCreateArrangement (FlpProject& proj, uint32_t arrId)
    {
        for (auto& a : proj.arrangements)
            if (a.id == arrId)
                return a;

        FlpArrangement a;
        a.id = arrId;
        proj.arrangements.push_back (std::move (a));
        return proj.arrangements.back();
    }

    FlpMixerInsert* getOrCreateMixerInsert (FlpProject& proj, int index)
    {
        if (index < 0 || static_cast<size_t> (index) >= maxMixerInserts)
            return nullptr;

        for (auto& ins : proj.mixerInserts)
            if (ins.index == index)
                return &ins;

        if (proj.mixerInserts.size() >= maxMixerInserts)
            return nullptr;

        FlpMixerInsert ins;
        ins.index = index;
        proj.mixerInserts.push_back (std::move (ins));
        return &proj.mixerInserts.back();
    }

    uint32_t normalizePlaylistTrackIndex (uint32_t rawTrack, int versionMajor) noexcept
    {
        if (rawTrack == 0)
            return 1;

        if (versionMajor >= 20 && rawTrack >= 250 && rawTrack <= 500)
        {
            const uint32_t inverted = 500u - rawTrack;
            return inverted > 0 ? inverted : 1u;
        }

        if (versionMajor >= 11 && versionMajor < 20 && rawTrack >= 100 && rawTrack <= 199)
        {
            const uint32_t inverted = 199u - rawTrack;
            return inverted > 0 ? inverted : 1u;
        }

        return rawTrack;
    }

    void parseChannelBasicParams (FlpChannel& ch, std::span<const uint8_t> payload)
    {
        ByteReader r (payload);
        int32_t pan = 6400;
        int32_t vol = 10000;
        int32_t pitch = 0;

        if (r.readI32 (pan))
            ch.pan = std::clamp (pan, 0, 12800);
        if (r.readI32 (vol))
            ch.volume = std::clamp (vol, 0, 12800);
        if (r.readI32 (pitch))
            ch.pitchCents = std::clamp (pitch, -4800, 4800);

        // Optional extended fields in BasicChanParams (flags, cut/cutBy, root, sample flags)
        uint32_t flags = 0;
        if (r.readU32 (flags))
        {
            uint16_t cut = 0, cutBy = 0;
            if (r.readU16 (cut) && r.readU16 (cutBy))
            {
                if (cut < 256)
                    ch.cutGroup = static_cast<int> (cut);
                if (cutBy < 256)
                    ch.cutByGroup = static_cast<int> (cutBy);
            }

            uint8_t root = 0, sampleFlags = 0;
            if (r.readU8 (root))
            {
                if (root > 0 && root <= 127)
                    ch.rootNote = static_cast<int> (root);
            }
            if (r.readU8 (sampleFlags))
            {
                if ((sampleFlags & 0x01u) != 0)
                    ch.reverse = true;
                if ((sampleFlags & 0x02u) != 0)
                {
                    ch.useLoopPoints = true;
                    if (ch.loopType == 0)
                        ch.loopType = 1;
                }
                if ((sampleFlags & 0x04u) != 0)
                {
                    ch.useLoopPoints = true;
                    ch.loopType = 2;
                }
            }
        }
    }

    void parseChannelExtendedParams (FlpChannel& ch, std::span<const uint8_t> payload)
    {
        ByteReader r (payload);
        uint32_t flags = 0;
        int32_t root = 0;
        uint16_t cut = 0, cutBy = 0;
        int32_t fineCents = 0;

        if (! r.readU32 (flags))
            return;

        if ((flags & 0x01u) != 0)
            ch.reverse = true;
        if ((flags & 0x02u) != 0)
        {
            ch.useLoopPoints = true;
            if (ch.loopType == 0)
                ch.loopType = 1;
        }
        if ((flags & 0x04u) != 0)
        {
            ch.useLoopPoints = true;
            ch.loopType = 2;
        }

        if (r.readI32 (root) && root >= 0 && root <= 127)
        {
            if (root > 0 || (flags & 0x08u) != 0)
                ch.rootNote = root;
        }

        if (r.readU16 (cut) && r.readU16 (cutBy))
        {
            if (cut > 0 && cut < 256)
                ch.cutGroup = static_cast<int> (cut);
            if (cutBy > 0 && cutBy < 256)
                ch.cutByGroup = static_cast<int> (cutBy);
        }

        if (r.readI32 (fineCents) && fineCents >= -4800 && fineCents <= 4800)
        {
            if (fineCents != 0)
                ch.pitchCents = std::clamp (ch.pitchCents + fineCents, -4800, 4800);
        }
    }

    void parseChannelSampleParams (FlpChannel& ch, std::span<const uint8_t> payload)
    {
        ByteReader r (payload);
        float startNorm = 0.0f;
        float endNorm = 1.0f;
        float trim = 0.0f;
        int32_t pitchCents = 0;
        uint32_t flags = 0;

        if (r.readF32 (startNorm) && std::isfinite (startNorm) && startNorm >= 0.0f && startNorm <= 1.0f)
            ch.sampleStartNorm = startNorm;

        if (r.readF32 (endNorm) && std::isfinite (endNorm) && endNorm > 0.0f && endNorm <= 1.0f)
            ch.sampleEndNorm = std::max (ch.sampleStartNorm, endNorm);

        if (r.readF32 (trim) && std::isfinite (trim) && trim >= 0.0f && trim <= 1.0f)
            ch.trimThreshold = trim;

        if (r.readI32 (pitchCents) && pitchCents >= -4800 && pitchCents <= 4800 && pitchCents != 0)
            ch.pitchCents = pitchCents;

        if (r.readU32 (flags))
        {
            if ((flags & 0x01u) != 0)
                ch.reverse = true;
            if ((flags & 0x02u) != 0)
            {
                ch.useLoopPoints = true;
                if (ch.loopType == 0)
                    ch.loopType = 1;
            }
            if ((flags & 0x04u) != 0)
            {
                ch.useLoopPoints = true;
                ch.loopType = 2;
            }
        }
    }

    void parsePianoRollNotes (FlpPattern& pat, std::span<const uint8_t> payload, torq::StringArray& warnings)
    {
        constexpr size_t kRecordBytes = 24;
        ByteReader r (payload);
        while (r.remaining() >= kRecordBytes)
        {
            if (pat.notes.size() >= maxNotesPerPattern)
            {
                warnings.addIfNotAlreadyThere ("Pattern " + torq::String (pat.id) + " exceeded maximum note limit (" + torq::String (static_cast<int> (maxNotesPerPattern)) + ").");
                break;
            }

            FlpNote n;
            uint16_t key = 60;
            uint8_t u1 = 0;
            (void) r.readU32 (n.position);
            (void) r.readU16 (n.flags);
            (void) r.readU16 (n.rackChannel);
            (void) r.readU32 (n.length);
            (void) r.readU16 (key);
            (void) r.readU16 (n.group);
            (void) r.readU8 (n.finePitch);
            (void) r.readU8 (u1);
            (void) r.readU8 (n.release);
            (void) r.readU8 (n.midiChannel);
            (void) r.readU8 (n.pan);
            (void) r.readU8 (n.velocity);
            (void) r.readU8 (n.modX);
            (void) r.readU8 (n.modY);

            n.key = static_cast<uint16_t> (std::min<uint16_t> (key, 127u));
            n.midiChannel = static_cast<uint8_t> (n.midiChannel & 0x0Fu);
            pat.notes.push_back (n);
        }
    }

    void parsePatternEditEvents (FlpPattern& pat, std::span<const uint8_t> payload)
    {
        constexpr size_t kRecordBytes = 12;
        ByteReader r (payload);
        while (r.remaining() >= kRecordBytes)
        {
            if (pat.editEvents.size() >= maxEditEvents)
                break;

            FlpEditEvent ev;
            (void) r.readU32 (ev.position);
            (void) r.readU32 (ev.targetId);
            (void) r.readI32 (ev.value);
            pat.editEvents.push_back (ev);
        }
    }

    void parsePlaylistItems (FlpArrangement& arr, std::span<const uint8_t> payload, int versionMajor, torq::StringArray& warnings)
    {
        constexpr size_t kRecordBytes = 32;
        ByteReader r (payload);
        while (r.remaining() >= kRecordBytes)
        {
            if (arr.items.size() >= maxPlaylistItems)
            {
                warnings.addIfNotAlreadyThere ("Playlist exceeded maximum clip limit (" + torq::String (static_cast<int> (maxPlaylistItems)) + ").");
                break;
            }

            FlpPlaylistItem item;
            uint32_t rawTrack = 0;
            uint16_t unk1 = 0, unk2 = 0;
            uint32_t rawStartOff = 0, rawEndOff = 0;

            (void) r.readU32 (item.position);
            (void) r.readU16 (item.patternBase);
            (void) r.readU16 (item.itemIndex);
            (void) r.readU32 (item.length);
            (void) r.readU32 (rawTrack);
            (void) r.readU16 (item.group);
            (void) r.readU16 (unk1);
            (void) r.readU16 (item.flags);
            (void) r.readU16 (unk2);
            (void) r.readU32 (rawStartOff);
            (void) r.readU32 (rawEndOff);

            item.trackIndex = normalizePlaylistTrackIndex (rawTrack, versionMajor);

            if (item.isPattern())
            {
                item.startOffsetTicks = static_cast<int32_t> (rawStartOff);
                item.endOffsetTicks = static_cast<int32_t> (rawEndOff);
            }
            else
            {
                float s = -1.0f, e = -1.0f;
                std::memcpy (&s, &rawStartOff, sizeof (float));
                std::memcpy (&e, &rawEndOff, sizeof (float));
                item.startOffsetSec = std::isfinite (s) ? s : -1.0f;
                item.endOffsetSec = std::isfinite (e) ? e : -1.0f;
            }

            arr.items.push_back (item);
        }
    }

    void parsePlaylistTrackInfo (FlpArrangement& arr, std::span<const uint8_t> payload, bool useUtf16)
    {
        ByteReader r (payload);
        uint32_t index = 0;
        uint32_t color = 0;
        int32_t icon = 0;
        uint8_t enabled = 1;

        if (! r.readU32 (index))
            return;

        FlpPlaylistTrack track;
        track.index = index > 0 ? index : 1u;

        if (r.readU32 (color))
        {
            track.colorBgr = color;
            track.hasColor = (color != 0);
        }
        (void) r.readI32 (icon);
        track.icon = icon;

        if (r.readU8 (enabled))
            track.enabled = (enabled != 0);

        if (r.remaining() > 0)
        {
            std::span<const uint8_t> nameSpan;
            if (r.readSpan (r.remaining(), nameSpan))
            {
                // Decode optional trailing name string
                const auto decoded = decodeFlpString (nameSpan, useUtf16).trim();
                bool printable = decoded.isNotEmpty();
                for (unsigned char c : decoded.toStdString())
                {
                    if (c < 0x20u && c != '\t')
                    {
                        printable = false;
                        break;
                    }
                }
                if (printable)
                    track.name = decoded;
            }
        }

        for (auto& existing : arr.tracks)
        {
            if (existing.index == track.index)
            {
                existing = std::move (track);
                return;
            }
        }

        if (arr.tracks.size() < maxChannels)
            arr.tracks.push_back (std::move (track));
    }

    void parseTimeMarker (FlpArrangement& arr, std::span<const uint8_t> payload, bool useUtf16)
    {
        ByteReader r (payload);
        uint32_t pos = 0;
        uint8_t type = 0, num = 0, den = 0, flags = 0;

        if (! r.readU32 (pos))
            return;

        (void) r.readU8 (type);
        (void) r.readU8 (num);
        (void) r.readU8 (den);
        (void) r.readU8 (flags);

        FlpTimeMarker m;
        m.positionTicks = pos;
        m.type = type;
        m.numerator = num;
        m.denominator = den;

        if (r.remaining() > 0)
        {
            std::span<const uint8_t> nameSpan;
            if (r.readSpan (r.remaining(), nameSpan))
                m.name = decodeFlpString (nameSpan, useUtf16).trim();
        }

        if (arr.markers.size() < 4096u)
            arr.markers.push_back (std::move (m));
    }

    void parseMixerParams (FlpProject& proj, std::span<const uint8_t> payload)
    {
        constexpr size_t kRecordBytes = 12;
        ByteReader r (payload);
        while (r.remaining() >= kRecordBytes)
        {
            uint32_t msg = 0;
            uint8_t paramId = 0;
            uint8_t srcInsert = 0;
            uint8_t dstInsert = 0;
            uint8_t flags = 0;
            int32_t value = 0;

            (void) r.readU32 (msg);
            (void) r.readU8 (paramId);
            (void) r.readU8 (srcInsert);
            (void) r.readU8 (dstInsert);
            (void) r.readU8 (flags);
            (void) r.readI32 (value);

            auto* ins = getOrCreateMixerInsert (proj, static_cast<int> (srcInsert));
            if (ins == nullptr)
                continue;

            switch (paramId)
            {
                case 0xC0u: // Volume (0..16000, 12800 = 0 dB)
                    ins->volume = std::clamp (value, 0, 16000);
                    break;
                case 0xC1u: // Pan (-6400..+6400)
                    ins->pan = std::clamp (value, -6400, 6400);
                    break;
                case 0xC2u: // Stereo separation (-64..+64)
                    ins->stereoSep = std::clamp (value, -64, 64);
                    break;
                case 0xC3u: // Flags bitmask (bit 0 = mute, bit 1 = solo, bit 2 = invertPolarity)
                    ins->muted = (value & 0x01) != 0;
                    ins->solo = (value & 0x02) != 0;
                    ins->invertPolarity = (value & 0x04) != 0;
                    break;
                case 0xC4u: // Send level from srcInsert -> dstInsert
                {
                    if (static_cast<size_t> (dstInsert) < maxMixerInserts && dstInsert != srcInsert)
                    {
                        bool updated = false;
                        for (auto& rt : ins->routes)
                        {
                            if (rt.targetInsert == static_cast<int> (dstInsert))
                            {
                                rt.sendLevel = std::clamp (value, 0, 16000);
                                updated = true;
                                break;
                            }
                        }
                        if (! updated)
                        {
                            ins->routes.push_back ({ static_cast<int> (dstInsert), std::clamp (value, 0, 16000) });
                            ins->hasExplicitRoutes = true;
                        }
                    }
                    break;
                }
                case 0xC5u: // FX slot enabled / bypassed (dstInsert = slot index 0..15, value != 0 = enabled)
                {
                    const int slotIdx = static_cast<int> (dstInsert);
                    if (slotIdx >= 0 && slotIdx < 16)
                    {
                        for (auto& slot : ins->fxSlots)
                        {
                            if (slot.slotIndex == slotIdx)
                            {
                                slot.enabled = (value != 0);
                                break;
                            }
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }

    void parseAutomationClipData (FlpProject& proj, int channelIndex, std::span<const uint8_t> payload)
    {
        if (channelIndex < 0 || static_cast<size_t> (channelIndex) >= maxChannels || payload.size() < 16)
            return;

        auto readU32At = [&] (size_t off) -> uint32_t
        {
            if (off + 4 > payload.size())
                return 0;
            return static_cast<uint32_t> (payload[off])
                 | (static_cast<uint32_t> (payload[off + 1]) << 8)
                 | (static_cast<uint32_t> (payload[off + 2]) << 16)
                 | (static_cast<uint32_t> (payload[off + 3]) << 24);
        };

        auto readF32At = [&] (size_t off) -> float
        {
            const uint32_t u = readU32At (off);
            float f = 0.0f;
            std::memcpy (&f, &u, sizeof (float));
            return f;
        };

        constexpr size_t kPointBytes = 24;
        size_t pointsOffset = 0;
        uint32_t pointCount = 0;
        float minVal = 0.0f;
        float maxVal = 1.0f;
        bool foundLayout = false;

        // Layout A: 20-byte header [u32 version, u32 flags, f32 minVal, f32 maxVal, u32 count] + count * 24 bytes
        if (payload.size() >= 20)
        {
            const uint32_t cnt20 = readU32At (16);
            const float mn = readF32At (8);
            const float mx = readF32At (12);
            const size_t needed = 20u + static_cast<size_t> (cnt20) * kPointBytes;
            if (cnt20 <= maxAutoPoints && needed <= payload.size() && (payload.size() - needed) <= 64u)
            {
                const bool exactMatch = (payload.size() == needed);
                const bool saneRange = std::isfinite (mn) && std::isfinite (mx)
                                       && mn >= -1000.0f && mn <= 1000.0f
                                       && mx >= -1000.0f && mx <= 1000.0f
                                       && (mn != 0.0f || mx != 0.0f);
                if (exactMatch || saneRange)
                {
                    pointsOffset = 20;
                    pointCount = cnt20;
                    if (saneRange)
                    {
                        minVal = mn;
                        maxVal = mx;
                    }
                    foundLayout = true;
                }
            }
        }

        // Layout B: 24-byte FL 12+ header (pointCount at offset 20) + count * 24 bytes + optional trailer
        if (! foundLayout && payload.size() >= 24)
        {
            const uint32_t cnt24 = readU32At (20);
            const size_t needed = 24u + static_cast<size_t> (cnt24) * kPointBytes;
            if (cnt24 > 0 && cnt24 <= maxAutoPoints && needed <= payload.size() && (payload.size() - needed) <= 128u)
            {
                pointsOffset = 24;
                pointCount = cnt24;
                if (payload.size() >= needed + 24)
                {
                    const float trMin = readF32At (needed + 16);
                    const float trMax = readF32At (needed + 20);
                    if (std::isfinite (trMin) && std::isfinite (trMax)
                        && trMin >= 0.0f && trMin <= 1.0f && trMax >= 0.0f && trMax <= 1.0f
                        && (trMin != 0.0f || trMax != 0.0f))
                    {
                        minVal = trMin;
                        maxVal = trMax;
                    }
                }
                foundLayout = true;
            }
        }

        // Layout C: 16-byte header (pointCount at offset 12) + count * 24 bytes + optional trailer
        if (! foundLayout && payload.size() >= 16)
        {
            const uint32_t cnt16 = readU32At (12);
            const size_t needed = 16u + static_cast<size_t> (cnt16) * kPointBytes;
            if (cnt16 > 0 && cnt16 <= maxAutoPoints && needed <= payload.size() && (payload.size() - needed) <= 128u)
            {
                pointsOffset = 16;
                pointCount = cnt16;
                if (payload.size() >= needed + 8)
                {
                    const float trMin = readF32At (needed);
                    const float trMax = readF32At (needed + 4);
                    if (std::isfinite (trMin) && std::isfinite (trMax)
                        && trMin >= 0.0f && trMin <= 1.0f && trMax >= 0.0f && trMax <= 1.0f
                        && (trMin != 0.0f || trMax != 0.0f))
                    {
                        minVal = trMin;
                        maxVal = trMax;
                    }
                }
                foundLayout = true;
            }
        }

        if (! foundLayout)
            return;

        FlpAutomationClip clip;
        clip.channelIndex = channelIndex;
        clip.minVal = minVal;
        clip.maxVal = maxVal;
        clip.points.reserve (static_cast<size_t> (pointCount));

        ByteReader r (payload.subspan (pointsOffset));
        double accumBeats = 0.0;
        for (uint32_t i = 0; i < pointCount; ++i)
        {
            if (r.remaining() < kPointBytes)
                break;

            double deltaBeats = 0.0;
            double value = 0.0;
            float tension = 0.0f;
            uint32_t rawMode = 0;

            (void) r.readF64 (deltaBeats);
            (void) r.readF64 (value);
            (void) r.readF32 (tension);
            (void) r.readU32 (rawMode);

            if (! std::isfinite (deltaBeats) || deltaBeats < 0.0)
                deltaBeats = 0.0;
            if (deltaBeats > 100000.0)
                deltaBeats = 100000.0;
            accumBeats = std::min (accumBeats + deltaBeats, 1000000.0);

            if (! std::isfinite (value))
                value = 0.0;
            value = std::clamp (value, 0.0, 1.0);

            if (! std::isfinite (tension))
                tension = 0.0f;
            tension = std::clamp (tension, -1.0f, 1.0f);

            FlpAutoPoint pt;
            pt.timeBeats = accumBeats;
            pt.value = value;
            pt.tension = tension;
            pt.mode = static_cast<uint8_t> (rawMode & 0x07u);
            clip.points.push_back (pt);
        }

        // Ensure channel is typed as automation when unset
        if (auto* ch = getOrCreateChannel (proj, channelIndex))
            if (ch->type == ChannelType::sampler && ch->samplePath.isEmpty() && ch->pluginDll.isEmpty())
                ch->type = ChannelType::automation;

        for (auto& existing : proj.automationClips)
        {
            if (existing.channelIndex == channelIndex)
            {
                existing = std::move (clip);
                return;
            }
        }

        if (proj.automationClips.size() < maxAutoClips)
            proj.automationClips.push_back (std::move (clip));
    }

    void parseSingleAutomationLink (FlpProject& proj, std::span<const uint8_t> rec)
    {
        if (rec.size() < 8 || proj.automationLinks.size() >= maxAutoLinks)
            return;

        ByteReader r (rec);
        uint16_t flags = 0;
        uint16_t rawChan = 0;
        uint16_t paramId = 0;
        uint16_t targetId = 0;

        (void) r.readU16 (flags);
        (void) r.readU16 (rawChan);
        (void) r.readU16 (paramId);
        (void) r.readU16 (targetId);

        if (rawChan == 0xFFFFu)
            return; // External MIDI link, not an internal automation clip

        const int autoCh = static_cast<int> (rawChan & 0x7FFFu);
        if (autoCh < 0 || static_cast<size_t> (autoCh) >= maxChannels)
            return;

        FlpAutomationLink link;
        link.autoChannelIndex = autoCh;
        link.paramId = paramId;

        if ((targetId == 0x8000u || targetId == 0x0000u) && paramId == 5u)
        {
            link.isTempo = true;
        }
        else if ((targetId >= 0x4000u && targetId < 0x6000u) || (targetId >= 0x0040u && targetId < 0x2000u))
        {
            const uint16_t base = (targetId >= 0x4000u) ? 0x4000u : 0x0040u;
            const int insIdx = static_cast<int> ((targetId - base) >> 6);
            const int subSlot = static_cast<int> ((targetId - base) & 0x3Fu);

            if (insIdx < 0 || static_cast<size_t> (insIdx) >= maxMixerInserts)
                return;

            link.targetMixerInsert = insIdx;

            if (paramId == 0x00C0u || paramId == 0xC000u || (subSlot == 0x3Fu && paramId == 0u))
                link.isVolume = true;
            else if (paramId == 0x00C1u || paramId == 0xC001u || (subSlot == 0x3Fu && paramId == 1u))
                link.isPan = true;
            else if (subSlot < 16)
                link.targetFxSlot = subSlot;
            else
                return;
        }
        else if ((targetId >= 0x2000u && targetId < 0x4000u) || targetId < 0x0040u)
        {
            const int chIdx = (targetId >= 0x2000u)
                                ? static_cast<int> (targetId - 0x2000u)
                                : static_cast<int> (targetId);
            if (chIdx < 0 || static_cast<size_t> (chIdx) >= maxChannels)
                return;

            link.targetChannel = chIdx;
            if (paramId == 0u)
                link.isVolume = true;
            else if (paramId == 1u)
                link.isPan = true;
        }
        else
        {
            return;
        }

        proj.automationLinks.push_back (link);
    }

    void parseAutomationLink (FlpProject& proj, std::span<const uint8_t> payload)
    {
        if (payload.size() < 8)
            return;

        if (payload.size() >= 40 && (payload.size() % 20u) == 0)
        {
            for (size_t off = 0; off + 20u <= payload.size(); off += 20u)
                parseSingleAutomationLink (proj, payload.subspan (off, 20u));
        }
        else
        {
            parseSingleAutomationLink (proj, payload);
        }
    }

    //==========================================================================
    // FL Automation Clip curve evaluation & adaptive resampling

    double evaluateClipAtBeat (const FlpAutomationClip& clip, double beat) noexcept
    {
        if (clip.points.empty())
            return 0.0;

        if (beat <= clip.points.front().timeBeats)
            return clip.points.front().value;

        if (beat >= clip.points.back().timeBeats)
            return clip.points.back().value;

        for (size_t i = 0; i + 1 < clip.points.size(); ++i)
        {
            const auto& p0 = clip.points[i];
            const auto& p1 = clip.points[i + 1];
            if (beat <= p1.timeBeats)
            {
                const double dt = p1.timeBeats - p0.timeBeats;
                if (dt <= 1.0e-9)
                    return p1.value;

                const double u = std::clamp ((beat - p0.timeBeats) / dt, 0.0, 1.0);
                return evaluateAutomationCurve (u, p0.value, p1.value, p0.tension, p0.mode);
            }
        }

        return clip.points.back().value;
    }

    template <typename ValueMapper>
    void sampleAutomationSegment (std::vector<AutomationPoint>& dst,
                                  const Metronome::TempoMap& tempoMap,
                                  double sessionStartBeat,
                                  double clipOffsetBeats,
                                  double segStartBeat,
                                  double segEndBeat,
                                  double clipA,
                                  double clipB,
                                  double y0,
                                  double y1,
                                  float tension,
                                  uint8_t mode,
                                  float minVal,
                                  float maxVal,
                                  const ValueMapper& mapValue,
                                  float valueSpan)
    {
        constexpr size_t kMaxEnvelopePoints = 65536u;
        if (dst.size() >= kMaxEnvelopePoints || clipB < clipA)
            return;

        auto beatToFrame = [&] (double clipBeat) -> torq::int64
        {
            const double sb = sessionStartBeat + (clipBeat - clipOffsetBeats);
            return std::max<torq::int64> (0, tempoMap.frameAtBeatPosition (std::max (0.0, sb)));
        };

        auto evalMapped = [&] (double u) -> float
        {
            const double rawY = evaluateAutomationCurve (u, y0, y1, tension, mode);
            const double ranged = static_cast<double> (minVal) + rawY * (static_cast<double> (maxVal) - static_cast<double> (minVal));
            return mapValue (ranged);
        };

        const double dt = segEndBeat - segStartBeat;
        const double uStart = (dt > 1.0e-9) ? std::clamp ((clipA - segStartBeat) / dt, 0.0, 1.0) : 0.0;
        const double uEnd = (dt > 1.0e-9) ? std::clamp ((clipB - segStartBeat) / dt, 0.0, 1.0) : 1.0;

        const torq::int64 fStart = beatToFrame (clipA);
        const torq::int64 fEnd = beatToFrame (clipB);

        auto pushPoint = [&] (torq::int64 frame, float val)
        {
            if (dst.size() >= kMaxEnvelopePoints)
                return;
            if (! dst.empty() && dst.back().frame == frame && std::abs (dst.back().value - val) < 1.0e-5f)
                return;
            dst.push_back ({ frame, val });
        };

        if (dt <= 1.0e-9 || fEnd <= fStart)
        {
            pushPoint (fStart, evalMapped (uEnd));
            return;
        }

        const auto curveMode = static_cast<AutoCurveMode> (mode & 0x07u);

        // Hold mode: flat step, jump at end of segment (if segment end wasn't clipped early)
        if (curveMode == AutoCurveMode::hold)
        {
            const float vHold = evalMapped (0.0);
            pushPoint (fStart, vHold);
            if (uEnd >= 1.0 - 1.0e-9)
            {
                if (fEnd > fStart + 1)
                    pushPoint (fEnd - 1, vHold);
                pushPoint (fEnd, evalMapped (1.0));
            }
            else
            {
                pushPoint (fEnd, vHold);
            }
            return;
        }

        // Pure linear or flat segment: keep sparse (endpoints only)
        const bool isLinearMode = (curveMode == AutoCurveMode::singleCurve || curveMode == AutoCurveMode::doubleCurve)
                                  && std::abs (tension) < 1.0e-4f;
        const bool isFlat = std::abs (y1 - y0) < 1.0e-6;
        if (isLinearMode || isFlat)
        {
            pushPoint (fStart, evalMapped (uStart));
            pushPoint (fEnd, evalMapped (uEnd));
            return;
        }

        // Adaptive recursive subdivision for curved / oscillatory modes (< 0.4% error)
        const float tol = std::max (1.0e-5f, 0.004f * std::max (1.0e-4f, valueSpan));

        std::function<void (double, double, torq::int64, torq::int64, float, float, int)> subdivide =
            [&] (double uA, double uB, torq::int64 fA, torq::int64 fB, float vA, float vB, int depth)
        {
            if (dst.size() >= kMaxEnvelopePoints)
                return;

            if (depth >= 8 || (fB - fA) <= automationStepFrames * 2)
            {
                pushPoint (fB, vB);
                return;
            }

            const double uM = 0.5 * (uA + uB);
            const double uQ1 = 0.25 * (3.0 * uA + uB);
            const double uQ3 = 0.25 * (uA + 3.0 * uB);
            const float vM = evalMapped (uM);
            const float vQ1 = evalMapped (uQ1);
            const float vQ3 = evalMapped (uQ3);

            const float errM = std::abs (vM - 0.5f * (vA + vB));
            const float errQ1 = std::abs (vQ1 - (0.75f * vA + 0.25f * vB));
            const float errQ3 = std::abs (vQ3 - (0.25f * vA + 0.75f * vB));

            if (std::max ({ errM, errQ1, errQ3 }) > tol)
            {
                const double bM = segStartBeat + uM * dt;
                const torq::int64 fM = beatToFrame (bM);
                subdivide (uA, uM, fA, fM, vA, vM, depth + 1);
                subdivide (uM, uB, fM, fB, vM, vB, depth + 1);
            }
            else
            {
                pushPoint (fB, vB);
            }
        };

        // Oscillatory modes seed initial uniform knots so high-frequency cycles do not alias
        int initialSteps = 1;
        if (curveMode == AutoCurveMode::stairs || curveMode == AutoCurveMode::smoothStairs
            || curveMode == AutoCurveMode::pulse || curveMode == AutoCurveMode::wave)
        {
            const double cycles = std::pow (2.0, (1.0 - static_cast<double> (tension)) * 2.5);
            initialSteps = std::clamp (static_cast<int> (std::ceil (cycles * 8.0 * (uEnd - uStart))), 8, 64);
        }

        double prevU = uStart;
        torq::int64 prevF = fStart;
        float prevV = evalMapped (uStart);
        pushPoint (prevF, prevV);

        for (int s = 1; s <= initialSteps; ++s)
        {
            const double nextU = uStart + (uEnd - uStart) * (static_cast<double> (s) / static_cast<double> (initialSteps));
            const double nextB = segStartBeat + nextU * dt;
            const torq::int64 nextF = (s == initialSteps) ? fEnd : beatToFrame (nextB);
            const float nextV = evalMapped (nextU);
            subdivide (prevU, nextU, prevF, nextF, prevV, nextV, 0);
            prevU = nextU;
            prevF = nextF;
            prevV = nextV;
        }
    }

    template <typename ValueMapper>
    void sampleAutomationCurve (std::vector<AutomationPoint>& dst,
                                const FlpAutomationClip& clip,
                                const FlpPlaylistItem& placement,
                                int ppq,
                                const Metronome::TempoMap& tempoMap,
                                const ValueMapper& mapValue,
                                float valueSpan)
    {
        if (clip.points.empty())
            return;

        const double clipOffsetBeats = (placement.startOffsetSec > 0.0f && std::isfinite (placement.startOffsetSec))
                                         ? static_cast<double> (placement.startOffsetSec)
                                         : 0.0;
        const double clipIntrinsicBeats = std::max (0.0, clip.points.back().timeBeats);
        const double placementBeats = (placement.length > 0)
                                        ? (static_cast<double> (placement.length) / static_cast<double> (ppq))
                                        : std::max (1.0, clipIntrinsicBeats - clipOffsetBeats);
        if (placementBeats <= 0.0)
            return;

        const double clipEndBeats = clipOffsetBeats + placementBeats;
        const double sessionStartBeat = static_cast<double> (placement.position) / static_cast<double> (ppq);

        auto beatToFrame = [&] (double clipBeat) -> torq::int64
        {
            const double sb = sessionStartBeat + (clipBeat - clipOffsetBeats);
            return std::max<torq::int64> (0, tempoMap.frameAtBeatPosition (std::max (0.0, sb)));
        };

        auto mapRawY = [&] (double rawY) -> float
        {
            const double ranged = static_cast<double> (clip.minVal)
                                + rawY * (static_cast<double> (clip.maxVal) - static_cast<double> (clip.minVal));
            return mapValue (ranged);
        };

        auto pushUnique = [&] (torq::int64 frame, float val)
        {
            if (dst.size() >= 65536u)
                return;
            if (! dst.empty() && dst.back().frame == frame && std::abs (dst.back().value - val) < 1.0e-5f)
                return;
            dst.push_back ({ frame, val });
        };

        // Leading flat hold if placement begins before clip's first point
        if (clipOffsetBeats < clip.points.front().timeBeats)
        {
            const float v0 = mapRawY (clip.points.front().value);
            pushUnique (beatToFrame (clipOffsetBeats), v0);
            const double leadEnd = std::min (clipEndBeats, clip.points.front().timeBeats);
            pushUnique (beatToFrame (leadEnd), v0);
        }

        // Single-point clip
        if (clip.points.size() == 1)
        {
            const float v = mapRawY (clip.points.front().value);
            pushUnique (beatToFrame (clipOffsetBeats), v);
            pushUnique (beatToFrame (clipEndBeats), v);
            return;
        }

        // Sample each segment intersecting [clipOffsetBeats, clipEndBeats]
        for (size_t i = 0; i + 1 < clip.points.size(); ++i)
        {
            const auto& p0 = clip.points[i];
            const auto& p1 = clip.points[i + 1];

            if (p1.timeBeats < clipOffsetBeats)
                continue;
            if (p0.timeBeats > clipEndBeats)
                break;

            const double clipA = std::max (p0.timeBeats, clipOffsetBeats);
            const double clipB = std::min (p1.timeBeats, clipEndBeats);

            sampleAutomationSegment (dst, tempoMap, sessionStartBeat, clipOffsetBeats,
                                     p0.timeBeats, p1.timeBeats, clipA, clipB,
                                     p0.value, p1.value, p0.tension, p0.mode,
                                     clip.minVal, clip.maxVal, mapValue, valueSpan);
        }

        // Trailing flat hold if placement extends past clip's last point
        if (clipEndBeats > clip.points.back().timeBeats)
        {
            const float vLast = mapRawY (clip.points.back().value);
            const double trailStart = std::max (clipOffsetBeats, clip.points.back().timeBeats);
            pushUnique (beatToFrame (trailStart), vLast);
            pushUnique (beatToFrame (clipEndBeats), vLast);
        }
    }

    // Check if adding a send from srcBusId -> dstBusId creates a cycle through any combination of
    // outputBusId and bus-to-bus sends (works both before and after SessionState::feeds checks sends).
    bool busSendWouldCycle (const SessionState& state, torq::uint32 srcBusId, torq::uint32 dstBusId)
    {
        if (srcBusId == dstBusId)
            return true;

        if (const auto* dst = state.findTrack (dstBusId))
            if (state.feeds (*dst, srcBusId))
                return true;

        std::set<torq::uint32> visited;
        std::vector<torq::uint32> stack { dstBusId };
        while (! stack.empty())
        {
            const torq::uint32 cur = stack.back();
            stack.pop_back();
            if (cur == srcBusId)
                return true;
            if (! visited.insert (cur).second)
                continue;

            const auto* t = state.findTrack (cur);
            if (t == nullptr)
                continue;

            if (t->outputBusId != 0)
                stack.push_back (t->outputBusId);
            for (const auto& s : t->sends)
                if (s.busId != 0)
                    stack.push_back (s.busId);
        }

        return false;
    }

    bool addBusSendAcyclic (SessionState& state, torq::uint32 srcBusId, const SessionSend& send)
    {
        const auto* dst = state.findTrack (send.busId);
        if (dst == nullptr || ! dst->takesBusInput())
            return false;

        if (busSendWouldCycle (state, srcBusId, send.busId))
            return false;

        if (SessionEdits::setSend (state, srcBusId, send))
            return true;

        // Direct fallback for bus-to-bus parallel sends when setSend still restricts track->isBus
        for (auto& t : state.tracks)
        {
            if (t.id == srcBusId && t.isBus && ! t.isMaster)
            {
                for (auto& existing : t.sends)
                {
                    if (existing.busId == send.busId)
                    {
                        existing = send;
                        return true;
                    }
                }
                t.sends.push_back (send);
                return true;
            }
        }
        return false;
    }

    //==========================================================================
    // FlpSampleResolver: clean-room local & extracted sample lookup

    class SampleResolver
    {
    public:
        SampleResolver (const torq::File& extractedZipDir,
                        const torq::File& flpSourceDir,
                        const torq::String& projectDataPath,
                        const torq::File& extraFolder,
                        bool allowHostFlScan)
            : zipDir (extractedZipDir),
              sourceDir (flpSourceDir),
              extraDir (extraFolder)
        {
            if (projectDataPath.isNotEmpty())
            {
                const auto normalized = normalizeSeparators (projectDataPath);
                if (torq::File::isAbsolutePath (normalized))
                {
                    torq::File dp (normalized);
                    if (dp.isDirectory())
                        dataPathDir = dp;
                }
                else if (sourceDir.isDirectory())
                {
                    auto dp = sourceDir.getChildFile (normalized);
                    if (dp.isDirectory())
                        dataPathDir = dp;
                }
            }

            if (allowHostFlScan)
                detectLocalFlDirectories();
        }

        torq::File resolve (const torq::String& rawPath)
        {
            const torq::String cleaned = rawPath.trim().unquoted();
            if (cleaned.isEmpty())
                return {};

            const torq::String norm = normalizeSeparators (cleaned);

            // Detect FL Studio path macros
            torq::String macroSuffix;
            bool isFactoryMacro = false;
            bool isUserMacro = false;

            if (norm.startsWithIgnoreCase ("%FLStudioFactoryData%"))
            {
                isFactoryMacro = true;
                macroSuffix = trimLeadingSlashes (norm.substring (21));
            }
            else if (norm.startsWithIgnoreCase ("%FLStudioUserData%"))
            {
                isUserMacro = true;
                macroSuffix = trimLeadingSlashes (norm.substring (18));
            }

            const torq::String fileName = extractFileName (norm);
            const torq::String relCandidate = isFactoryMacro || isUserMacro ? macroSuffix : norm;

            // 1. Extracted .zip directory (exact relative match, then filename match)
            if (zipDir.isDirectory())
            {
                if (auto found = findInRoot (zipDir, zipIndex, relCandidate, fileName); found.existsAsFile())
                    return found;
            }

            // 2. Sibling / relative to .flp (and project dataPath if set)
            if (sourceDir.isDirectory())
            {
                if (auto found = findInRoot (sourceDir, sourceIndex, relCandidate, fileName); found.existsAsFile())
                    return found;
            }
            if (dataPathDir.isDirectory())
            {
                if (auto found = findInRoot (dataPathDir, dataPathIndex, relCandidate, fileName); found.existsAsFile())
                    return found;
            }

            // 3. Exact path on disk
            if (! isFactoryMacro && ! isUserMacro && torq::File::isAbsolutePath (norm))
            {
                torq::File exact (norm);
                if (exact.existsAsFile())
                    return exact;
            }

            // 4. Auto-detected local FL Studio installation and user data directories
            if (isFactoryMacro)
            {
                for (const auto& dir : flFactoryDirs)
                {
                    if (auto f = dir.getChildFile (macroSuffix); f.existsAsFile())
                        return f;
                    if (auto f = dir.getChildFile ("Patches").getChildFile (macroSuffix); f.existsAsFile())
                        return f;
                }
            }
            else if (isUserMacro)
            {
                for (const auto& dir : flUserDirs)
                {
                    if (auto f = dir.getChildFile (macroSuffix); f.existsAsFile())
                        return f;
                }
            }
            else
            {
                for (const auto& dir : flUserDirs)
                    if (auto f = dir.getChildFile (relCandidate); f.existsAsFile())
                        return f;
                for (const auto& dir : flFactoryDirs)
                    if (auto f = dir.getChildFile (relCandidate); f.existsAsFile())
                        return f;
            }

            // 5. Optional user-provided extra sample folder
            if (extraDir.isDirectory())
            {
                if (auto found = findInRoot (extraDir, extraIndex, relCandidate, fileName); found.existsAsFile())
                    return found;
            }

            return {};
        }

    private:
        struct FolderIndex
        {
            bool built = false;
            std::unordered_map<std::string, torq::File> byLowerName;
        };

        static torq::String normalizeSeparators (const torq::String& p)
        {
            return p.replaceCharacter ('\\', '/');
        }

        static torq::String trimLeadingSlashes (torq::String p)
        {
            while (p.startsWithChar ('/'))
                p = p.substring (1);
            return p;
        }

        static torq::String extractFileName (const torq::String& normPath)
        {
            const int slash = normPath.lastIndexOfChar ('/');
            return slash >= 0 ? normPath.substring (slash + 1) : normPath;
        }

        static torq::File findInRoot (const torq::File& root, FolderIndex& index,
                                      const torq::String& relPath, const torq::String& fileName)
        {
            // Try direct relative path first if not absolute and no '..'
            if (relPath.isNotEmpty() && ! torq::File::isAbsolutePath (relPath))
            {
                torq::String safeRel;
                if (isSafeZipRelativePath (relPath, safeRel))
                {
                    const auto direct = root.getChildFile (safeRel);
                    if (direct.existsAsFile() && direct.isAChildOf (root))
                        return direct;
                }
            }

            if (fileName.isEmpty())
                return {};

            // Direct child by filename
            const auto sibling = root.getChildFile (fileName);
            if (sibling.existsAsFile() && sibling.isAChildOf (root))
                return sibling;

            // Lazy bounded recursive filename index (cached once per root)
            if (! index.built)
            {
                index.built = true;
                constexpr size_t kMaxIndexedFiles = 4096;
                const auto children = root.findChildFiles (torq::File::findFiles | torq::File::ignoreHiddenFiles, true, "*");
                const int limit = std::min (children.size(), static_cast<int> (kMaxIndexedFiles));
                for (int i = 0; i < limit; ++i)
                {
                    const auto& f = children[i];
                    const auto key = f.getFileName().toLowerCase().toStdString();
                    index.byLowerName.emplace (key, f);
                }
            }

            const auto it = index.byLowerName.find (fileName.toLowerCase().toStdString());
            if (it != index.byLowerName.end() && it->second.existsAsFile())
                return it->second;

            return {};
        }

        void detectLocalFlDirectories()
        {
           #if TORQ_MAC
            const torq::File apps ("/Applications");
            if (apps.isDirectory())
            {
                for (const auto& entry : apps.findChildFiles (torq::File::findDirectories, false, "FL Studio*.app"))
                {
                    const auto dataDir = entry.getChildFile ("Contents/Resources/FL/Data");
                    if (dataDir.isDirectory())
                        flFactoryDirs.push_back (dataDir);
                    const auto patches = dataDir.getChildFile ("Patches");
                    if (patches.isDirectory())
                        flFactoryDirs.push_back (patches);
                }
            }
            const auto docs = torq::File::getSpecialLocation (torq::File::userDocumentsDirectory);
            for (const char* sub : { "Image-Line/FL Studio/Audio", "Image-Line/FL Studio/Projects", "Image-Line/Data" })
            {
                const auto d = docs.getChildFile (sub);
                if (d.isDirectory())
                    flUserDirs.push_back (d);
            }
           #elif TORQ_WINDOWS
            const torq::File prog ("C:\\Program Files\\Image-Line");
            if (prog.isDirectory())
            {
                for (const auto& entry : prog.findChildFiles (torq::File::findDirectories, false, "FL Studio*"))
                {
                    const auto dataDir = entry.getChildFile ("Data");
                    if (dataDir.isDirectory())
                        flFactoryDirs.push_back (dataDir);
                    const auto patches = dataDir.getChildFile ("Patches");
                    if (patches.isDirectory())
                        flFactoryDirs.push_back (patches);
                }
            }
            const auto docs = torq::File::getSpecialLocation (torq::File::userDocumentsDirectory);
            for (const char* sub : { "Image-Line\\FL Studio\\Audio", "Image-Line\\FL Studio\\Projects", "Image-Line\\Data" })
            {
                const auto d = docs.getChildFile (sub);
                if (d.isDirectory())
                    flUserDirs.push_back (d);
            }
           #else
            const auto docs = torq::File::getSpecialLocation (torq::File::userDocumentsDirectory);
            for (const char* sub : { "Image-Line/FL Studio/Audio", "Image-Line/Data" })
            {
                const auto d = docs.getChildFile (sub);
                if (d.isDirectory())
                    flUserDirs.push_back (d);
            }
           #endif
        }

        torq::File zipDir;
        torq::File sourceDir;
        torq::File dataPathDir;
        torq::File extraDir;
        FolderIndex zipIndex;
        FolderIndex sourceIndex;
        FolderIndex dataPathIndex;
        FolderIndex extraIndex;
        std::vector<torq::File> flFactoryDirs;
        std::vector<torq::File> flUserDirs;
    };

    //==========================================================================
    // Sampler <EFFECTS> XML builder matching TrackEffects::createXml / SamplerProcessor

    std::shared_ptr<torq::XmlElement> buildSamplerEffectsXml (const FlpChannel& ch,
                                                              const torq::File& resolvedFile,
                                                              torq::int64 sampleTotalFrames,
                                                              bool oneShot)
    {
        auto effects = std::make_shared<torq::XmlElement> ("EFFECTS");
        auto* slot = effects->createNewChildElement ("SLOT");
        slot->setAttribute ("bypassed", false);
        slot->setAttribute ("id", 1);

        if (auto descXml = BuiltInEffects::samplerDescription().createXml())
            slot->addChildElement (descXml.release());

        torq::XmlElement state ("TORQWAVE_SAMPLER");
        state.setAttribute ("version", 1);

        // Apply coarse/fine pitch transpose if beyond +/-100 cents on the zone, or keep on zone/settings.
        const int totalCents = ch.pitchCents;
        const int coarseSemitones = std::clamp (totalCents / 100, -24, 24);
        const float fineCents = static_cast<float> (std::clamp (totalCents - coarseSemitones * 100, -100, 100));
        if (coarseSemitones != 0)
            state.setAttribute ("transpose", static_cast<double> (coarseSemitones));

        auto* zones = state.createNewChildElement ("ZONES");
        zones->setAttribute ("slices", 0);
        zones->setAttribute ("sliceSource", static_cast<int> (Sampler::SliceSource::hits));
        zones->setAttribute ("sensitivity", 70.0);
        zones->setAttribute ("parts", 16);
        zones->setAttribute ("cutEachOther", 0);

        auto* z = zones->createNewChildElement ("ZONE");
        z->setAttribute ("id", 1);
        z->setAttribute ("file", resolvedFile != torq::File() ? resolvedFile.getFullPathName() : torq::String());

        const torq::String zoneName = ch.name.isNotEmpty()
                                        ? ch.name
                                        : (resolvedFile != torq::File() ? resolvedFile.getFileNameWithoutExtension() : torq::String ("Sampler"));
        if (zoneName.isNotEmpty())
            z->setAttribute ("name", zoneName);

        z->setAttribute ("root", std::clamp (ch.rootNote, 0, 127));
        z->setAttribute ("tune", static_cast<double> (fineCents));
        z->setAttribute ("lowKey", 0);
        z->setAttribute ("highKey", 127);
        z->setAttribute ("lowVelocity", 1);
        z->setAttribute ("highVelocity", 127);

        torq::int64 startFrame = 0;
        torq::int64 endFrame = -1;
        if (sampleTotalFrames > 0)
        {
            if (ch.sampleStartNorm > 0.0f && ch.sampleStartNorm < 1.0f)
                startFrame = std::clamp<torq::int64> (static_cast<torq::int64> (std::llround (static_cast<double> (ch.sampleStartNorm) * static_cast<double> (sampleTotalFrames))),
                                                      0, std::max<torq::int64> (0, sampleTotalFrames - 1));
            if (ch.sampleEndNorm > 0.0f && ch.sampleEndNorm < 1.0f)
            {
                const auto e = static_cast<torq::int64> (std::llround (static_cast<double> (ch.sampleEndNorm) * static_cast<double> (sampleTotalFrames)));
                if (e > startFrame)
                    endFrame = std::min (e, sampleTotalFrames);
            }
        }

        z->setAttribute ("start", torq::String (startFrame));
        z->setAttribute ("end", torq::String (endFrame));
        z->setAttribute ("level", static_cast<double> (flChannelVolumeToDb (ch.volume)));
        z->setAttribute ("pan", static_cast<double> (flChannelPanNormalized (ch.pan) * 100.0f));
        z->setAttribute ("reverse", ch.reverse ? 1 : 0);
        z->setAttribute ("oneShot", oneShot ? 1 : 0);

        const int loopMode = (! oneShot && (ch.useLoopPoints || ch.loopType > 0))
                               ? std::clamp (ch.loopType > 0 ? ch.loopType : 1, 0, 2)
                               : 0;
        z->setAttribute ("loop", loopMode);
        z->setAttribute ("loopStart", torq::String (startFrame));
        z->setAttribute ("loopEnd", torq::String (endFrame));
        z->setAttribute ("crossfade", 0.0);
        z->setAttribute ("loopInRelease", 1);

        int chokeGroup = 0;
        if (ch.cutByGroup > 0)
            chokeGroup = ch.cutByGroup;
        else if (ch.cutGroup > 0)
            chokeGroup = ch.cutGroup;
        z->setAttribute ("choke", chokeGroup);

        torq::MemoryBlock binary;
        torq::AudioProcessor::copyXmlToBinary (state, binary);
        slot->createNewChildElement ("STATE")->addTextElement (binary.toBase64Encoding());

        return effects;
    }

    // Read sample frame length quickly from header without full decode
    torq::int64 probeAudioFrameCount (const torq::File& file, torq::AudioFormatManager& formats)
    {
        if (! file.existsAsFile())
            return 0;

        if (auto reader = std::unique_ptr<torq::AudioFormatReader> (formats.createReaderFor (file)))
            return reader->lengthInSamples;

        return 0;
    }

    bool isSamplerChannel (const FlpChannel& ch)
    {
        if (ch.type == ChannelType::audioClip || ch.type == ChannelType::automation)
            return false;

        if (ch.type == ChannelType::generator || ch.type == ChannelType::ts404 || ch.type == ChannelType::layer)
            return false;

        // ChannelType::sampler: if it has a non-empty generator plugin DLL (e.g. Sytrus, Harmor, FLEX)
        // and no sample path, treat as an unmapped generator.
        if (ch.samplePath.isEmpty() && ch.pluginDll.isNotEmpty()
            && ! ch.pluginDll.equalsIgnoreCase ("Sampler")
            && ! ch.pluginDll.equalsIgnoreCase ("Audio Clip"))
        {
            return false;
        }

        return true;
    }

    torq::String displayNameForChannel (const FlpChannel& ch)
    {
        if (ch.name.isNotEmpty())
            return ch.name;

        if (ch.samplePath.isNotEmpty())
        {
            const auto norm = ch.samplePath.replaceCharacter ('\\', '/');
            const int slash = norm.lastIndexOfChar ('/');
            const auto fname = slash >= 0 ? norm.substring (slash + 1) : norm;
            const int dot = fname.lastIndexOfChar ('.');
            const auto stem = dot > 0 ? fname.substring (0, dot) : fname;
            if (stem.isNotEmpty())
                return stem;
        }

        if (ch.pluginDll.isNotEmpty())
            return ch.pluginDll;

        return "Channel " + torq::String (ch.index + 1);
    }

    // Internal Stage 2 helper supporting both direct .flp and extracted .zip roots
    Result buildSessionInternal (const FlpProject& project,
                                 const torq::File& extractedZipDir,
                                 const torq::File& sourceDir,
                                 torq::AudioFormatManager& formats,
                                 const Options& options,
                                 bool allowHostFlScan)
    {
        Result out;
        auto& state = out.loaded.state;
        auto& report = out.report;

        const double rate = (options.sampleRate > 8000.0 && options.sampleRate <= 768000.0)
                              ? options.sampleRate
                              : 48000.0;

        state = SessionState::newEmpty (rate);

        // Clamp project tempo and time signature to Torqwave valid ranges
        double bpm = project.tempo;
        if (! std::isfinite (bpm) || bpm <= 0.0)
            bpm = 120.0;
        if (bpm < 20.0 || bpm > 400.0)
        {
            report.warnings.add ("Project tempo " + torq::String (bpm, 2) + " BPM clamped to Torqwave range (20-400 BPM).");
            bpm = std::clamp (bpm, 20.0, 400.0);
        }

        const int beatsPerBar = std::clamp (project.beatsPerBar > 0 ? project.beatsPerBar : 4, 1, 16);
        const int stepsPerBeat = std::clamp (project.stepsPerBeat > 0 ? project.stepsPerBeat : 4, 1, 8);
        const int ppq = std::clamp (project.ppq > 0 ? project.ppq : 96, 1, 9600);

        state.tempo = bpm;
        state.beatsPerBar = beatsPerBar;

        // Notes / metadata
        torq::StringArray noteLines;
        if (project.title.isNotEmpty())   noteLines.add ("Title: " + project.title);
        if (project.author.isNotEmpty())  noteLines.add ("Author: " + project.author);
        if (project.genre.isNotEmpty())   noteLines.add ("Genre: " + project.genre);
        if (project.comment.isNotEmpty()) noteLines.add (project.comment);
        state.notes = noteLines.joinIntoString ("\n");

        report.projectTitle = project.title;
        report.flVersion = project.flVersion;
        report.tempo = bpm;
        report.beatsPerBar = beatsPerBar;
        report.ppq = ppq;
        report.warnings.addArray (project.parseWarnings);

        // Pick active arrangement (first arrangement if present)
        const FlpArrangement* activeArr = project.arrangements.empty() ? nullptr : &project.arrangements.front();
        if (project.arrangements.size() > 1)
        {
            report.warnings.add ("Project contains " + torq::String (static_cast<int> (project.arrangements.size()))
                                 + " FL Studio arrangements; imported arrangement \""
                                 + (activeArr->name.isNotEmpty() ? activeArr->name : torq::String ("Arrangement 1"))
                                 + "\".");
        }

        // Index automation clips and their non-muted playlist placements
        std::map<int, const FlpAutomationClip*> autoClipByChan;
        for (const auto& ac : project.automationClips)
            autoClipByChan[ac.channelIndex] = &ac;

        std::map<uint32_t, const FlpPlaylistTrack*> plTrackInfoGlobal;
        std::map<int, std::vector<const FlpPlaylistItem*>> autoPlacementsByChan;
        if (activeArr != nullptr)
        {
            for (const auto& t : activeArr->tracks)
                plTrackInfoGlobal[t.index] = &t;

            for (const auto& item : activeArr->items)
            {
                if (item.isPattern() || item.isMuted())
                    continue;
                const auto ptIt = plTrackInfoGlobal.find (item.trackIndex);
                if (ptIt != plTrackInfoGlobal.end() && ! ptIt->second->enabled)
                    continue;
                const int chIdx = item.channelIndex();
                if (autoClipByChan.count (chIdx) > 0)
                    autoPlacementsByChan[chIdx].push_back (&item);
            }

            for (auto& [chIdx, list] : autoPlacementsByChan)
            {
                std::stable_sort (list.begin(), list.end(), [] (const FlpPlaylistItem* a, const FlpPlaylistItem* b)
                {
                    return a->position < b->position;
                });
            }
        }

        // Index channels by index for fast lookup
        std::map<int, const FlpChannel*> channelByIdx;
        for (const auto& ch : project.channels)
            channelByIdx[ch.index] = &ch;

        // First pass on time-signature markers + bar-quantized Tempo Automation Clips
        // so TempoMap is ready before frame conversions
        std::set<int> bakedAutoClipChannels;
        {
            std::map<torq::int64, Metronome::TempoChange> changesByBar;
            const double ticksPerBar = static_cast<double> (ppq) * static_cast<double> (beatsPerBar);

            if (activeArr != nullptr)
            {
                for (const auto& m : activeArr->markers)
                {
                    if (m.type == 8 && m.numerator >= 1 && m.numerator <= 16)
                    {
                        const auto bar = static_cast<torq::int64> (std::llround (static_cast<double> (m.positionTicks) / ticksPerBar));
                        if (bar >= 1)
                        {
                            Metronome::TempoChange tc;
                            tc.bar = bar;
                            tc.tempo = bpm;
                            tc.beatsPerBar = static_cast<int> (m.numerator);
                            changesByBar[bar] = tc;
                        }
                    }
                }
            }

            // Quantize Tempo Automation Clips to whole bar boundaries
            for (const auto& link : project.automationLinks)
            {
                if (! link.isTempo)
                    continue;

                const auto clipIt = autoClipByChan.find (link.autoChannelIndex);
                const auto placeIt = autoPlacementsByChan.find (link.autoChannelIndex);
                if (clipIt == autoClipByChan.end() || clipIt->second->points.empty()
                    || placeIt == autoPlacementsByChan.end() || placeIt->second.empty())
                    continue;

                const auto& clip = *clipIt->second;
                bool bakedAny = false;

                auto mapTempoBpm = [&] (double rawY) -> double
                {
                    double targetBpm = 120.0;
                    if (clip.maxVal > 2.0f || clip.minVal > 2.0f)
                    {
                        targetBpm = static_cast<double> (clip.minVal)
                                  + rawY * (static_cast<double> (clip.maxVal) - static_cast<double> (clip.minVal));
                    }
                    else
                    {
                        const double ranged = std::clamp (static_cast<double> (clip.minVal)
                                                          + rawY * (static_cast<double> (clip.maxVal) - static_cast<double> (clip.minVal)),
                                                          0.0, 1.0);
                        targetBpm = 10.0 + ranged * 512.0; // FL tempo range: 10..522 BPM
                    }
                    return std::clamp (targetBpm, 20.0, 400.0);
                };

                for (const auto* placement : placeIt->second)
                {
                    const double startBeat = static_cast<double> (placement->position) / static_cast<double> (ppq);
                    const double clipOffsetBeats = (placement->startOffsetSec > 0.0f && std::isfinite (placement->startOffsetSec))
                                                     ? static_cast<double> (placement->startOffsetSec)
                                                     : 0.0;
                    const double clipSpan = std::max (1.0, clip.points.back().timeBeats - clipOffsetBeats);
                    const double lenBeats = placement->length > 0
                                              ? (static_cast<double> (placement->length) / static_cast<double> (ppq))
                                              : clipSpan;
                    const double endBeat = startBeat + lenBeats;

                    const torq::int64 firstBar = std::max<torq::int64> (0, static_cast<torq::int64> (std::floor (startBeat / static_cast<double> (beatsPerBar))));
                    const torq::int64 lastBar = std::min<torq::int64> (firstBar + 4096, static_cast<torq::int64> (std::ceil (endBeat / static_cast<double> (beatsPerBar))));

                    for (torq::int64 bar = firstBar; bar <= lastBar; ++bar)
                    {
                        const double barBeat = static_cast<double> (bar) * static_cast<double> (beatsPerBar);
                        if (barBeat + 1.0e-6 < startBeat || barBeat > endBeat + 1.0e-6)
                            continue;

                        const double clipBeat = clipOffsetBeats + (barBeat - startBeat);
                        const double rawY = evaluateClipAtBeat (clip, clipBeat);
                        const double barBpm = mapTempoBpm (rawY);

                        if (bar == 0)
                        {
                            state.tempo = barBpm;
                            report.tempo = barBpm;
                            bpm = barBpm;
                        }
                        else
                        {
                            auto it = changesByBar.find (bar);
                            if (it != changesByBar.end())
                            {
                                it->second.tempo = barBpm;
                            }
                            else
                            {
                                Metronome::TempoChange tc;
                                tc.bar = bar;
                                tc.tempo = barBpm;
                                tc.beatsPerBar = beatsPerBar;
                                changesByBar[bar] = tc;
                            }
                        }
                        bakedAny = true;
                    }
                }

                if (bakedAny)
                {
                    bakedAutoClipChannels.insert (link.autoChannelIndex);
                    ++report.automationClipsBaked;
                    const auto chIt = channelByIdx.find (link.autoChannelIndex);
                    const torq::String clipName = (chIt != channelByIdx.end())
                                                    ? displayNameForChannel (*chIt->second)
                                                    : ("Automation " + torq::String (link.autoChannelIndex + 1));
                    report.warnings.add ("Tempo automation clip \"" + clipName
                                         + "\" was quantized to whole bar boundaries (sub-bar tempo ramps are not yet supported).");
                }
            }

            // Propagate current beatsPerBar & drop redundant identical consecutive tempo changes
            int runningBpb = beatsPerBar;
            double runningTempo = state.tempo;
            for (auto& [bar, tc] : changesByBar)
            {
                const bool sigChanged = (tc.beatsPerBar != runningBpb);
                const bool tempoChanged = (std::abs (tc.tempo - runningTempo) > 0.01);
                if (sigChanged || tempoChanged)
                {
                    if (! sigChanged)
                        tc.beatsPerBar = runningBpb;
                    runningBpb = tc.beatsPerBar;
                    runningTempo = tc.tempo;
                    state.tempoChanges.push_back (tc);
                }
            }
        }

        const auto tempoMap = state.tempoMap();

        auto ticksToFrame = [&] (uint32_t ticks) -> torq::int64
        {
            const double beats = static_cast<double> (ticks) / static_cast<double> (ppq);
            return std::max<torq::int64> (0, tempoMap.frameAtBeatPosition (beats));
        };

        // Import Playlist time markers
        if (activeArr != nullptr)
        {
            for (const auto& m : activeArr->markers)
            {
                const auto frame = ticksToFrame (m.positionTicks);
                torq::String label = m.name;
                if (label.isEmpty() && m.type == 8 && m.numerator > 0)
                    label = torq::String (static_cast<int> (m.numerator)) + "/" + torq::String (m.denominator > 0 ? static_cast<int> (m.denominator) : 4);
                if (label.isEmpty())
                    label = "Marker " + torq::String (report.markersImported + 1);

                state.markers.push_back ({ frame, 0, label, -1 });
                ++report.markersImported;
            }
            MarkerEdits::sort (state.markers);
        }

        // Scan patterns to detect which channels receive zero-length step sequencer triggers
        std::set<int> channelsWithZeroLengthNotes;
        for (const auto& pat : project.patterns)
            for (const auto& n : pat.notes)
                if (n.length == 0)
                    channelsWithZeroLengthNotes.insert (static_cast<int> (n.rackChannel));

        // Build sample resolver and audio file cache
        SampleResolver resolver (extractedZipDir, sourceDir, project.dataPath, options.extraSampleFolder, allowHostFlScan);
        auto resolveSampleFn = [&resolver] (const torq::String& p) -> torq::File { return resolver.resolve (p); };
        std::map<int, torq::File> resolvedChannelFiles;
        std::map<torq::String, AudioDocument::Snapshot> audioCache;

        auto loadAudioOnce = [&] (const torq::File& audioFile) -> AudioDocument::Snapshot
        {
            const auto key = audioFile.getFullPathName();
            if (const auto it = audioCache.find (key); it != audioCache.end())
                return it->second;

            auto loaded = AudioFileIO::load (audioFile, formats);
            if (loaded.snapshot != nullptr && loaded.error.isEmpty())
            {
                if (loaded.sampleRate > 0.0 && ! torq::exactlyEqual (loaded.sampleRate, rate))
                {
                    if (auto converted = SampleRateConverter::convert (*loaded.snapshot, loaded.sampleRate, rate))
                        loaded.snapshot = std::move (converted);
                }
                audioCache[key] = loaded.snapshot;
                return loaded.snapshot;
            }

            audioCache[key] = nullptr;
            if (loaded.error.isNotEmpty())
                report.warnings.add ("Could not decode audio file " + audioFile.getFileName() + ": " + loaded.error);
            return nullptr;
        };

        // Resolve channel samples
        for (const auto& ch : project.channels)
        {
            if (ch.samplePath.isNotEmpty())
            {
                const auto found = resolver.resolve (ch.samplePath);
                if (found.existsAsFile())
                {
                    resolvedChannelFiles[ch.index] = found;
                    ++report.samplesResolved;
                }
                else
                {
                    report.missingSamples.addIfNotAlreadyThere (ch.samplePath);
                    out.loaded.missing.addIfNotAlreadyThere (ch.samplePath);
                }
            }
        }

        // Index mixer inserts by insert index
        std::map<int, const FlpMixerInsert*> mixerByIdx;
        for (const auto& ins : project.mixerInserts)
            mixerByIdx[ins.index] = &ins;

        // Track mapping: FL channel index -> Torqwave instrument trackId
        std::map<int, torq::uint32> channelToTrackId;
        // Track mixer insert assignment: Torqwave trackId -> FL mixer insert index (0..125)
        std::map<torq::uint32, int> trackToMixerInsert;
        // Next available TrackEffects slot id per track
        std::map<torq::uint32, torq::uint32> trackNextSlotId;
        // First sidechain-capable TrackEffects slot id per track/bus
        std::map<torq::uint32, torq::uint32> trackFirstSidechainSlotId;

        // 1) Create Instrument Tracks for Sampler and Generator channels
        for (const auto& ch : project.channels)
        {
            if (ch.type == ChannelType::audioClip || ch.type == ChannelType::automation)
                continue;

            auto& track = state.addInstrumentTrack();
            track.name = displayNameForChannel (ch);
            track.mute = ! ch.enabled;
            track.colour = ch.hasColor ? nearestPaletteColour (ch.colorBgr) : -1;
            track.musical = true;

            channelToTrackId[ch.index] = track.id;
            trackToMixerInsert[track.id] = std::clamp (ch.mixerInsert, 0, static_cast<int> (maxMixerInserts) - 1);
            trackNextSlotId[track.id] = 1u;
            ++report.instrumentTracks;

            if (isSamplerChannel (ch))
            {
                const auto fileIt = resolvedChannelFiles.find (ch.index);
                const torq::File sampleFile = fileIt != resolvedChannelFiles.end() ? fileIt->second : torq::File();
                const torq::int64 totalFrames = sampleFile.existsAsFile() ? probeAudioFrameCount (sampleFile, formats) : 0;
                const bool oneShot = channelsWithZeroLengthNotes.count (ch.index) > 0;

                out.loaded.effects[track.id] = buildSamplerEffectsXml (ch, sampleFile, totalFrames, oneShot);
                trackNextSlotId[track.id] = 2u;
            }
            else
            {
                // Try third-party wrapper / plugin slot mapping (VST3/CLAP/AU); unmapped FL native synths stay empty
                const auto wrapperInfo = FlpEffectMap::decodeFruityWrapper (ch.pluginState);
                const bool isWrapperGen = wrapperInfo.isWrapper || ch.pluginDll.containsIgnoreCase ("wrapper");

                auto mapped = FlpEffectMap::mapSlot (ch.pluginDll, track.name, ch.pluginState, false, 1u,
                                                     options.knownPlugins, resolveSampleFn);
                if (mapped.mapped && mapped.pluginXml != nullptr)
                {
                    auto effectsXml = std::make_shared<torq::XmlElement> ("EFFECTS");
                    effectsXml->addChildElement (mapped.pluginXml.release());
                    out.loaded.effects[track.id] = std::move (effectsXml);
                    trackNextSlotId[track.id] = 2u;

                    if (mapped.takesSidechain)
                        trackFirstSidechainSlotId[track.id] = mapped.slotId > 0 ? mapped.slotId : 1u;

                    if (isWrapperGen)
                        ++report.wrappersMapped;
                    else
                        ++report.fxMapped;

                    if (mapped.note.isNotEmpty())
                        report.warnings.add (track.name + ": " + mapped.note);
                }
                else if (mapped.isVst2Skipped)
                {
                    ++report.vst2Skipped;
                    const torq::String label = mapped.displayName.isNotEmpty()
                                                 ? mapped.displayName
                                                 : (ch.pluginDll.isNotEmpty() ? ch.pluginDll : torq::String ("VST2"));
                    report.unmappedPlugins.add (track.name + " (" + label + " - VST2 skipped)");
                    if (mapped.note.isNotEmpty())
                        report.warnings.add (track.name + ": " + mapped.note);
                }
                else
                {
                    // Unmapped FL native synth or missing third-party generator (leave track empty, MIDI intact)
                    const torq::String pluginLabel = mapped.displayName.isNotEmpty()
                                                       ? mapped.displayName
                                                       : (ch.pluginDll.isNotEmpty()
                                                            ? ch.pluginDll
                                                            : (ch.type == ChannelType::layer ? torq::String ("Layer")
                                                               : ch.type == ChannelType::ts404 ? torq::String ("TS404")
                                                               : torq::String ("Generator")));
                    report.unmappedPlugins.add (track.name + " (" + pluginLabel + ")");
                    if (isWrapperGen && mapped.note.isNotEmpty())
                        report.warnings.add (track.name + ": " + mapped.note);
                }
            }
        }

        // 2) Build SessionPatterns (including Pattern Edit Events -> ControllerLane)
        // Map FL 1-based patternId -> { sessionPatternId, patternLengthFrames }
        struct BuiltPatternInfo
        {
            torq::uint32 sessionPatternId = 0;
            torq::int64 lengthFrames = 0;
            torq::String name;
            int colour = -1;
        };
        std::map<int, BuiltPatternInfo> patternMap;

        const double ticksPerBar = static_cast<double> (ppq) * static_cast<double> (beatsPerBar);
        const int stepTicks = std::max (1, ppq / stepsPerBeat);
        const int patternStepsPerBar = std::clamp (beatsPerBar * stepsPerBeat, 1, 64);
        const double patternSwing = 0.5 + 0.25 * std::clamp (static_cast<double> (project.globalSwing) / 128.0, 0.0, 1.0);

        for (const auto& flPat : project.patterns)
        {
            if (flPat.notes.empty() && flPat.editEvents.empty())
                continue;

            uint32_t maxEndTick = 0;
            for (const auto& n : flPat.notes)
            {
                const uint32_t dur = n.length > 0 ? n.length : static_cast<uint32_t> (stepTicks);
                const uint64_t endTick = static_cast<uint64_t> (n.position) + static_cast<uint64_t> (dur);
                if (endTick > maxEndTick)
                    maxEndTick = static_cast<uint32_t> (std::min<uint64_t> (endTick, std::numeric_limits<uint32_t>::max()));
            }
            for (const auto& ev : flPat.editEvents)
            {
                const uint64_t endTick = static_cast<uint64_t> (ev.position) + static_cast<uint64_t> (stepTicks);
                if (endTick > maxEndTick)
                    maxEndTick = static_cast<uint32_t> (std::min<uint64_t> (endTick, std::numeric_limits<uint32_t>::max()));
            }

            const int computedBars = std::clamp (static_cast<int> (std::ceil (static_cast<double> (std::max<uint32_t> (1u, maxEndTick)) / ticksPerBar)),
                                                 1, SessionPattern::maxBars);

            auto& pat = state.addPattern (flPat.name.isNotEmpty() ? flPat.name : ("Pattern " + torq::String (flPat.id)));
            pat.bars = computedBars;
            pat.stepsPerBar = patternStepsPerBar;
            pat.swing = patternSwing;
            if (flPat.hasColor)
                pat.colour = nearestPaletteColour (flPat.colorBgr);

            for (const auto& n : flPat.notes)
            {
                const int chIdx = static_cast<int> (n.rackChannel);
                auto trackIt = channelToTrackId.find (chIdx);
                if (trackIt == channelToTrackId.end())
                {
                    // Note targets a channel not previously declared; create an empty instrument track for it
                    auto& extraTrack = state.addInstrumentTrack();
                    extraTrack.name = "Channel " + torq::String (chIdx + 1);
                    extraTrack.musical = true;
                    channelToTrackId[chIdx] = extraTrack.id;
                    trackToMixerInsert[extraTrack.id] = 0;
                    trackNextSlotId[extraTrack.id] = 1u;
                    ++report.instrumentTracks;
                    trackIt = channelToTrackId.find (chIdx);
                }

                auto& pCh = pat.getOrAddChannel (trackIt->second);
                pCh.channel = std::clamp (static_cast<int> (n.midiChannel) + 1, 1, 16);

                const torq::int64 startFrame = ticksToFrame (n.position);
                const uint32_t effDurTicks = n.length > 0 ? n.length : static_cast<uint32_t> (stepTicks);
                const uint64_t endTick64 = static_cast<uint64_t> (n.position) + static_cast<uint64_t> (effDurTicks);
                const uint32_t endTick = static_cast<uint32_t> (std::min<uint64_t> (endTick64, std::numeric_limits<uint32_t>::max()));
                const torq::int64 endFrame = ticksToFrame (endTick);

                ClipNote cn;
                cn.pitch = std::clamp (static_cast<int> (n.key), 0, 127);
                cn.start = startFrame;
                cn.length = std::max<torq::int64> (1, endFrame - startFrame);
                cn.velocity = std::clamp (static_cast<float> (n.velocity) / 128.0f, 1.0f / 127.0f, 1.0f);
                pCh.notes.push_back (cn);
            }

            // Convert Pattern Edit Events (MIDI CC 0..127 and Pitch Bend) into PatternChannel::lanes
            for (const auto& ev : flPat.editEvents)
            {
                const uint16_t low16 = static_cast<uint16_t> (ev.targetId & 0xFFFFu);
                const uint16_t high16 = static_cast<uint16_t> ((ev.targetId >> 16) & 0xFFFFu);

                int controller = -1;
                float normVal = 0.0f;

                if (low16 >= 0x1000u && low16 <= 0x107Fu)
                {
                    controller = static_cast<int> (low16 - 0x1000u);
                    if (ev.value <= 0)
                        normVal = 0.0f;
                    else if (ev.value <= 127)
                        normVal = static_cast<float> (ev.value) / 127.0f;
                    else if (ev.value == 128)
                        normVal = 1.0f;
                    else if (ev.value <= 16383)
                        normVal = static_cast<float> (ev.value) / 16383.0f;
                    else
                        normVal = std::clamp (static_cast<float> (ev.value) / 65536.0f, 0.0f, 1.0f);
                }
                else if (low16 >= 0x8000u && low16 <= 0x807Fu)
                {
                    controller = static_cast<int> (low16 - 0x8000u);
                    if (ev.value <= 0)
                        normVal = 0.0f;
                    else if (ev.value <= 127)
                        normVal = static_cast<float> (ev.value) / 127.0f;
                    else if (ev.value == 128)
                        normVal = 1.0f;
                    else
                        normVal = std::clamp (static_cast<float> (ev.value) / 65536.0f, 0.0f, 1.0f);
                }
                else if (low16 == 0x1080u)
                {
                    controller = ControllerLane::pitchBend;
                    if (ev.value < 0)
                        normVal = std::clamp (0.5f + static_cast<float> (ev.value) / 16384.0f, 0.0f, 1.0f);
                    else
                        normVal = std::clamp (static_cast<float> (ev.value) / 16383.0f, 0.0f, 1.0f);
                }
                else if (low16 == 0x0002u)
                {
                    controller = ControllerLane::pitchBend;
                    normVal = std::clamp (0.5f + static_cast<float> (ev.value) / 2400.0f, 0.0f, 1.0f);
                }
                else
                {
                    continue;
                }

                const int chIdx = static_cast<int> (high16 & 0x0FFFu);
                const auto trackIt = channelToTrackId.find (chIdx);
                if (trackIt == channelToTrackId.end())
                    continue;

                auto& pCh = pat.getOrAddChannel (trackIt->second);
                ControllerLane* lane = nullptr;
                for (auto& existing : pCh.lanes)
                {
                    if (existing.controller == controller)
                    {
                        lane = &existing;
                        break;
                    }
                }
                if (lane == nullptr)
                {
                    ControllerLane newLane;
                    newLane.controller = controller;
                    pCh.lanes.push_back (std::move (newLane));
                    lane = &pCh.lanes.back();
                }

                lane->envelope.points.push_back ({ ticksToFrame (ev.position), normVal });
            }

            // Sort notes and edit-event lanes inside each channel
            for (auto& pCh : pat.channels)
            {
                std::stable_sort (pCh.notes.begin(), pCh.notes.end(), [] (const ClipNote& a, const ClipNote& b)
                {
                    return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
                });

                for (auto& lane : pCh.lanes)
                {
                    std::stable_sort (lane.envelope.points.begin(), lane.envelope.points.end(),
                                      [] (const AutomationPoint& a, const AutomationPoint& b) { return a.frame < b.frame; });
                    if (! lane.envelope.isEmpty())
                        ++report.editEventLanes;
                }
            }

            const torq::int64 patLenFrames = std::max<torq::int64> (
                1, tempoMap.frameAtBeatPosition (static_cast<double> (pat.bars) * static_cast<double> (beatsPerBar)));

            patternMap[flPat.id] = { pat.id, patLenFrames, pat.name, pat.colour };
            ++report.patternsImported;
        }

        // 3) Convert Playlist Tracks & Items -> Pattern Tracks, Audio Tracks, and Folder splits
        if (activeArr != nullptr && ! activeArr->items.empty())
        {
            std::map<uint32_t, const FlpPlaylistTrack*> plTrackInfo;
            for (const auto& t : activeArr->tracks)
                plTrackInfo[t.index] = &t;

            std::map<uint32_t, std::vector<const FlpPlaylistItem*>> itemsByPlTrack;
            for (const auto& item : activeArr->items)
                itemsByPlTrack[item.trackIndex].push_back (&item);

            for (const auto& [plIdx, items] : itemsByPlTrack)
            {
                std::vector<const FlpPlaylistItem*> patternItems;
                std::vector<const FlpPlaylistItem*> audioItems;

                for (const auto* item : items)
                {
                    if (item->isPattern())
                    {
                        if (patternMap.count (item->patternId()) > 0)
                            patternItems.push_back (item);
                    }
                    else
                    {
                        const int chIdx = item->channelIndex();
                        const auto chIt = channelByIdx.find (chIdx);
                        if (chIt != channelByIdx.end() && chIt->second->type == ChannelType::automation)
                            continue; // Already reported above
                        audioItems.push_back (item);
                    }
                }

                if (patternItems.empty() && audioItems.empty())
                    continue;

                const auto infoIt = plTrackInfo.find (plIdx);
                const FlpPlaylistTrack* info = infoIt != plTrackInfo.end() ? infoIt->second : nullptr;
                const torq::String baseName = (info != nullptr && info->name.isNotEmpty())
                                                ? info->name
                                                : ("Track " + torq::String (static_cast<int> (plIdx)));
                const int plColour = (info != nullptr && info->hasColor) ? nearestPaletteColour (info->colorBgr) : -1;
                const bool plMuted = (info != nullptr && ! info->enabled);

                const bool isMixed = ! patternItems.empty() && ! audioItems.empty();
                torq::uint32 folderId = 0;

                if (isMixed)
                {
                    auto& folder = state.addFolder();
                    folder.name = baseName;
                    folder.colour = plColour;
                    folder.mute = plMuted;
                    folderId = folder.id;
                }

                // Pattern lane
                if (! patternItems.empty())
                {
                    auto& patTrack = state.addPatternTrack (isMixed ? (baseName + " (Patterns)") : baseName);
                    patTrack.colour = plColour;
                    patTrack.mute = plMuted;
                    const torq::uint32 patTrackId = patTrack.id;

                    for (const auto* item : patternItems)
                    {
                        const auto& pInfo = patternMap.at (item->patternId());
                        const torq::int64 posFrame = ticksToFrame (item->position);
                        const torq::int64 offsetFrame = item->startOffsetTicks > 0
                                                          ? ticksToFrame (static_cast<uint32_t> (item->startOffsetTicks))
                                                          : 0;

                        torq::int64 clipLenFrame = pInfo.lengthFrames;
                        if (item->length > 0)
                        {
                            const uint64_t endTick64 = static_cast<uint64_t> (item->position) + static_cast<uint64_t> (item->length);
                            const uint32_t endTick = static_cast<uint32_t> (std::min<uint64_t> (endTick64, std::numeric_limits<uint32_t>::max()));
                            clipLenFrame = std::max<torq::int64> (1, ticksToFrame (endTick) - posFrame);
                        }

                        NoteClip nc;
                        nc.id = state.nextId++;
                        nc.patternId = pInfo.sessionPatternId;
                        nc.name = pInfo.name;
                        nc.position = posFrame;
                        nc.offset = offsetFrame;
                        nc.length = clipLenFrame;
                        nc.loopLength = (offsetFrame + clipLenFrame > pInfo.lengthFrames) ? pInfo.lengthFrames : 0;
                        nc.muted = item->isMuted();
                        nc.colour = pInfo.colour;

                        // Re-fetch track reference safely (no vector reallocation occurred inside loop)
                        for (auto& t : state.tracks)
                        {
                            if (t.id == patTrackId)
                            {
                                t.noteClips.push_back (std::move (nc));
                                break;
                            }
                        }
                        ++report.patternClipsPlaced;
                    }

                    if (folderId != 0)
                        SessionEdits::setTrackFolder (state, patTrackId, folderId);
                }

                // Audio lane
                if (! audioItems.empty())
                {
                    auto& audioTrack = state.addTrack();
                    audioTrack.name = isMixed ? (baseName + " (Audio)") : baseName;
                    audioTrack.colour = plColour;
                    audioTrack.mute = plMuted;
                    const torq::uint32 audioTrackId = audioTrack.id;
                    ++report.audioTracks;

                    int commonMixerInsert = -1;
                    bool mixerInsertUniform = true;

                    for (const auto* item : audioItems)
                    {
                        const int chIdx = item->channelIndex();
                        const auto chIt = channelByIdx.find (chIdx);
                        const FlpChannel* ch = chIt != channelByIdx.end() ? chIt->second : nullptr;

                        if (ch != nullptr)
                        {
                            const int ins = std::clamp (ch->mixerInsert, 0, static_cast<int> (maxMixerInserts) - 1);
                            if (commonMixerInsert < 0)
                                commonMixerInsert = ins;
                            else if (commonMixerInsert != ins)
                                mixerInsertUniform = false;
                        }

                        const auto fileIt = resolvedChannelFiles.find (chIdx);
                        if (fileIt == resolvedChannelFiles.end() || ! fileIt->second.existsAsFile())
                            continue;

                        const auto snap = loadAudioOnce (fileIt->second);
                        if (snap == nullptr || snap->getNumFrames() <= 0)
                            continue;

                        const torq::int64 totalFrames = snap->getNumFrames();
                        const torq::int64 posFrame = ticksToFrame (item->position);

                        torq::int64 offsetFrame = 0;
                        if (item->startOffsetSec > 0.0f)
                        {
                            offsetFrame = std::clamp<torq::int64> (
                                static_cast<torq::int64> (std::llround (static_cast<double> (item->startOffsetSec) * rate)),
                                0, std::max<torq::int64> (0, totalFrames - 1));
                        }

                        const torq::int64 availFrames = std::max<torq::int64> (1, totalFrames - offsetFrame);
                        torq::int64 lenFrame = availFrames;
                        if (item->length > 0)
                        {
                            const uint64_t endTick64 = static_cast<uint64_t> (item->position) + static_cast<uint64_t> (item->length);
                            const uint32_t endTick = static_cast<uint32_t> (std::min<uint64_t> (endTick64, std::numeric_limits<uint32_t>::max()));
                            const torq::int64 reqLen = std::max<torq::int64> (1, ticksToFrame (endTick) - posFrame);
                            lenFrame = std::min (reqLen, availFrames);
                        }

                        SessionClip clip;
                        clip.id = state.nextId++;
                        clip.name = ch != nullptr ? displayNameForChannel (*ch) : fileIt->second.getFileNameWithoutExtension();
                        clip.source = fileIt->second;
                        clip.audio = snap;
                        clip.position = posFrame;
                        clip.offset = offsetFrame;
                        clip.length = lenFrame;
                        clip.muted = item->isMuted() || (ch != nullptr && ! ch->enabled);
                        if (ch != nullptr)
                        {
                            clip.gainDb = std::clamp (flChannelVolumeToDb (ch->volume), SessionClip::minGainDb, SessionClip::maxGainDb);
                            if (ch->hasColor)
                                clip.colour = nearestPaletteColour (ch->colorBgr);
                            if (ch->pitchCents != 0)
                            {
                                clip.effects.semitones = std::clamp (static_cast<double> (ch->pitchCents) / 100.0,
                                                                     -SessionClip::Effects::maxSemitones,
                                                                     SessionClip::Effects::maxSemitones);
                            }
                        }

                        for (auto& t : state.tracks)
                        {
                            if (t.id == audioTrackId)
                            {
                                t.clips.push_back (std::move (clip));
                                break;
                            }
                        }
                        ++report.audioClipsPlaced;
                    }

                    if (commonMixerInsert >= 0 && mixerInsertUniform)
                        trackToMixerInsert[audioTrackId] = commonMixerInsert;
                    else if (commonMixerInsert >= 0)
                        trackToMixerInsert[audioTrackId] = commonMixerInsert;

                    if (folderId != 0)
                        SessionEdits::setTrackFolder (state, audioTrackId, folderId);
                }
            }
        }

        // 4) Mixer Routing (1:1 collapse vs shared Bus creation, bus-to-bus parallel sends, Master Insert 0)
        std::map<int, std::vector<torq::uint32>> tracksTargetingInsert;
        for (const auto& [tid, insIdx] : trackToMixerInsert)
            if (insIdx >= 1)
                tracksTargetingInsert[insIdx].push_back (tid);

        // Count incoming inter-insert AUDIO routes (sendLevel > 0) so return/submix buses are created
        // even if 0 direct channels target them; 0%-level sidechain routes do not force 1:1 tracks into buses.
        std::map<int, int> incomingInsertRoutes;
        for (const auto& [insIdx, ins] : mixerByIdx)
        {
            if (insIdx <= 0)
                continue;
            for (const auto& rt : ins->routes)
                if (rt.targetInsert >= 1 && rt.targetInsert != insIdx && rt.sendLevel > 0)
                    ++incomingInsertRoutes[rt.targetInsert];
        }

        // Determine which inserts require a dedicated Torqwave Bus (isBus = true)
        std::map<int, torq::uint32> insertToBusId;
        std::set<int> busInsertIndices;

        for (const auto& [insIdx, tids] : tracksTargetingInsert)
            if (tids.size() >= 2)
                busInsertIndices.insert (insIdx);

        for (const auto& [dstIdx, count] : incomingInsertRoutes)
            if (count > 0)
                busInsertIndices.insert (dstIdx);

        // Map every active FL mixer insert (0=Master, 1:1 collapsed tracks, shared Buses) -> Torqwave trackId
        std::map<int, torq::uint32> insertToTargetTrackId;

        // Create Bus tracks
        for (int insIdx : busInsertIndices)
        {
            auto& bus = state.addBus();
            const auto it = mixerByIdx.find (insIdx);
            if (it != mixerByIdx.end())
            {
                const auto* ins = it->second;
                bus.name = ins->name.isNotEmpty() ? ins->name : ("Insert " + torq::String (insIdx));
                bus.gainDb = flMixerVolumeToDb (ins->volume);
                bus.pan = flMixerPanNormalized (ins->pan);
                bus.mute = ins->muted;
                bus.solo = ins->solo;
                bus.invertPolarity = ins->invertPolarity;
                if (ins->hasColor)
                    bus.colour = nearestPaletteColour (ins->colorBgr);
            }
            else
            {
                bus.name = "Insert " + torq::String (insIdx);
            }

            insertToBusId[insIdx] = bus.id;
            insertToTargetTrackId[insIdx] = bus.id;
            trackNextSlotId[bus.id] = 1u;
            ++report.busesCreated;
        }

        auto applyInsertPropsToTrack = [&] (torq::uint32 trackId, const FlpMixerInsert& ins)
        {
            for (auto& t : state.tracks)
            {
                if (t.id == trackId)
                {
                    t.gainDb = std::clamp (t.gainDb + flMixerVolumeToDb (ins.volume), -60.0f, 12.0f);
                    t.pan = std::clamp (flMixerPanNormalized (ins.pan), -1.0f, 1.0f);
                    t.mute = t.mute || ins.muted;
                    t.solo = t.solo || ins.solo;
                    t.invertPolarity = ins.invertPolarity;
                    if (t.colour < 0 && ins.hasColor)
                        t.colour = nearestPaletteColour (ins.colorBgr);
                    break;
                }
            }
        };

        struct InsertRoutes
        {
            bool routesToMaster = true;
            std::vector<FlpMixerRoute> audioRoutes;     // sendLevel > 0
            std::vector<FlpMixerRoute> sidechainRoutes; // sendLevel == 0
        };

        auto getRoutesForInsert = [&] (int insIdx) -> InsertRoutes
        {
            InsertRoutes res;
            const auto it = mixerByIdx.find (insIdx);
            if (it == mixerByIdx.end() || ! it->second->hasExplicitRoutes)
                return res; // Default: routes to Master (0) only

            res.routesToMaster = false;
            for (const auto& rt : it->second->routes)
            {
                if (rt.targetInsert == 0)
                {
                    if (rt.sendLevel > 0)
                        res.routesToMaster = true;
                }
                else if (rt.targetInsert >= 1 && rt.targetInsert != insIdx)
                {
                    if (rt.sendLevel > 0)
                        res.audioRoutes.push_back (rt);
                    else
                        res.sidechainRoutes.push_back (rt);
                }
            }
            // If only 0%-level sidechain routes were written without explicit master routing, keep Master active
            if (! res.routesToMaster && res.audioRoutes.empty() && ! res.sidechainRoutes.empty())
                res.routesToMaster = true;
            return res;
        };

        std::vector<std::pair<int, int>> pendingSidechains; // { srcInsert, dstInsert }

        // Wire source tracks to their insert (either 1:1 collapse or Bus output)
        for (const auto& [insIdx, tids] : tracksTargetingInsert)
        {
            if (const auto busIt = insertToBusId.find (insIdx); busIt != insertToBusId.end())
            {
                // Shared bus: route every source track into the bus
                for (torq::uint32 tid : tids)
                    SessionEdits::setTrackOutput (state, tid, busIt->second);
            }
            else if (tids.size() == 1)
            {
                // 1:1 collapse onto the single source track
                const torq::uint32 tid = tids.front();
                insertToTargetTrackId[insIdx] = tid;
                if (const auto insIt = mixerByIdx.find (insIdx); insIt != mixerByIdx.end())
                    applyInsertPropsToTrack (tid, *insIt->second);

                const auto routes = getRoutesForInsert (insIdx);
                for (const auto& sc : routes.sidechainRoutes)
                    pendingSidechains.emplace_back (insIdx, sc.targetInsert);

                if (! routes.routesToMaster && ! routes.audioRoutes.empty())
                {
                    // Primary output to the first destination bus, remaining as parallel sends
                    const auto firstDst = routes.audioRoutes.front().targetInsert;
                    if (const auto dstBusIt = insertToBusId.find (firstDst); dstBusIt != insertToBusId.end())
                        SessionEdits::setTrackOutput (state, tid, dstBusIt->second);

                    for (size_t i = 1; i < routes.audioRoutes.size(); ++i)
                    {
                        const auto& rt = routes.audioRoutes[i];
                        if (const auto dstBusIt = insertToBusId.find (rt.targetInsert); dstBusIt != insertToBusId.end())
                        {
                            SessionSend send;
                            send.busId = dstBusIt->second;
                            send.gainDb = flMixerVolumeToDb (rt.sendLevel);
                            SessionEdits::setSend (state, tid, send);
                        }
                    }
                }
                else
                {
                    // Routes to Master + parallel sends to return buses
                    for (const auto& rt : routes.audioRoutes)
                    {
                        if (const auto dstBusIt = insertToBusId.find (rt.targetInsert); dstBusIt != insertToBusId.end())
                        {
                            SessionSend send;
                            send.busId = dstBusIt->second;
                            send.gainDb = flMixerVolumeToDb (rt.sendLevel);
                            SessionEdits::setSend (state, tid, send);
                        }
                    }
                }
            }
        }

        // Wire bus-to-bus routing (primary output + acyclic parallel bus-to-bus sends)
        for (const auto& [insIdx, busId] : insertToBusId)
        {
            const auto routes = getRoutesForInsert (insIdx);
            for (const auto& sc : routes.sidechainRoutes)
                pendingSidechains.emplace_back (insIdx, sc.targetInsert);

            if (! routes.routesToMaster && ! routes.audioRoutes.empty())
            {
                const auto firstDst = routes.audioRoutes.front().targetInsert;
                if (const auto dstBusIt = insertToBusId.find (firstDst); dstBusIt != insertToBusId.end())
                    SessionEdits::setTrackOutput (state, busId, dstBusIt->second);

                for (size_t i = 1; i < routes.audioRoutes.size(); ++i)
                {
                    const auto& rt = routes.audioRoutes[i];
                    if (const auto dstBusIt = insertToBusId.find (rt.targetInsert); dstBusIt != insertToBusId.end())
                    {
                        SessionSend send;
                        send.busId = dstBusIt->second;
                        send.gainDb = flMixerVolumeToDb (rt.sendLevel);
                        if (! addBusSendAcyclic (state, busId, send))
                        {
                            report.warnings.add ("Skipped cyclic bus-to-bus send from Insert "
                                                 + torq::String (insIdx) + " to Insert " + torq::String (rt.targetInsert) + ".");
                        }
                    }
                }
            }
            else if (routes.routesToMaster && ! routes.audioRoutes.empty())
            {
                for (const auto& rt : routes.audioRoutes)
                {
                    if (const auto dstBusIt = insertToBusId.find (rt.targetInsert); dstBusIt != insertToBusId.end())
                    {
                        SessionSend send;
                        send.busId = dstBusIt->second;
                        send.gainDb = flMixerVolumeToDb (rt.sendLevel);
                        if (! addBusSendAcyclic (state, busId, send))
                        {
                            report.warnings.add ("Skipped cyclic bus-to-bus send from Insert "
                                                 + torq::String (insIdx) + " to Insert " + torq::String (rt.targetInsert) + ".");
                        }
                    }
                }
            }
        }

        // Apply Insert 0 (Master) settings
        auto& master = state.addMaster();
        const torq::uint32 masterId = master.id;
        insertToTargetTrackId[0] = masterId;
        trackNextSlotId[masterId] = 1u;
        if (const auto it = mixerByIdx.find (0); it != mixerByIdx.end())
        {
            const auto* ins0 = it->second;
            if (ins0->name.isNotEmpty())
                master.name = ins0->name;
            master.gainDb = flMixerVolumeToDb (ins0->volume);
            master.mute = ins0->muted;
            master.invertPolarity = ins0->invertPolarity;
        }
        state.tidyMaster();

        // 5) Map Mixer Insert FX Slots (Master Insert 0, collapsed 1:1 tracks, and shared Buses)
        std::map<std::pair<int, int>, torq::uint32> mixerFxSlotToTorqSlotId;

        for (const auto& [insIdx, targetTrackId] : insertToTargetTrackId)
        {
            const auto insIt = mixerByIdx.find (insIdx);
            if (insIt == mixerByIdx.end() || insIt->second->fxSlots.empty())
                continue;

            const auto& flSlots = insIt->second->fxSlots;
            std::vector<const FlpFxSlot*> orderedSlots;
            orderedSlots.reserve (flSlots.size());
            for (const auto& s : flSlots)
                orderedSlots.push_back (&s);
            std::stable_sort (orderedSlots.begin(), orderedSlots.end(), [] (const FlpFxSlot* a, const FlpFxSlot* b)
            {
                return a->slotIndex < b->slotIndex;
            });

            auto& effectsXml = out.loaded.effects[targetTrackId];
            const bool createdNewEffects = (effectsXml == nullptr);
            if (createdNewEffects)
                effectsXml = std::make_shared<torq::XmlElement> ("EFFECTS");

            torq::uint32 nextSlotId = trackNextSlotId.count (targetTrackId) > 0 ? trackNextSlotId[targetTrackId] : 1u;

            for (const auto* flSlot : orderedSlots)
            {
                if (flSlot->pluginDll.isEmpty() && flSlot->name.isEmpty() && flSlot->state.empty())
                    continue;

                const bool isWrapperSlot = flSlot->pluginDll.containsIgnoreCase ("wrapper")
                                           || FlpEffectMap::decodeFruityWrapper (flSlot->state).isWrapper;

                auto mappedList = FlpEffectMap::mapMixerFxSlot (flSlot->pluginDll, flSlot->name, flSlot->state,
                                                                ! flSlot->enabled, nextSlotId,
                                                                options.knownPlugins, resolveSampleFn);

                if (mappedList.empty())
                {
                    const torq::String label = flSlot->name.isNotEmpty() ? flSlot->name : flSlot->pluginDll;
                    report.warnings.add ("Insert " + torq::String (insIdx) + " slot "
                                         + torq::String (flSlot->slotIndex + 1) + " (" + label + ") skipped (unmapped effect).");
                    continue;
                }

                for (auto& m : mappedList)
                {
                    if (m.mapped && m.pluginXml != nullptr)
                    {
                        const torq::uint32 resolvedSlotId = m.slotId > 0
                                                              ? m.slotId
                                                              : static_cast<torq::uint32> (std::max (1, m.pluginXml->getIntAttribute ("id", 1)));
                        effectsXml->addChildElement (m.pluginXml.release());
                        mixerFxSlotToTorqSlotId.emplace (std::make_pair (insIdx, flSlot->slotIndex), resolvedSlotId);

                        if (m.takesSidechain && trackFirstSidechainSlotId.count (targetTrackId) == 0)
                            trackFirstSidechainSlotId[targetTrackId] = resolvedSlotId;

                        if (isWrapperSlot)
                            ++report.wrappersMapped;
                        else
                            ++report.fxMapped;

                        if (m.note.isNotEmpty())
                        {
                            report.warnings.add ("Insert " + torq::String (insIdx) + " slot "
                                                 + torq::String (flSlot->slotIndex + 1) + ": " + m.note);
                        }
                    }
                    else if (m.isVst2Skipped)
                    {
                        ++report.vst2Skipped;
                        const torq::String label = m.displayName.isNotEmpty()
                                                     ? m.displayName
                                                     : (flSlot->name.isNotEmpty() ? flSlot->name : flSlot->pluginDll);
                        report.unmappedPlugins.add ("Insert " + torq::String (insIdx) + " Slot "
                                                    + torq::String (flSlot->slotIndex + 1) + ": " + label + " (VST2 skipped)");
                        if (m.note.isNotEmpty())
                        {
                            report.warnings.add ("Insert " + torq::String (insIdx) + " slot "
                                                 + torq::String (flSlot->slotIndex + 1) + ": " + m.note);
                        }
                    }
                    else
                    {
                        const torq::String label = m.displayName.isNotEmpty()
                                                     ? m.displayName
                                                     : (flSlot->name.isNotEmpty() ? flSlot->name : flSlot->pluginDll);
                        torq::String msg = "Insert " + torq::String (insIdx) + " slot "
                                         + torq::String (flSlot->slotIndex + 1) + " (" + label + ") skipped";
                        if (m.note.isNotEmpty())
                            msg += ": " + m.note;
                        report.warnings.add (msg);
                    }
                }
            }

            trackNextSlotId[targetTrackId] = nextSlotId;
            if (createdNewEffects && effectsXml->getNumChildElements() == 0)
                out.loaded.effects.erase (targetTrackId);
        }

        // 6) Wire FL 0%-level Sidechain routes onto SessionTrack::sidechains
        for (const auto& [srcInsIdx, dstInsIdx] : pendingSidechains)
        {
            const auto srcTrackIt = insertToTargetTrackId.find (srcInsIdx);
            const auto dstTrackIt = insertToTargetTrackId.find (dstInsIdx);
            if (srcTrackIt == insertToTargetTrackId.end() || dstTrackIt == insertToTargetTrackId.end())
                continue;

            torq::uint32 keyTrackId = srcTrackIt->second;
            const torq::uint32 dstTrackId = dstTrackIt->second;

            // If source insert is a bus fed by a single non-bus track, fall back to that key track
            if (const auto* srcTrack = state.findTrack (keyTrackId); srcTrack != nullptr && srcTrack->isBus)
            {
                const auto tIt = tracksTargetingInsert.find (srcInsIdx);
                if (tIt != tracksTargetingInsert.end() && tIt->second.size() == 1)
                    keyTrackId = tIt->second.front();
            }

            const auto slotIt = trackFirstSidechainSlotId.find (dstTrackId);
            if (slotIt == trackFirstSidechainSlotId.end())
            {
                report.warnings.add ("Sidechain route from Insert " + torq::String (srcInsIdx)
                                     + " to Insert " + torq::String (dstInsIdx)
                                     + " skipped (no sidechain-capable FX slot on destination).");
                continue;
            }

            const auto* keyTrack = state.findTrack (keyTrackId);
            if (keyTrack == nullptr || keyTrack->isBus || keyTrack->isControl())
            {
                report.warnings.add ("Sidechain route from bus Insert " + torq::String (srcInsIdx)
                                     + " to Insert " + torq::String (dstInsIdx)
                                     + " skipped (Torqwave sidechains require a non-bus key track).");
                continue;
            }

            if (SessionEdits::setSidechain (state, dstTrackId, slotIt->second, keyTrackId))
            {
                ++report.sidechainsWired;
            }
            else if (const auto* dstTrack = state.findTrack (dstTrackId);
                     dstTrack == nullptr || dstTrack->sidechainKey (slotIt->second) != keyTrackId)
            {
                report.warnings.add ("Sidechain route from Insert " + torq::String (srcInsIdx)
                                     + " to Insert " + torq::String (dstInsIdx)
                                     + " skipped (routing conflict or cycle).");
            }
        }

        // 7) Bake non-tempo Automation Clips onto volumeEnvelope, panEnvelope, or effectEnvelopes
        for (const auto& link : project.automationLinks)
        {
            if (link.isTempo)
                continue;

            const auto clipIt = autoClipByChan.find (link.autoChannelIndex);
            const auto placeIt = autoPlacementsByChan.find (link.autoChannelIndex);
            if (clipIt == autoClipByChan.end() || clipIt->second->points.empty()
                || placeIt == autoPlacementsByChan.end() || placeIt->second.empty())
                continue;

            const auto& clip = *clipIt->second;

            torq::uint32 targetTrackId = 0;
            if (link.targetMixerInsert >= 0)
            {
                const auto it = insertToTargetTrackId.find (link.targetMixerInsert);
                if (it != insertToTargetTrackId.end())
                    targetTrackId = it->second;
            }
            else if (link.targetChannel >= 0)
            {
                const auto it = channelToTrackId.find (link.targetChannel);
                if (it != channelToTrackId.end())
                    targetTrackId = it->second;
            }

            if (targetTrackId == 0)
                continue;

            AutomationTarget target;
            float valueSpan = 1.0f;
            std::function<float (double)> mapValue;

            if (link.isVolume)
            {
                target = AutomationTarget (AutomationParameter::volume);
                valueSpan = 72.0f; // -60 dB .. +12 dB
                if (link.targetMixerInsert >= 0)
                {
                    mapValue = [] (double norm) -> float
                    {
                        const int32_t raw = static_cast<int32_t> (std::llround (std::clamp (norm, 0.0, 1.0) * 16000.0));
                        return flMixerVolumeToDb (raw);
                    };
                }
                else
                {
                    mapValue = [] (double norm) -> float
                    {
                        const int32_t raw = static_cast<int32_t> (std::llround (std::clamp (norm, 0.0, 1.0) * 12800.0));
                        return flChannelVolumeToDb (raw);
                    };
                }
            }
            else if (link.isPan)
            {
                target = AutomationTarget (AutomationParameter::pan);
                valueSpan = 2.0f; // -1 .. +1
                mapValue = [] (double norm) -> float
                {
                    return static_cast<float> (std::clamp (norm, 0.0, 1.0) * 2.0 - 1.0);
                };
            }
            else if (link.targetMixerInsert >= 0 && link.targetFxSlot >= 0)
            {
                const auto slotIt = mixerFxSlotToTorqSlotId.find ({ link.targetMixerInsert, link.targetFxSlot });
                if (slotIt == mixerFxSlotToTorqSlotId.end())
                    continue;
                target = AutomationTarget::effect (slotIt->second, torq::String (static_cast<int> (link.paramId)));
                valueSpan = 1.0f;
                mapValue = [] (double norm) -> float
                {
                    return static_cast<float> (std::clamp (norm, 0.0, 1.0));
                };
            }
            else if (link.targetChannel >= 0)
            {
                target = AutomationTarget::effect (1u, torq::String (static_cast<int> (link.paramId)));
                valueSpan = 1.0f;
                mapValue = [] (double norm) -> float
                {
                    return static_cast<float> (std::clamp (norm, 0.0, 1.0));
                };
            }
            else
            {
                continue;
            }

            Envelope env;
            if (const auto* existingTrack = state.findTrack (targetTrackId))
                env = existingTrack->envelope (target);

            const size_t beforeCount = env.points.size();
            for (const auto* placement : placeIt->second)
                sampleAutomationCurve (env.points, clip, *placement, ppq, tempoMap, mapValue, valueSpan);

            if (env.points.size() > beforeCount)
            {
                SessionEdits::setEnvelope (state, targetTrackId, target, std::move (env));
                SessionEdits::setAutomationMode (state, targetTrackId, AutomationMode::read);
                bakedAutoClipChannels.insert (link.autoChannelIndex);
                ++report.automationClipsBaked;
            }
        }

        // Warn honestly about any Automation Clip channel that had no linked target or placement
        for (const auto& ch : project.channels)
        {
            if (ch.type == ChannelType::automation && bakedAutoClipChannels.count (ch.index) == 0)
            {
                report.warnings.add ("Automation clip \"" + displayNameForChannel (ch)
                                     + "\" has no linked target or active playlist placement and was skipped.");
            }
        }

        return out;
    }
} // namespace

//==============================================================================
// FL Automation Curve evaluation (public for precision testing)

double evaluateAutomationCurve (double u, double y0, double y1, float tension, uint8_t mode) noexcept
{
    u = std::clamp (std::isfinite (u) ? u : 0.0, 0.0, 1.0);
    const double t = std::clamp (static_cast<double> (std::isfinite (tension) ? tension : 0.0f), -1.0, 1.0);
    constexpr double kPi = 3.14159265358979323846;

    double s = u;
    switch (static_cast<AutoCurveMode> (mode & 0x07u))
    {
        case AutoCurveMode::singleCurve:
        {
            if (std::abs (t) < 1.0e-4)
            {
                s = u;
            }
            else
            {
                const double p = std::pow (2.0, t * 4.0);
                s = std::pow (u, p);
            }
            break;
        }
        case AutoCurveMode::doubleCurve:
        {
            if (std::abs (t) < 1.0e-4)
            {
                s = u;
            }
            else
            {
                const double p = std::pow (2.0, t * 4.0);
                if (u < 0.5)
                    s = 0.5 * std::pow (2.0 * u, p);
                else
                    s = 1.0 - 0.5 * std::pow (2.0 * (1.0 - u), p);
            }
            break;
        }
        case AutoCurveMode::hold:
            s = (u >= 1.0) ? 1.0 : 0.0;
            break;
        case AutoCurveMode::stairs:
        {
            const int steps = std::clamp (static_cast<int> (std::llround (std::pow (2.0, (1.0 - t) * 2.5))), 2, 32);
            if (u >= 1.0)
                s = 1.0;
            else
                s = std::floor (u * static_cast<double> (steps)) / static_cast<double> (steps);
            break;
        }
        case AutoCurveMode::smoothStairs:
        {
            const int steps = std::clamp (static_cast<int> (std::llround (std::pow (2.0, (1.0 - t) * 2.5))), 2, 32);
            const double scaled = u * static_cast<double> (steps);
            const double whole = std::floor (scaled);
            const double frac = scaled - whole;
            const double smooth = 0.5 - 0.5 * std::cos (kPi * frac);
            s = std::clamp ((whole + smooth) / static_cast<double> (steps), 0.0, 1.0);
            break;
        }
        case AutoCurveMode::pulse:
        {
            const double cycles = std::pow (2.0, (1.0 - t) * 2.0);
            const double phase = std::fmod (u * cycles, 1.0);
            s = (phase < 0.5) ? 0.0 : 1.0;
            break;
        }
        case AutoCurveMode::wave:
        {
            const double cycles = std::pow (2.0, (1.0 - t) * 2.0);
            s = 0.5 - 0.5 * std::cos (2.0 * kPi * u * cycles);
            break;
        }
        case AutoCurveMode::halfSine:
        {
            const double p = std::pow (2.0, t * 2.0);
            s = 0.5 - 0.5 * std::cos (kPi * std::pow (u, p));
            break;
        }
        default:
            s = u;
            break;
    }

    return y0 + (y1 - y0) * std::clamp (s, 0.0, 1.0);
}

//==============================================================================
// Report::summaryText

torq::String Report::summaryText() const
{
    torq::StringArray lines;

    torq::String header = projectTitle.isNotEmpty() ? ("FL Studio Import: " + projectTitle) : "FL Studio Import Summary";
    if (flVersion.isNotEmpty())
        header += " (FL Studio " + flVersion + ")";
    lines.add (header);

    lines.add ("Tempo: " + torq::String (tempo, 2) + " BPM, "
               + torq::String (beatsPerBar) + "/4, "
               + torq::String (ppq) + " PPQ");

    lines.add ("Imported: "
               + torq::String (instrumentTracks) + " instrument track(s), "
               + torq::String (audioTracks) + " audio track(s), "
               + torq::String (patternsImported) + " pattern(s), "
               + torq::String (patternClipsPlaced) + " pattern clip(s), "
               + torq::String (audioClipsPlaced) + " audio clip(s), "
               + torq::String (busesCreated) + " bus(es), "
               + torq::String (markersImported) + " marker(s)");

    if (fxMapped > 0 || wrappersMapped > 0 || vst2Skipped > 0 || sidechainsWired > 0)
    {
        lines.add ("Plug-ins & Routing: "
                   + torq::String (fxMapped) + " stock FX mapped, "
                   + torq::String (wrappersMapped) + " wrapper plug-in(s) mapped, "
                   + torq::String (vst2Skipped) + " VST2 skipped, "
                   + torq::String (sidechainsWired) + " sidechain(s) wired");
    }

    if (automationClipsBaked > 0 || editEventLanes > 0)
    {
        lines.add ("Automation: "
                   + torq::String (automationClipsBaked) + " automation clip(s) baked, "
                   + torq::String (editEventLanes) + " pattern edit-event lane(s)");
    }

    if (samplesResolved > 0 || ! missingSamples.isEmpty())
    {
        lines.add ("Samples: " + torq::String (samplesResolved) + " resolved, "
                   + torq::String (missingSamples.size()) + " missing");
    }

    if (! missingSamples.isEmpty())
    {
        lines.add ("Missing samples:");
        for (const auto& s : missingSamples)
            lines.add ("  - " + s);
    }

    if (! unmappedPlugins.isEmpty())
    {
        lines.add ("Unmapped generators / plug-ins (tracks left empty with MIDI intact):");
        for (const auto& p : unmappedPlugins)
            lines.add ("  - " + p);
    }

    if (! warnings.isEmpty())
    {
        lines.add ("Warnings:");
        for (const auto& w : warnings)
            lines.add ("  - " + w);
    }

    return lines.joinIntoString ("\n");
}

//==============================================================================
// Stage 1: parseBuffer / parseFile

ParseResult parseBuffer (std::span<const uint8_t> data)
{
    ParseResult result;
    auto& proj = result.project;

    if (data.size() < 22)
    {
        result.error = "File is too short to be a valid FL Studio project (.flp).";
        return result;
    }

    ByteReader reader (data);

    // 1. Parse FLhd header
    std::span<const uint8_t> magic;
    if (! reader.readSpan (4, magic) || std::memcmp (magic.data(), "FLhd", 4) != 0)
    {
        result.error = "Invalid FL Studio header (missing FLhd magic).";
        return result;
    }

    uint32_t headerLen = 0;
    if (! reader.readU32 (headerLen) || headerLen < 6 || headerLen > reader.remaining())
    {
        result.error = "Invalid FL Studio header length.";
        return result;
    }

    int16_t format = 0;
    uint16_t numChannels = 0;
    int16_t ppq = 0;
    (void) reader.readI16 (format);
    (void) reader.readU16 (numChannels);
    (void) reader.readI16 (ppq);

    if (headerLen > 6 && ! reader.skip (headerLen - 6))
    {
        result.error = "Truncated FL Studio header.";
        return result;
    }

    if (format < 0)
    {
        result.error = "Unsupported FL Studio format code (" + torq::String (format) + ").";
        return result;
    }

    if (ppq <= 0 || ppq > 9600)
    {
        result.error = "Unsupported SMPTE timebase or invalid PPQ (" + torq::String (ppq) + ").";
        return result;
    }

    proj.format = format;
    proj.declaredChannels = numChannels;
    proj.ppq = static_cast<int> (ppq);

    // 2. Parse FLdt chunk header
    std::span<const uint8_t> dtMagic;
    if (! reader.readSpan (4, dtMagic) || std::memcmp (dtMagic.data(), "FLdt", 4) != 0)
    {
        result.error = "Invalid FL Studio data chunk (missing FLdt magic).";
        return result;
    }

    uint32_t dataLen = 0;
    if (! reader.readU32 (dataLen))
    {
        result.error = "Truncated FLdt chunk length.";
        return result;
    }

    const size_t available = reader.remaining();
    size_t eventBytes = static_cast<size_t> (dataLen);
    if (eventBytes > available)
    {
        proj.parseWarnings.add ("FLdt data chunk is truncated; imported available events.");
        eventBytes = available;
    }

    std::span<const uint8_t> eventSpan;
    if (! reader.readSpan (eventBytes, eventSpan))
    {
        result.error = "Failed to slice FLdt event stream.";
        return result;
    }

    // 3. Decode event stream
    ByteReader ev (eventSpan);

    int currentChannelIdx = -1;
    int currentPatternId = 1;
    uint32_t currentArrangementId = 0;
    int mixerNameCursor = 0;
    int mixerColorCursor = 0;
    int mixerRouteCursor = 0;
    int currentMixerInsertIdx = -1;
    int currentFxSlotIdx = -1;
    bool inMixerSection = false;
    bool hasPendingTimeMarkerPos = false;
    uint32_t pendingTimeMarkerPos = 0;
    uint8_t pendingTimeMarkerType = 0;

    while (! ev.exhausted())
    {
        uint8_t eventId = 0;
        if (! ev.readU8 (eventId))
            break;

        if (eventId < 64)
        {
            // Band 0: 1-byte unsigned
            uint8_t val = 0;
            if (! ev.readU8 (val))
            {
                proj.parseWarnings.add ("Truncated byte event at offset " + torq::String (static_cast<int64_t> (ev.position())) + ".");
                break;
            }

            switch (eventId)
            {
                case 0: // Channel or mixer FX slot enabled (0 = muted/bypassed, non-zero = enabled)
                    if (inMixerSection && currentMixerInsertIdx >= 0 && currentFxSlotIdx >= 0)
                    {
                        if (auto* ins = getOrCreateMixerInsert (proj, currentMixerInsertIdx))
                            if (static_cast<size_t> (currentFxSlotIdx) < ins->fxSlots.size())
                                ins->fxSlots[static_cast<size_t> (currentFxSlotIdx)].enabled = (val != 0);
                    }
                    else if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->enabled = (val != 0);
                    }
                    break;
                case 2: // Legacy channel volume (0..128)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        ch->volume = std::clamp (static_cast<int32_t> (val) * 100, 0, 12800);
                    break;
                case 3: // Legacy channel pan (0..128, 64 = center)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        ch->pan = std::clamp (static_cast<int32_t> (val) * 100, 0, 12800);
                    break;
                case 9:  // Loop active
                case 28: // Use loop points
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->useLoopPoints = (val != 0);
                        if (ch->useLoopPoints && ch->loopType == 0)
                            ch->loopType = 1;
                    }
                    break;
                case 11: // Global shuffle / swing (0..128)
                    proj.globalSwing = std::clamp (static_cast<int> (val), 0, 128);
                    break;
                case 17: // Time signature numerator (beats per bar)
                    if (val >= 1 && val <= 16)
                        proj.beatsPerBar = static_cast<int> (val);
                    break;
                case 18: // Steps per beat
                    if (val >= 1 && val <= 16)
                        proj.stepsPerBeat = static_cast<int> (val);
                    break;
                case 21: // Channel type
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        ch->type = (val <= 5) ? static_cast<ChannelType> (val) : ChannelType::generator;
                    break;
                case 22: // Legacy step sequencer step on (step index in val)
                    if (currentChannelIdx >= 0)
                    {
                        if (auto* pat = getOrCreatePattern (proj, currentPatternId))
                        {
                            if (pat->notes.size() < maxNotesPerPattern)
                            {
                                const uint32_t stepTicks = static_cast<uint32_t> (std::max (1, proj.ppq / std::max (1, proj.stepsPerBeat)));
                                FlpNote n;
                                n.position = static_cast<uint32_t> (val) * stepTicks;
                                n.rackChannel = static_cast<uint16_t> (currentChannelIdx);
                                n.length = 0; // Zero-length step trigger -> oneShot
                                n.key = 60;
                                n.velocity = 100;
                                pat->notes.push_back (n);
                            }
                        }
                    }
                    break;
                case 23: // Legacy step flags (ignored safely when 22/224 present)
                    break;
                case 29: // Sample loop type (0=none, 1=forward, 2=pingpong)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->loopType = std::clamp (static_cast<int> (val), 0, 2);
                        ch->useLoopPoints = (ch->loopType > 0);
                    }
                    break;
                case 30: // Sample reverse
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        ch->reverse = (val != 0);
                    break;
                default:
                    break;
            }
        }
        else if (eventId < 128)
        {
            // Band 1: 2-byte little-endian unsigned
            uint16_t val = 0;
            if (! ev.readU16 (val))
            {
                proj.parseWarnings.add ("Truncated word event at offset " + torq::String (static_cast<int64_t> (ev.position())) + ".");
                break;
            }

            switch (eventId)
            {
                case 64: // New channel
                    inMixerSection = false;
                    currentFxSlotIdx = -1;
                    currentChannelIdx = static_cast<int> (val);
                    (void) getOrCreateChannel (proj, currentChannelIdx);
                    break;
                case 65: // Current pattern (1-based)
                    currentPatternId = val > 0 ? static_cast<int> (val) : 1;
                    (void) getOrCreatePattern (proj, currentPatternId);
                    break;
                case 66: // Legacy integer tempo (BPM)
                    if (! proj.hasFineTempo && val > 0)
                        proj.tempo = static_cast<double> (val);
                    break;
                case 97: // Channel target mixer insert (0 = Master, 1..125 = Insert)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        if (val == 0xFFFFu)
                            ch->mixerInsert = 0;
                        else if (val < maxMixerInserts)
                            ch->mixerInsert = static_cast<int> (val);
                    }
                    break;
                default:
                    break;
            }
        }
        else if (eventId < 192)
        {
            // Band 2: 4-byte little-endian unsigned
            uint32_t val = 0;
            if (! ev.readU32 (val))
            {
                proj.parseWarnings.add ("Truncated dword event at offset " + torq::String (static_cast<int64_t> (ev.position())) + ".");
                break;
            }

            switch (eventId)
            {
                case 128: // Channel color (BGR)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->colorBgr = val;
                        ch->hasColor = true;
                    }
                    break;
                case 135: // Channel cut / cutBy group (low 16 = cut, high 16 = cutBy)
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        const uint16_t cut = static_cast<uint16_t> (val & 0xFFFFu);
                        const uint16_t cutBy = static_cast<uint16_t> ((val >> 16) & 0xFFFFu);
                        if (cut < 256) ch->cutGroup = static_cast<int> (cut);
                        if (cutBy < 256) ch->cutByGroup = static_cast<int> (cutBy);
                    }
                    break;
                case 148: // Classic FL time marker position + type
                    pendingTimeMarkerPos = val & 0x00FFFFFFu;
                    pendingTimeMarkerType = static_cast<uint8_t> ((val >> 24) & 0xFFu);
                    hasPendingTimeMarkerPos = true;
                    break;
                case 149: // Mixer insert color (BGR)
                    inMixerSection = true;
                    if (auto* ins = getOrCreateMixerInsert (proj, mixerColorCursor++))
                    {
                        ins->colorBgr = val;
                        ins->hasColor = true;
                    }
                    break;
                case 150: // Pattern color (BGR)
                    if (auto* pat = getOrCreatePattern (proj, currentPatternId))
                    {
                        pat->colorBgr = val;
                        pat->hasColor = true;
                    }
                    break;
                case 156: // Fine tempo in milli-BPM
                    if (val > 0)
                    {
                        proj.tempo = static_cast<double> (val) / 1000.0;
                        proj.hasFineTempo = true;
                    }
                    break;
                default:
                    break;
            }
        }
        else
        {
            // Band 3 (192..255): VLQ-prefixed data payload
            size_t payloadLen = 0;
            if (! ev.readVlq (payloadLen))
            {
                proj.parseWarnings.add ("Malformed VLQ length for event " + torq::String (static_cast<int> (eventId)) + ".");
                break;
            }

            std::span<const uint8_t> payload;
            if (! ev.readSpan (payloadLen, payload))
            {
                proj.parseWarnings.add ("Truncated payload for event " + torq::String (static_cast<int> (eventId)) + ".");
                break;
            }

            switch (eventId)
            {
                case 193: // Pattern name
                    if (auto* pat = getOrCreatePattern (proj, currentPatternId))
                        pat->name = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 194: // Project title
                    proj.title = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 195: // Project comment
                    proj.comment = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 196: // Channel sample path
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        ch->samplePath = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 199: // FL Studio version string (always ASCII/UTF-8)
                    proj.flVersion = decodeAnsiString (payload).trim();
                    parseVersionNumbers (proj.flVersion, proj.versionMajor, proj.versionMinor, proj.useUtf16);
                    break;
                case 201: // Internal plugin DLL name (channel generator or mixer FX slot)
                {
                    const auto dll = decodeFlpString (payload, proj.useUtf16).trim();
                    if (inMixerSection)
                    {
                        const int insIdx = currentMixerInsertIdx >= 0
                                             ? currentMixerInsertIdx
                                             : std::max (0, mixerNameCursor > 0 ? mixerNameCursor - 1 : 0);
                        currentMixerInsertIdx = insIdx;
                        if (auto* ins = getOrCreateMixerInsert (proj, insIdx))
                        {
                            if (currentFxSlotIdx >= 0 && static_cast<size_t> (currentFxSlotIdx) < ins->fxSlots.size()
                                && ins->fxSlots[static_cast<size_t> (currentFxSlotIdx)].pluginDll.isEmpty())
                            {
                                ins->fxSlots[static_cast<size_t> (currentFxSlotIdx)].pluginDll = dll;
                            }
                            else if (ins->fxSlots.size() < 16u)
                            {
                                FlpFxSlot slot;
                                slot.slotIndex = static_cast<int> (ins->fxSlots.size());
                                slot.pluginDll = dll;
                                ins->fxSlots.push_back (std::move (slot));
                                currentFxSlotIdx = static_cast<int> (ins->fxSlots.size()) - 1;
                            }
                        }
                    }
                    else if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->pluginDll = dll;
                    }
                    break;
                }
                case 202: // Project data path
                    proj.dataPath = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 203: // Channel or mixer FX slot display name
                {
                    const auto decodedName = decodeFlpString (payload, proj.useUtf16).trim();
                    if (inMixerSection && currentMixerInsertIdx >= 0 && currentFxSlotIdx >= 0)
                    {
                        if (auto* ins = getOrCreateMixerInsert (proj, currentMixerInsertIdx))
                            if (static_cast<size_t> (currentFxSlotIdx) < ins->fxSlots.size())
                                ins->fxSlots[static_cast<size_t> (currentFxSlotIdx)].name = decodedName;
                    }
                    else if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                    {
                        ch->name = decodedName;
                    }
                    break;
                }
                case 204: // Mixer insert name
                    inMixerSection = true;
                    currentMixerInsertIdx = mixerNameCursor++;
                    currentFxSlotIdx = -1;
                    if (auto* ins = getOrCreateMixerInsert (proj, currentMixerInsertIdx))
                        ins->name = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 205: // Classic FL time marker name (paired with event 148)
                    if (hasPendingTimeMarkerPos)
                    {
                        auto& arr = getOrCreateArrangement (proj, currentArrangementId);
                        if (arr.markers.size() < 4096u)
                        {
                            FlpTimeMarker m;
                            m.positionTicks = pendingTimeMarkerPos;
                            m.type = pendingTimeMarkerType;
                            m.name = decodeFlpString (payload, proj.useUtf16).trim();
                            arr.markers.push_back (std::move (m));
                        }
                        hasPendingTimeMarkerPos = false;
                    }
                    break;
                case 206: // Project genre
                    proj.genre = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 207: // Project author
                    proj.author = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                case 212: // Plugin / mixer FX slot metadata header
                {
                    if (inMixerSection && (payload.size() == 4u || payload.size() == 5u))
                    {
                        ByteReader sr (payload);
                        uint16_t insIdx = 0, slotIdx = 0;
                        uint8_t enabled = 1;
                        (void) sr.readU16 (insIdx);
                        (void) sr.readU16 (slotIdx);
                        const bool hasEnabled = sr.readU8 (enabled);
                        if (insIdx < maxMixerInserts && slotIdx < 16u)
                        {
                            currentMixerInsertIdx = static_cast<int> (insIdx);
                            if (auto* ins = getOrCreateMixerInsert (proj, currentMixerInsertIdx))
                            {
                                int foundIdx = -1;
                                for (size_t i = 0; i < ins->fxSlots.size(); ++i)
                                {
                                    if (ins->fxSlots[i].slotIndex == static_cast<int> (slotIdx))
                                    {
                                        foundIdx = static_cast<int> (i);
                                        break;
                                    }
                                }
                                if (foundIdx < 0 && ins->fxSlots.size() < 16u)
                                {
                                    FlpFxSlot slot;
                                    slot.slotIndex = static_cast<int> (slotIdx);
                                    if (hasEnabled)
                                        slot.enabled = (enabled != 0);
                                    ins->fxSlots.push_back (std::move (slot));
                                    foundIdx = static_cast<int> (ins->fxSlots.size()) - 1;
                                }
                                else if (foundIdx >= 0 && hasEnabled)
                                {
                                    ins->fxSlots[static_cast<size_t> (foundIdx)].enabled = (enabled != 0);
                                }
                                currentFxSlotIdx = foundIdx;
                            }
                        }
                    }
                    break;
                }
                case 213: // Plugin state blob (Fruity Wrapper or native plugin state)
                {
                    constexpr size_t kMaxPluginBlobBytes = 16u * 1024u * 1024u;
                    if (payload.size() <= kMaxPluginBlobBytes)
                    {
                        if (inMixerSection)
                        {
                            const int insIdx = currentMixerInsertIdx >= 0
                                                 ? currentMixerInsertIdx
                                                 : std::max (0, mixerNameCursor > 0 ? mixerNameCursor - 1 : 0);
                            if (auto* ins = getOrCreateMixerInsert (proj, insIdx))
                            {
                                if (currentFxSlotIdx >= 0 && static_cast<size_t> (currentFxSlotIdx) < ins->fxSlots.size())
                                    ins->fxSlots[static_cast<size_t> (currentFxSlotIdx)].state.assign (payload.begin(), payload.end());
                                else if (! ins->fxSlots.empty())
                                    ins->fxSlots.back().state.assign (payload.begin(), payload.end());
                            }
                        }
                        else if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        {
                            ch->pluginState.assign (payload.begin(), payload.end());
                        }
                    }
                    break;
                }
                case 215: // Channel basic parameters
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        parseChannelBasicParams (*ch, payload);
                    break;
                case 219: // Channel extended / poly / levels parameters
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        parseChannelExtendedParams (*ch, payload);
                    break;
                case 223: // Automation clip envelope data
                    parseAutomationClipData (proj, currentChannelIdx, payload);
                    break;
                case 224: // Piano roll notes
                    if (auto* pat = getOrCreatePattern (proj, currentPatternId))
                        parsePianoRollNotes (*pat, payload, proj.parseWarnings);
                    break;
                case 225: // Pattern edit events / init automation
                    if (auto* pat = getOrCreatePattern (proj, currentPatternId))
                        parsePatternEditEvents (*pat, payload);
                    break;
                case 227: // Automation clip target link / remote control record
                    parseAutomationLink (proj, payload);
                    break;
                case 229: // Sample trim / start / end / pitch / loop / reverse params
                    if (auto* ch = getOrCreateChannel (proj, currentChannelIdx))
                        parseChannelSampleParams (*ch, payload);
                    break;
                case 233: // Modern Playlist items
                {
                    auto& arr = getOrCreateArrangement (proj, currentArrangementId);
                    parsePlaylistItems (arr, payload, proj.versionMajor, proj.parseWarnings);
                    break;
                }
                case 235: // Mixer insert routing bitmask / byte table
                {
                    inMixerSection = true;
                    if (auto* ins = getOrCreateMixerInsert (proj, mixerRouteCursor++))
                    {
                        ins->hasExplicitRoutes = true;
                        const size_t limit = std::min (payload.size(), maxMixerInserts);
                        for (size_t dst = 0; dst < limit; ++dst)
                        {
                            if (payload[dst] != 0 && static_cast<int> (dst) != ins->index)
                            {
                                bool exists = false;
                                for (const auto& rt : ins->routes)
                                    if (rt.targetInsert == static_cast<int> (dst))
                                        exists = true;
                                if (! exists)
                                    ins->routes.push_back ({ static_cast<int> (dst), 12800 });
                            }
                        }
                    }
                    break;
                }
                case 236: // Mixer insert parameters
                    inMixerSection = true;
                    parseMixerParams (proj, payload);
                    break;
                case 238: // Playlist track info
                {
                    auto& arr = getOrCreateArrangement (proj, currentArrangementId);
                    parsePlaylistTrackInfo (arr, payload, proj.useUtf16);
                    break;
                }
                case 239: // Playlist time markers
                {
                    auto& arr = getOrCreateArrangement (proj, currentArrangementId);
                    parseTimeMarker (arr, payload, proj.useUtf16);
                    break;
                }
                case 241: // FL 20+ Arrangement start
                {
                    ByteReader ar (payload);
                    uint32_t arrId = 0;
                    if (ar.readU32 (arrId))
                        currentArrangementId = arrId;
                    else
                        currentArrangementId = static_cast<uint32_t> (proj.arrangements.size());
                    (void) getOrCreateArrangement (proj, currentArrangementId);
                    break;
                }
                case 242: // FL 20+ Arrangement name
                {
                    auto& arr = getOrCreateArrangement (proj, currentArrangementId);
                    arr.name = decodeFlpString (payload, proj.useUtf16).trim();
                    break;
                }
                default:
                    // Unknown / future FLP event: skipped safely by VLQ length
                    break;
            }
        }
    }

    return result;
}

ParseResult parseFile (const torq::File& file)
{
    ParseResult result;
    if (! file.existsAsFile())
    {
        result.error = "File does not exist: " + file.getFullPathName();
        return result;
    }

    torq::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes) || bytes.isEmpty())
    {
        result.error = "Could not read file: " + file.getFullPathName();
        return result;
    }

    return parseBuffer (std::span<const uint8_t> (static_cast<const uint8_t*> (bytes.getData()), bytes.getSize()));
}

//==============================================================================
// Stage 2: buildSession / isFlpOrZipProject / importFile

bool isFlpOrZipProject (const torq::File& file)
{
    if (! file.existsAsFile())
        return false;

    if (file.hasFileExtension (".flp"))
        return true;

    if (file.hasFileExtension (".zip"))
    {
        torq::ZipFile zip (file);
        const int count = zip.getNumEntries();
        if (count <= 0 || static_cast<size_t> (count) > maxZipEntries)
            return false;

        for (int i = 0; i < count; ++i)
        {
            const auto* entry = zip.getEntry (i);
            if (entry == nullptr)
                continue;

            torq::String safeRel;
            if (! isSafeZipRelativePath (entry->filename, safeRel))
                continue;

            if (isMacOsMetadataPath (safeRel))
                continue;

            if (safeRel.endsWithIgnoreCase (".flp"))
                return true;
        }
    }

    return false;
}

Result buildSession (const FlpProject& project,
                     const torq::File& sourceDir,
                     torq::AudioFormatManager& formats,
                     const Options& options)
{
    const bool allowHostScan = (sourceDir != torq::File()) || (options.extraSampleFolder != torq::File());
    return buildSessionInternal (project, torq::File(), sourceDir, formats, options, allowHostScan);
}

Result importFile (const torq::File& file,
                   torq::AudioFormatManager& formats,
                   const Options& options)
{
    Result result;

    if (! file.existsAsFile())
    {
        result.loaded.error = "File does not exist: " + file.getFullPathName();
        return result;
    }

    if (file.hasFileExtension (".flp"))
    {
        auto parsed = parseFile (file);
        if (! parsed.ok())
        {
            result.loaded.error = parsed.error;
            return result;
        }
        return buildSessionInternal (parsed.project, torq::File(), file.getParentDirectory(), formats, options, true);
    }

    if (file.hasFileExtension (".zip"))
    {
        torq::ZipFile zip (file);
        const int numEntries = zip.getNumEntries();
        if (numEntries <= 0)
        {
            result.loaded.error = "Invalid or empty ZIP archive: " + file.getFileName();
            return result;
        }

        if (static_cast<size_t> (numEntries) > maxZipEntries)
        {
            result.loaded.error = "ZIP archive exceeds maximum entry limit (" + torq::String (static_cast<int> (maxZipEntries)) + ").";
            return result;
        }

        // First validate EVERY entry before extracting anything (zip-slip + zip-bomb defense)
        int flpEntryIndex = -1;
        uint64_t declaredTotal = 0;
        std::vector<std::pair<int, torq::String>> validEntries;
        validEntries.reserve (static_cast<size_t> (numEntries));

        for (int i = 0; i < numEntries; ++i)
        {
            const auto* entry = zip.getEntry (i);
            if (entry == nullptr)
                continue;

            const bool isDirEntry = entry->filename.endsWithChar ('/') || entry->filename.endsWithChar ('\\');
            torq::String candidateName = entry->filename;
            while (candidateName.endsWithChar ('/') || candidateName.endsWithChar ('\\'))
                candidateName = candidateName.dropLastCharacters (1);

            if (isDirEntry && candidateName.isEmpty())
                continue;

            torq::String safeRel;
            if (! isSafeZipRelativePath (candidateName, safeRel))
            {
                result.loaded.error = "Refused unsafe ZIP entry path (possible path traversal): " + entry->filename;
                return result;
            }

            if (isDirEntry || isMacOsMetadataPath (safeRel))
                continue;

            if (entry->uncompressedSize < 0)
            {
                result.loaded.error = "ZIP archive contains invalid entry size.";
                return result;
            }

            const uint64_t entrySize = static_cast<uint64_t> (entry->uncompressedSize);
            if (entrySize > maxZipTotalBytes || declaredTotal > maxZipTotalBytes - entrySize)
            {
                result.loaded.error = "ZIP archive exceeds maximum extracted size limit (2 GiB).";
                return result;
            }
            declaredTotal += entrySize;

            if (flpEntryIndex < 0 && safeRel.endsWithIgnoreCase (".flp"))
                flpEntryIndex = i;

            validEntries.emplace_back (i, safeRel);
        }

        if (flpEntryIndex < 0)
        {
            result.loaded.error = "ZIP archive does not contain an FL Studio project (.flp).";
            return result;
        }

        // Determine extraction folder (default: <ProjectName> Imported Files/ beside the .zip)
        const torq::File extractDir = (options.zipExtractFolder != torq::File())
                                        ? options.zipExtractFolder
                                        : file.getParentDirectory().getChildFile (file.getFileNameWithoutExtension() + " Imported Files");

        if (! extractDir.isDirectory())
        {
            const auto mkRes = extractDir.createDirectory();
            if (mkRes.failed())
            {
                result.loaded.error = "Could not create ZIP extraction folder: " + extractDir.getFullPathName();
                return result;
            }
        }

        // Extract entries while enforcing actual streamed byte limit
        torq::MemoryBlock flpBytes;
        uint64_t extractedBytes = 0;

        for (const auto& [entryIdx, safeRel] : validEntries)
        {
            std::unique_ptr<torq::InputStream> stream (zip.createStreamForEntry (entryIdx));
            if (stream == nullptr)
                continue;

            torq::MemoryBlock content;
            uint8_t chunk[8192];
            while (true)
            {
                const int got = stream->read (chunk, static_cast<int> (sizeof (chunk)));
                if (got <= 0)
                    break;

                const uint64_t ugot = static_cast<uint64_t> (got);
                if (extractedBytes > maxZipTotalBytes - ugot)
                {
                    result.loaded.error = "ZIP archive exceeded maximum extracted size limit (2 GiB) while decompressing.";
                    return result;
                }
                extractedBytes += ugot;
                content.append (chunk, static_cast<size_t> (got));
            }

            if (entryIdx == flpEntryIndex)
            {
                flpBytes = std::move (content);
            }
            else
            {
                const torq::File dest = extractDir.getChildFile (safeRel);
                if (! dest.isAChildOf (extractDir))
                {
                    result.loaded.error = "Refused unsafe extracted destination outside target folder: " + safeRel;
                    return result;
                }
                dest.getParentDirectory().createDirectory();
                dest.replaceWithData (content.getData(), content.getSize());
            }
        }

        auto parsed = parseBuffer (std::span<const uint8_t> (static_cast<const uint8_t*> (flpBytes.getData()), flpBytes.getSize()));
        if (! parsed.ok())
        {
            result.loaded.error = parsed.error;
            return result;
        }

        return buildSessionInternal (parsed.project, extractDir, file.getParentDirectory(), formats, options, true);
    }

    result.loaded.error = "Unsupported file type (expected .flp or .zip): " + file.getFileName();
    return result;
}
} // namespace FlpImport
