#include "MassiveXImport.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>

namespace MassiveXImport
{
namespace
{
    using juce::uint8;
    using juce::uint16;
    using juce::uint32;
    using juce::uint64;

    constexpr size_t maxDecompressedBytes = 32 * 1024 * 1024; // 32 MB safety cap
    constexpr int maxMsgPackDepth = 16;

    //==========================================================================
    // Bounds-checked minimal MessagePack reader (zero external dependencies)
    struct MpReader
    {
        const uint8* data = nullptr;
        size_t size = 0;
        size_t pos = 0;
        bool ok = true;

        bool need (size_t n) noexcept
        {
            if (! ok || n > size - pos)
            {
                ok = false;
                return false;
            }
            return true;
        }

        uint8 u8() noexcept { return need (1) ? data[pos++] : (uint8) 0; }

        uint16 u16be() noexcept
        {
            if (! need (2)) return 0;
            const uint16 v = (uint16) (((uint16) data[pos] << 8) | data[pos + 1]);
            pos += 2;
            return v;
        }

        uint32 u32be() noexcept
        {
            if (! need (4)) return 0;
            const uint32 v = ((uint32) data[pos] << 24) | ((uint32) data[pos + 1] << 16)
                           | ((uint32) data[pos + 2] << 8) | (uint32) data[pos + 3];
            pos += 4;
            return v;
        }

        uint64 u64be() noexcept
        {
            const uint64 hi = u32be();
            const uint64 lo = u32be();
            return (hi << 32) | lo;
        }

        juce::String readStrBytes (size_t n)
        {
            if (! need (n)) return {};
            juce::String s = juce::String::fromUTF8 ((const char*) (data + pos), (int) std::min<size_t> (n, 65536));
            pos += n;
            return s;
        }

        bool readString (juce::String& out)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos++];
            size_t len = 0;
            if ((b & 0xe0) == 0xa0)      len = b & 0x1f;
            else if (b == 0xd9)          len = u8();
            else if (b == 0xda)          len = u16be();
            else if (b == 0xdb)          len = u32be();
            else { ok = false; return false; }
            out = readStrBytes (len);
            return ok;
        }

        bool readInt (int64_t& out)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos++];
            if (b <= 0x7f)          { out = (int64_t) b; return true; }
            if (b >= 0xe0)          { out = (int64_t) (int8_t) b; return true; }
            if (b == 0xcc)          { out = (int64_t) u8(); return ok; }
            if (b == 0xcd)          { out = (int64_t) u16be(); return ok; }
            if (b == 0xce)          { out = (int64_t) u32be(); return ok; }
            if (b == 0xcf)          { out = (int64_t) u64be(); return ok; }
            if (b == 0xd0)          { out = (int64_t) (int8_t) u8(); return ok; }
            if (b == 0xd1)          { out = (int64_t) (int16_t) u16be(); return ok; }
            if (b == 0xd2)          { out = (int64_t) (int32_t) u32be(); return ok; }
            if (b == 0xd3)          { out = (int64_t) u64be(); return ok; }
            ok = false;
            return false;
        }

        bool readNumber (double& out)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos];
            if (b == 0xca)
            {
                ++pos;
                const uint32 bits = u32be();
                float f = 0.0f;
                std::memcpy (&f, &bits, 4);
                out = (double) f;
                return ok;
            }
            if (b == 0xcb)
            {
                ++pos;
                const uint64 bits = u64be();
                double d = 0.0;
                std::memcpy (&d, &bits, 8);
                out = d;
                return ok;
            }
            int64_t iv = 0;
            if (! readInt (iv)) return false;
            out = (double) iv;
            return true;
        }

        bool readBool (bool& out)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos++];
            if (b == 0xc2) { out = false; return true; }
            if (b == 0xc3) { out = true; return true; }
            ok = false;
            return false;
        }

        bool readMapHeader (uint32& count)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos++];
            if ((b & 0xf0) == 0x80)      { count = b & 0x0f; return true; }
            if (b == 0xde)               { count = u16be(); return ok; }
            if (b == 0xdf)               { count = u32be(); return ok; }
            ok = false;
            return false;
        }

        bool readArrayHeader (uint32& count)
        {
            if (! need (1)) return false;
            const uint8 b = data[pos++];
            if ((b & 0xf0) == 0x90)      { count = b & 0x0f; return true; }
            if (b == 0xdc)               { count = u16be(); return ok; }
            if (b == 0xdd)               { count = u32be(); return ok; }
            ok = false;
            return false;
        }

        bool skipValue (int depth = 0)
        {
            if (depth > maxMsgPackDepth || ! need (1)) { ok = false; return false; }
            const uint8 b = data[pos++];
            if (b <= 0x7f || b >= 0xe0 || b == 0xc0 || b == 0xc2 || b == 0xc3) return true;
            if ((b & 0xe0) == 0xa0) return need (b & 0x1f) && ((pos += (b & 0x1f)), true);
            if ((b & 0xf0) == 0x90)
            {
                const uint32 n = b & 0x0f;
                for (uint32 i = 0; i < n; ++i) if (! skipValue (depth + 1)) return false;
                return true;
            }
            if ((b & 0xf0) == 0x80)
            {
                const uint32 n = b & 0x0f;
                for (uint32 i = 0; i < n; ++i) if (! skipValue (depth + 1) || ! skipValue (depth + 1)) return false;
                return true;
            }
            switch (b)
            {
                case 0xc4: { const size_t n = u8();    return need (n) && ((pos += n), true); }
                case 0xc5: { const size_t n = u16be(); return need (n) && ((pos += n), true); }
                case 0xc6: { const size_t n = u32be(); return need (n) && ((pos += n), true); }
                case 0xc7: { const size_t n = u8();    return need (n + 1) && ((pos += n + 1), true); }
                case 0xc8: { const size_t n = u16be(); return need (n + 1) && ((pos += n + 1), true); }
                case 0xc9: { const size_t n = u32be(); return need (n + 1) && ((pos += n + 1), true); }
                case 0xca: case 0xce: case 0xd2: return need (4) && ((pos += 4), true);
                case 0xcb: case 0xcf: case 0xd3: return need (8) && ((pos += 8), true);
                case 0xcc: case 0xd0:            return need (1) && ((pos += 1), true);
                case 0xcd: case 0xd1:            return need (2) && ((pos += 2), true);
                case 0xd4: return need (2) && ((pos += 2), true);
                case 0xd5: return need (3) && ((pos += 3), true);
                case 0xd6: return need (5) && ((pos += 5), true);
                case 0xd7: return need (9) && ((pos += 9), true);
                case 0xd8: return need (17) && ((pos += 17), true);
                case 0xd9: { const size_t n = u8();    return need (n) && ((pos += n), true); }
                case 0xda: { const size_t n = u16be(); return need (n) && ((pos += n), true); }
                case 0xdb: { const size_t n = u32be(); return need (n) && ((pos += n), true); }
                case 0xdc: case 0xdd:
                {
                    const uint32 n = (b == 0xdc) ? (uint32) u16be() : u32be();
                    if (! ok || n > 4000000) { ok = false; return false; }
                    for (uint32 i = 0; i < n; ++i) if (! skipValue (depth + 1)) return false;
                    return true;
                }
                case 0xde: case 0xdf:
                {
                    const uint32 n = (b == 0xde) ? (uint32) u16be() : u32be();
                    if (! ok || n > 500000) { ok = false; return false; }
                    for (uint32 i = 0; i < n; ++i) if (! skipValue (depth + 1) || ! skipValue (depth + 1)) return false;
                    return true;
                }
                default:
                    ok = false;
                    return false;
            }
        }
    };

    //==========================================================================
    // Zlib helper using JUCE's built-in GZIPDecompressorInputStream
    bool inflateZlib (const uint8* src, size_t srcLen, juce::MemoryBlock& dest, size_t maxBytes = maxDecompressedBytes)
    {
        if (src == nullptr || srcLen < 6)
            return false;

        juce::MemoryInputStream mis (src, srcLen, false);
        juce::GZIPDecompressorInputStream gz (&mis, false, juce::GZIPDecompressorInputStream::zlibFormat);

        dest.reset();
        uint8 chunk[16384];
        size_t total = 0;

        while (! gz.isExhausted())
        {
            const int got = gz.read (chunk, (int) sizeof (chunk));
            if (got <= 0)
                break;
            total += (size_t) got;
            if (total > maxBytes)
                return false;
            dest.append (chunk, (size_t) got);
        }

        return dest.getSize() > 0;
    }

    //==========================================================================
    // Parsed Massive X parameter tree
    struct MxTree
    {
        std::map<juce::String, juce::String> strings;
        std::map<juce::String, double> doubles;
        std::map<juce::String, int64_t> ints;
        std::map<juce::String, bool> bools;
        std::map<juce::String, std::vector<int64_t>> intVecs;

        juce::String str (const juce::String& key, const juce::String& fallback = {}) const
        {
            if (const auto it = strings.find (key); it != strings.end())
                return it->second;
            return fallback;
        }

        double num (const juce::String& key, double fallback = 0.0) const
        {
            if (const auto it = doubles.find (key); it != doubles.end())
                return it->second;
            return fallback;
        }

        int64_t integer (const juce::String& key, int64_t fallback = 0) const
        {
            if (const auto it = ints.find (key); it != ints.end())
                return it->second;
            return fallback;
        }

        bool flag (const juce::String& key, bool fallback = false) const
        {
            if (const auto it = bools.find (key); it != bools.end())
                return it->second;
            return fallback;
        }
    };

    bool parsePchkTree (const uint8* data, size_t size, MxTree& out)
    {
        MpReader r { data, size, 0, true };

        while (r.ok && r.pos < r.size)
        {
            juce::String section;
            int64_t marker = 0;
            if (! r.readString (section) || ! r.readInt (marker))
                break;

            auto nextIsMap = [&r]() noexcept
            {
                if (r.pos >= r.size) return false;
                const uint8 nb = r.data[r.pos];
                return (nb & 0xf0) == 0x80 || nb == 0xde || nb == 0xdf;
            };

            if (section == "strings" || section == "floats" || section == "doubles" || section == "ints" || section == "bools")
                if (! nextIsMap())
                    continue;

            if (section == "strings")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 100000) return false;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k, v;
                    if (! r.readString (k)) return false;
                    if (r.pos < r.size && ((r.data[r.pos] & 0xe0) == 0xa0 || r.data[r.pos] == 0xd9 || r.data[r.pos] == 0xda || r.data[r.pos] == 0xdb))
                    {
                        if (! r.readString (v)) return false;
                        out.strings[k] = v;
                    }
                    else
                    {
                        if (! r.skipValue()) return false;
                    }
                }
            }
            else if (section == "floats" || section == "doubles")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 100000) return false;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    double v = 0.0;
                    if (! r.readString (k) || ! r.readNumber (v)) return false;
                    if (std::isfinite (v))
                        out.doubles[k] = v;
                }
            }
            else if (section == "ints")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 100000) return false;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    int64_t v = 0;
                    if (! r.readString (k) || ! r.readInt (v)) return false;
                    out.ints[k] = v;
                }
            }
            else if (section == "bools")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 100000) return false;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    bool v = false;
                    if (! r.readString (k) || ! r.readBool (v)) return false;
                    out.bools[k] = v;
                }
            }
            else if (section == "intVecs")
            {
                int64_t count = 0;
                if (! r.readInt (count) || count < 0 || count > 2000)
                    break;
                for (int64_t i = 0; i < count && r.ok; ++i)
                {
                    juce::String k;
                    uint32 len = 0;
                    if (! r.readString (k) || ! r.readArrayHeader (len) || len > 100000) return false;
                    const bool keep = k.contains ("/page 0/points");
                    std::vector<int64_t> vec;
                    if (keep) vec.reserve (len);
                    for (uint32 j = 0; j < len && r.ok; ++j)
                    {
                        int64_t v = 0;
                        if (! r.readInt (v)) return false;
                        if (keep) vec.push_back (v);
                    }
                    if (keep) out.intVecs[k] = std::move (vec);
                }
            }
            else
            {
                // Remaining sections (charVecs, stringVecs, etc.) not needed for patch translation
                break;
            }
        }

        return ! out.doubles.empty() || ! out.strings.empty();
    }

    //==========================================================================
    // NISI & PLID parsers
    void parseNisi (const uint8* data, size_t size, PresetInfo& info)
    {
        if (size <= 4) return;
        MpReader r { data + 4, size - 4, 0, true };
        uint32 n = 0;
        if (! r.readMapHeader (n) || n > 256) return;

        for (uint32 i = 0; i < n && r.ok; ++i)
        {
            juce::String key;
            if (! r.readString (key)) break;

            if (key == "name")         { r.readString (info.name); }
            else if (key == "author")  { r.readString (info.author); }
            else if (key == "comment") { r.readString (info.comment); }
            else if (key == "bankchain")
            {
                uint32 len = 0;
                if (r.readArrayHeader (len) && len <= 16)
                {
                    for (uint32 j = 0; j < len && r.ok; ++j)
                    {
                        juce::String s;
                        if (r.readString (s) && s.isNotEmpty() && info.bank.isEmpty() && j > 0)
                            info.bank = s;
                    }
                }
            }
            else if (key == "characters")
            {
                uint32 len = 0;
                if (r.readArrayHeader (len) && len <= 64)
                {
                    for (uint32 j = 0; j < len && r.ok; ++j)
                    {
                        juce::String s;
                        if (r.readString (s) && s.isNotEmpty())
                            info.characters.addIfNotAlreadyThere (s);
                    }
                }
            }
            else if (key == "types")
            {
                uint32 len = 0;
                if (r.readArrayHeader (len) && len <= 64)
                {
                    for (uint32 j = 0; j < len && r.ok; ++j)
                    {
                        uint32 subLen = 0;
                        if (r.readArrayHeader (subLen) && subLen <= 8)
                        {
                            for (uint32 k = 0; k < subLen && r.ok; ++k)
                            {
                                juce::String s;
                                if (r.readString (s) && s.isNotEmpty())
                                    info.types.addIfNotAlreadyThere (s);
                            }
                        }
                    }
                }
            }
            else
            {
                r.skipValue();
            }
        }

        if (! info.types.isEmpty())
            info.category = info.types[0];
    }

    bool parsePlidIsMassiveX (const uint8* data, size_t size)
    {
        if (size <= 4) return false;
        MpReader r { data + 4, size - 4, 0, true };
        uint32 n = 0;
        if (! r.readMapHeader (n) || n > 64) return false;

        bool match = false;
        for (uint32 i = 0; i < n && r.ok; ++i)
        {
            juce::String key;
            if (! r.readString (key)) break;
            if (key == "VST.magic")
            {
                int64_t magic = 0;
                if (r.readInt (magic) && magic == 0x4e692448) // 'Ni$H' = Massive X
                    match = true;
            }
            else if (key == "pluginName")
            {
                juce::String pname;
                if (r.readString (pname) && pname.containsIgnoreCase ("Massive X"))
                    match = true;
            }
            else
            {
                r.skipValue();
            }
        }
        return match;
    }

    //==========================================================================
    // Local user-owned .mxwt wavetable index & single-cycle FFT loader
    // Strictly reads ONLY files already present on the user's machine; never bundles NI data.
    juce::String stripHyphensLower (const juce::String& s)
    {
        return s.removeCharacters ("-").trim().toLowerCase();
    }

    struct LoadedMxwt
    {
        std::shared_ptr<const WaveTables::Sampled> sampled;
        double transpositionSemis = 0.0;
    };

    std::mutex wtCacheMutex;
    juce::String cachedWtFolder;
    std::map<juce::String, juce::File> cachedWtByHash;
    std::map<juce::String, LoadedMxwt> cachedSampledByHash;

    juce::String readMxwtHash (const juce::File& file)
    {
        juce::FileInputStream fis (file);
        if (! fis.openedOk() || fis.getTotalLength() < 16)
            return {};

        uint8 compressed[4096];
        const int compRead = fis.read (compressed, (int) sizeof (compressed));
        if (compRead < 16)
            return {};

        // Decompress just the first 2 KB to read meta/hash quickly without loading multi-MB tables
        juce::MemoryInputStream mis (compressed + 4, (size_t) (compRead - 4), false);
        juce::GZIPDecompressorInputStream gz (&mis, false, juce::GZIPDecompressorInputStream::zlibFormat);
        uint8 head[2048];
        const int got = gz.read (head, (int) sizeof (head));
        if (got <= 16)
            return {};

        MpReader r { head, (size_t) got, 0, true };
        juce::String sec;
        int64_t marker = 0;
        uint32 n = 0;
        if (! r.readString (sec) || sec != "strings" || ! r.readInt (marker) || marker <= 1 || ! r.readMapHeader (n) || n > 64)
            return {};

        for (uint32 i = 0; i < n && r.ok; ++i)
        {
            juce::String k, v;
            if (! r.readString (k) || ! r.readString (v)) break;
            if (k == "meta/hash")
                return stripHyphensLower (v);
        }
        return {};
    }

    LoadedMxwt loadLocalMxwt (const juce::String& rawHash, const juce::File& folder)
    {
        const auto hash = stripHyphensLower (rawHash);
        if (hash.isEmpty() || ! folder.isDirectory())
            return {};

        juce::File targetFile;
        {
            const std::lock_guard<std::mutex> lock (wtCacheMutex);
            if (cachedWtFolder != folder.getFullPathName())
            {
                cachedWtFolder = folder.getFullPathName();
                cachedWtByHash.clear();
                cachedSampledByHash.clear();

                for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.mxwt", juce::File::findFiles))
                {
                    const auto h = readMxwtHash (entry.getFile());
                    if (h.isNotEmpty())
                        cachedWtByHash[h] = entry.getFile();
                }
            }

            if (const auto hit = cachedSampledByHash.find (hash); hit != cachedSampledByHash.end())
                return hit->second;

            if (const auto fIt = cachedWtByHash.find (hash); fIt != cachedWtByHash.end())
                targetFile = fIt->second;
            else
                return {};
        }

        // Load and decompress the single requested local .mxwt file
        juce::MemoryBlock raw, dec;
        if (! targetFile.loadFileAsData (raw) || raw.getSize() < 16)
            return {};

        if (! inflateZlib ((const uint8*) raw.getData() + 4, raw.getSize() - 4, dec, 24 * 1024 * 1024))
            return {};

        MpReader r { (const uint8*) dec.getData(), dec.getSize(), 0, true };
        juce::String tableName = targetFile.getFileNameWithoutExtension();
        int wtEntries = 0;
        double transposition = 0.0;
        bool hasTransposition = false;
        uint32 wtTotalLen = 0;
        size_t wtDataStart = 0;

        while (r.ok && r.pos < r.size)
        {
            juce::String sec;
            int64_t marker = 0;
            if (! r.readString (sec) || ! r.readInt (marker))
                break;

            if (marker <= 1)
                continue;

            if (sec == "strings")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 128) break;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k, v;
                    if (! r.readString (k) || ! r.readString (v)) break;
                    if (k == "meta/name" && v.isNotEmpty()) tableName = v;
                }
            }
            else if (sec == "ints")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 128) break;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    int64_t v = 0;
                    if (! r.readString (k) || ! r.readInt (v)) break;
                    if (k == "root/wtEntries") wtEntries = (int) v;
                }
            }
            else if (sec == "floats" || sec == "doubles")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 128) break;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    double v = 0.0;
                    if (! r.readString (k) || ! r.readNumber (v)) break;
                    if (k == "root/transposition" && std::isfinite (v)) transposition = v;
                }
            }
            else if (sec == "bools")
            {
                uint32 n = 0;
                if (! r.readMapHeader (n) || n > 128) break;
                for (uint32 i = 0; i < n && r.ok; ++i)
                {
                    juce::String k;
                    bool v = false;
                    if (! r.readString (k) || ! r.readBool (v)) break;
                    if (k == "root/hasTransposition") hasTransposition = v;
                }
            }
            else if (sec == "charVecs" || sec == "intVecs" || sec == "doubleVecs" || sec == "stringVecs")
            {
                int64_t cnt = 0;
                if (! r.readInt (cnt) || cnt < 0 || cnt > 512) break;
                for (int64_t i = 0; i < cnt && r.ok; ++i)
                {
                    if (! r.skipValue() || ! r.skipValue()) break;
                }
            }
            else if (sec == "floatVecs")
            {
                int64_t cnt = 0;
                if (! r.readInt (cnt) || cnt < 0 || cnt > 64) break;
                for (int64_t i = 0; i < cnt && r.ok; ++i)
                {
                    juce::String k;
                    if (! r.readString (k)) break;
                    if (k == "root/wtData")
                    {
                        uint32 len = 0;
                        if (! r.readArrayHeader (len) || len < 2049 || len > 4000000) break;
                        wtTotalLen = len;
                        wtDataStart = r.pos;
                        break;
                    }
                    else
                    {
                        if (! r.skipValue()) break;
                    }
                }
                break;
            }
            else
            {
                break;
            }
        }

        if (wtEntries <= 0 || wtTotalLen < 2049 || wtDataStart == 0)
            return {};

        const size_t stride = (size_t) wtTotalLen / (size_t) wtEntries;
        if (stride < 2049)
            return {};

        constexpr int cycleSize = 2048;
        const int outFrames = std::clamp (wtEntries, 2, WaveTables::Sampled::maxWaveformFrames);
        std::vector<float> cycles ((size_t) outFrames * (size_t) cycleSize, 0.0f);

        // Fast path: packed 5-byte msgpack float32 elements (0xca + 4-byte BE float) -> O(1) seek per frame.
        // Skip the leading 1-sample cubic guard sample (offset +1 -> samples [1..2048]).
        const bool packedFloat32 = (wtDataStart + (size_t) wtTotalLen * 5 <= r.size) && (r.data[wtDataStart] == 0xca);
        std::vector<float> fallbackAll;
        if (! packedFloat32)
        {
            r.pos = wtDataStart;
            fallbackAll.resize (wtTotalLen, 0.0f);
            for (uint32 j = 0; j < wtTotalLen && r.ok; ++j)
            {
                double fv = 0.0;
                if (! r.readNumber (fv)) break;
                fallbackAll[j] = (float) fv;
            }
        }

        for (int f = 0; f < outFrames; ++f)
        {
            const int srcIdx = (wtEntries == 1) ? 0
                             : std::clamp ((int) std::lround ((double) f * (double) (wtEntries - 1) / (double) (outFrames - 1)), 0, wtEntries - 1);

            float* dst = cycles.data() + (size_t) f * (size_t) cycleSize;
            if (packedFloat32)
            {
                const size_t baseOff = wtDataStart + ((size_t) srcIdx * stride + 1u) * 5u;
                for (int s = 0; s < cycleSize; ++s)
                {
                    const uint8* p = r.data + baseOff + (size_t) s * 5u;
                    if (p[0] != 0xca) break;
                    const uint32 bits = ((uint32) p[1] << 24) | ((uint32) p[2] << 16) | ((uint32) p[3] << 8) | (uint32) p[4];
                    float fv = 0.0f;
                    std::memcpy (&fv, &bits, 4);
                    dst[s] = std::isfinite (fv) ? fv : 0.0f;
                }
            }
            else
            {
                const float* cycle = fallbackAll.data() + (size_t) srcIdx * stride + 1u;
                std::memcpy (dst, cycle, (size_t) cycleSize * sizeof (float));
            }
        }

        LoadedMxwt result;
        result.sampled = WaveTables::makeSampledWaveforms (cycles, outFrames, cycleSize, 261.625565, tableName);
        result.transpositionSemis = hasTransposition ? transposition : 0.0;
        if (result.sampled != nullptr)
        {
            const std::lock_guard<std::mutex> lock (wtCacheMutex);
            cachedSampledByHash[hash] = result;
        }
        return result;
    }

    //==========================================================================
    // Local user-owned Massive X Noisetables (.wav) UUID index & in-place loader
    // Strictly reads ONLY files already present on the user's machine; never bundles NI audio.
    std::mutex noiseCacheMutex;
    juce::String cachedNoiseFolder;
    std::map<juce::String, juce::File> cachedNoiseByUuid;
    std::map<juce::String, std::shared_ptr<const WaveSynth::NoiseSample>> cachedNoiseSampleByUuid;

    juce::String readNoiseWavUuid (const juce::File& file)
    {
        juce::FileInputStream fis (file);
        const auto total = fis.getTotalLength();
        if (! fis.openedOk() || total < 64)
            return {};

        // NI stores the noise UUID in the trailing ID3 GEOB chunk (last 4 KB)
        const int64 readLen = std::min<int64> (4096, total);
        fis.setPosition (total - readLen);
        std::vector<char> tail ((size_t) readLen, 0);
        const int got = fis.read (tail.data(), (int) readLen);
        if (got < 40) return {};

        const juce::String s = juce::String::fromUTF8 (tail.data(), got);
        const int idx = s.indexOf ("uuid");
        if (idx < 0) return {};

        // Scan forward from "uuid" for a 36-char hyphenated UUID (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)
        for (int i = idx + 4; i + 36 <= s.length() && i < idx + 24; ++i)
        {
            if (s[i + 8] == '-' && s[i + 13] == '-' && s[i + 18] == '-' && s[i + 23] == '-')
                return stripHyphensLower (s.substring (i, i + 36));
        }
        return {};
    }

    std::shared_ptr<const WaveSynth::NoiseSample> loadLocalNoiseSample (const juce::String& rawUuid, const juce::File& folder)
    {
        const auto id = stripHyphensLower (rawUuid);
        if (id.isEmpty() || ! folder.isDirectory())
            return nullptr;

        juce::File targetFile;
        {
            const std::lock_guard<std::mutex> lock (noiseCacheMutex);
            if (cachedNoiseFolder != folder.getFullPathName())
            {
                cachedNoiseFolder = folder.getFullPathName();
                cachedNoiseByUuid.clear();
                cachedNoiseSampleByUuid.clear();

                for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.wav", juce::File::findFiles))
                {
                    const auto u = readNoiseWavUuid (entry.getFile());
                    if (u.isNotEmpty())
                        cachedNoiseByUuid[u] = entry.getFile();
                }
            }

            if (const auto hit = cachedNoiseSampleByUuid.find (id); hit != cachedNoiseSampleByUuid.end())
                return hit->second;
            if (const auto fIt = cachedNoiseByUuid.find (id); fIt != cachedNoiseByUuid.end())
                targetFile = fIt->second;
            else
                return nullptr;
        }

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (targetFile), true));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return nullptr;

        const int maxSamples = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 8.0));
        juce::AudioBuffer<float> buf ((int) std::min<unsigned int> (2u, reader->numChannels), maxSamples);
        if (! reader->read (&buf, 0, maxSamples, 0, true, buf.getNumChannels() > 1))
            return nullptr;

        auto ns = std::make_shared<WaveSynth::NoiseSample>();
        ns->sampleRate = reader->sampleRate;
        ns->name = targetFile.getFileNameWithoutExtension();
        ns->samples.resize ((size_t) maxSamples, 0.0f);
        if (buf.getNumChannels() == 1)
        {
            std::memcpy (ns->samples.data(), buf.getReadPointer (0), (size_t) maxSamples * sizeof (float));
        }
        else
        {
            const float* l = buf.getReadPointer (0);
            const float* r = buf.getReadPointer (1);
            for (int i = 0; i < maxSamples; ++i)
                ns->samples[(size_t) i] = 0.5f * (l[i] + r[i]);
        }

        const std::lock_guard<std::mutex> lock (noiseCacheMutex);
        cachedNoiseSampleByUuid[id] = ns;
        return ns;
    }

    //==========================================================================
    // Clean-room calibrated parameter mapping helpers (Massive X -> WaveSynth)
    double piecewiseLogInterp (double x, const std::pair<double, double>* pts, size_t n) noexcept
    {
        const double c = std::clamp (x, 0.0, 1.0);
        if (c <= pts[0].first) return pts[0].second;
        for (size_t i = 1; i < n; ++i)
        {
            if (c <= pts[i].first)
            {
                const double t = (c - pts[i - 1].first) / (pts[i].first - pts[i - 1].first);
                const double a = pts[i - 1].second;
                const double b = pts[i].second;
                if (i == 1)
                    return a + (b - a) * std::pow (t, 1.35);
                return a * std::pow (b / a, t);
            }
        }
        return pts[n - 1].second;
    }

    // Calibrated against Massive X standard envelope Attack display (0.5ms .. 16.6s)
    double mxAttackMs (double x) noexcept
    {
        static constexpr std::pair<double, double> pts[] = {
            { 0.0, 0.5 }, { 0.2, 60.3 }, { 0.4, 249.0 }, { 0.5, 433.0 },
            { 0.6, 792.0 }, { 0.8, 3490.0 }, { 1.0, 10000.0 }
        };
        return std::clamp (piecewiseLogInterp (x, pts, std::size (pts)), 0.0, 10000.0);
    }

    // Calibrated against Massive X standard envelope Decay/Release display (2.8ms .. 100s).
    // Massive X measures time to -60 dB (6.9 time constants), whereas WaveSynth's Segment reaches
    // zero at T: amp envelopes need ~0.48x to match linear amplitude drop, while modulation
    // envelopes (driving logarithmic cutoff octaves) need ~0.85x with an exponential curve.
    double mxDecayRawMs (double x) noexcept
    {
        static constexpr std::pair<double, double> pts[] = {
            { 0.0, 2.8 }, { 0.2, 219.0 }, { 0.4, 1130.0 }, { 0.5, 2480.0 },
            { 0.6, 5490.0 }, { 0.8, 10000.0 }, { 1.0, 10000.0 }
        };
        return std::clamp (piecewiseLogInterp (x, pts, std::size (pts)), 2.8, 10000.0);
    }

    double mxDecayMs (double x) noexcept    { return std::clamp (mxDecayRawMs (x) * 0.48, 2.8, 10000.0); }
    double mxModDecayMs (double x) noexcept { return std::clamp (mxDecayRawMs (x) * 0.85, 2.8, 10000.0); }

    // Calibrated against Massive X standard filter Cutoff display (11.5 Hz .. 28.1 kHz)
    double mxCutoffHz (double x) noexcept
    {
        const double c = std::clamp (x, 0.0, 1.0);
        return std::clamp (11.5 * std::pow (2443.5, c), 20.0, 20000.0);
    }

    double normToGlideMs (double x) noexcept
    {
        const double c = std::clamp (x, 0.0, 1.0);
        return std::clamp (1500.0 * std::pow (c, 2.5), 0.0, 2000.0);
    }

    int mapWarpMode (const juce::String& mode) noexcept
    {
        if (mode.equalsIgnoreCase ("Hardsync")) return (int) WaveSynth::Warp::sync;
        if (mode.equalsIgnoreCase ("Bend"))     return (int) WaveSynth::Warp::bend;
        if (mode.equalsIgnoreCase ("Mirror"))   return (int) WaveSynth::Warp::mirror;
        if (mode.equalsIgnoreCase ("Formant"))  return (int) WaveSynth::Warp::squeeze;
        if (mode.equalsIgnoreCase ("Wrap") || mode.equalsIgnoreCase ("Gorilla")) return (int) WaveSynth::Warp::fold;
        if (mode.equalsIgnoreCase ("Jitter") || mode.equalsIgnoreCase ("Random")) return (int) WaveSynth::Warp::crush;
        return (int) WaveSynth::Warp::off;
    }

    int pickFallbackTable (const PresetInfo& info, const juce::String& warpMode, int oscIdx) noexcept
    {
        const auto allTags = (info.types.joinIntoString (" ") + " " + info.characters.joinIntoString (" ")).toLowerCase();
        if (warpMode.equalsIgnoreCase ("Formant") || allTags.contains ("vocal") || allTags.contains ("vox"))
            return (int) WaveTables::Table::vowel;
        if (allTags.contains ("metallic") || allTags.contains ("bell") || allTags.contains ("perc"))
            return (int) WaveTables::Table::metal;
        if (allTags.contains ("fm") || allTags.contains ("digital") || allTags.contains ("glass"))
            return (int) WaveTables::Table::fm;
        if (allTags.contains ("growl") || allTags.contains ("distort") || allTags.contains ("acid") || allTags.contains ("dirty"))
            return (int) WaveTables::Table::growl;
        if (allTags.contains ("sub") && oscIdx == 0)
            return (int) WaveTables::Table::sub;
        if (allTags.contains ("organ") || allTags.contains ("additive") || allTags.contains ("choir"))
            return (int) WaveTables::Table::additive;
        if (allTags.contains ("pluck") || allTags.contains ("guitar"))
            return (int) WaveTables::Table::pulse;
        return oscIdx == 0 ? (int) WaveTables::Table::analog : (int) WaveTables::Table::pulse;
    }

    int mapFilterType (const juce::String& plugin, const juce::String& subType) noexcept
    {
        if (plugin.containsIgnoreCase ("Comb"))
            return (int) WaveSynth::FilterType::comb;
        if (subType.containsIgnoreCase ("HP"))
            return (plugin.containsIgnoreCase ("SV") || plugin.containsIgnoreCase ("Asimov"))
                 ? (int) WaveSynth::FilterType::svfHigh : (int) WaveSynth::FilterType::ladderHigh;
        if (subType.containsIgnoreCase ("BP"))
            return (plugin.containsIgnoreCase ("SV") || plugin.containsIgnoreCase ("Asimov"))
                 ? (int) WaveSynth::FilterType::svfBand : (int) WaveSynth::FilterType::ladderBand;
        if (subType.containsIgnoreCase ("Notch") || subType.containsIgnoreCase ("BR"))
            return (int) WaveSynth::FilterType::svfNotch;
        if (subType.containsIgnoreCase ("LP4") || subType.containsIgnoreCase ("24") || subType.containsIgnoreCase ("Monark"))
            return (int) WaveSynth::FilterType::ladder24;
        if (subType.containsIgnoreCase ("LP2") || subType.containsIgnoreCase ("12"))
            return (plugin.containsIgnoreCase ("SV")) ? (int) WaveSynth::FilterType::svfLow : (int) WaveSynth::FilterType::ladder12;
        if (plugin.containsIgnoreCase ("SV2") || plugin.containsIgnoreCase ("SVParallel"))
            return (int) WaveSynth::FilterType::svfLow;
        return (int) WaveSynth::FilterType::ladder24;
    }

    int destinationIndexFor (const juce::String& destId)
    {
        const auto& ids = WaveSynth::destinationIds();
        const int idx = ids.indexOf (destId);
        return idx >= 0 ? idx + 1 : 0; // +1 because choice 0 is "None"
    }

    juce::String mapTargetPathToDestId (const juce::String& key)
    {
        if (key.contains ("FilterSlot/") && (key.contains ("/Cutoff/") || key.contains ("/Freq/") || key.contains ("/Pitch/"))) return "filter1Cutoff";
        if (key.contains ("FilterSlot/") && key.contains ("/Lowpass/"))  return "filter2Cutoff";
        if (key.contains ("FilterSlot/") && (key.contains ("/Res/") || key.contains ("/Decay/")))      return "filter1Resonance";
        if (key.contains ("FilterSlot/") && (key.contains ("/Load/") || key.contains ("/Drive/")))     return "filter1Drive";
        if (key.contains ("MainOsc1Slot/") && key.contains ("/Pos/"))   return "osc1Position";
        if (key.contains ("MainOsc1Slot/") && key.contains ("/Pitch/")) return "osc1Pitch";
        if (key.contains ("MainOsc1Slot/") && key.contains ("/Level/")) return "osc1Volume";
        if (key.contains ("MainOsc1Slot/") && key.contains ("/Alg"))    return "osc1WarpAmount";
        if (key.contains ("MainOsc2Slot/") && key.contains ("/Pos/"))   return "osc2Position";
        if (key.contains ("MainOsc2Slot/") && key.contains ("/Pitch/")) return "osc2Pitch";
        if (key.contains ("MainOsc2Slot/") && key.contains ("/Level/")) return "osc2Volume";
        if (key.contains ("MainOsc2Slot/") && key.contains ("/Alg"))    return "osc2WarpAmount";
        if ((key.contains ("Noise1Slot/") || key.contains ("Noise2Slot/")) && key.contains ("/Level/")) return "noiseLevel";
        if (key.contains ("NotePitchPlugin/Spread/"))                   return "osc1UnisonSpread";
        if (key.contains ("PolyphonicMixdown/Pan/"))                    return "ampPan";
        if (key.contains ("output/Level/") || key.contains ("PolyphonicMixdown/Level/")) return "ampLevel";
        if (key.contains ("EcoReverb/DW/"))                             return "fxReverbMix";
        if (key.contains ("StereoDelay/DW/"))                           return "fxDelayMix";
        if (key.contains ("StereoDelay/FB/") || key.contains ("StereoDelay/Feed/")) return "fxDelayFeedback";
        if (key.contains ("QuadChorus/DW/") || key.contains ("Flanger/DW/"))        return "fxChorusMix";
        if (key.contains ("Phaser/DW/"))                                return "fxPhaserMix";
        if (key.contains ("GenDistPlugin/Drive/"))                      return "fxDriveAmount";
        return {};
    }

    struct RoutingGraph
    {
        std::map<juce::String, std::vector<juce::String>> edges;
        bool hasAnyEdges = false;

        void parse (const MxTree& t, const juce::String& u1)
        {
            std::map<int, juce::String> srcs, dsts;
            const juce::String pref = u1 + "routing/routingConnectionsState/connections/";
            for (const auto& [k, val] : t.strings)
            {
                if (! k.startsWith (pref)) continue;
                const auto leaf = k.substring (pref.length());
                const auto node = val.fromLastOccurrenceOf ("/", false, false);
                if (leaf.startsWith ("src"))
                    srcs[leaf.substring (3).getIntValue()] = node;
                else if (leaf.startsWith ("dst"))
                    dsts[leaf.substring (3).getIntValue()] = node;
            }
            for (const auto& [idx, s] : srcs)
            {
                if (const auto it = dsts.find (idx); it != dsts.end() && s.isNotEmpty() && it->second.isNotEmpty())
                {
                    edges[s].push_back (it->second);
                    hasAnyEdges = true;
                }
            }
        }

        bool canReach (const juce::String& start, const std::vector<juce::String>& targets, const juce::String& avoidNode = {}) const
        {
            if (! hasAnyEdges) return true;
            std::vector<juce::String> stack { start };
            std::vector<juce::String> visited;
            while (! stack.empty())
            {
                const auto cur = stack.back();
                stack.pop_back();
                if (cur == avoidNode) continue;
                for (const auto& tgt : targets)
                    if (cur == tgt) return true;
                if (std::find (visited.begin(), visited.end(), cur) != visited.end()) continue;
                visited.push_back (cur);
                if (const auto it = edges.find (cur); it != edges.end())
                    for (const auto& nxt : it->second)
                        if (nxt != "FilterMod" && nxt != "FbkIn")
                            stack.push_back (nxt);
            }
            return false;
        }
    };

    void translateTree (const MxTree& t, const juce::File& wtFolder, ImportResult& out)
    {
        auto& v = out.values;
        const juce::String u1 = "root/engine/unit1/";

        // Defaults: clean, predictable baseline
        v["ampLevel"] = -6.0;
        v["ampVelocity"] = 50.0;
        v["filterRouting"] = 0.0;
        v["filter2Type"] = (double) (int) WaveSynth::FilterType::off;
        v["noiseLevel"] = 0.0;
        v["noiseType"] = 1.0; // Pink (much closer to Massive X's filtered textures than harsh raw white)
        v["noiseColour"] = -20.0;
        for (int o = 1; o <= WaveSynth::numOscillators; ++o)
        {
            const auto oid = "osc" + juce::String (o);
            v[oid + "On"] = 0.0;
            v[oid + "Route"] = 0.0;
        }
        for (int s = 1; s <= WaveSynth::numSlots; ++s)
        {
            v["mod" + juce::String (s) + "Source"] = 0.0;
            v["mod" + juce::String (s) + "Destination"] = 0.0;
            v["mod" + juce::String (s) + "Amount"] = 0.0;
        }

        // 0a. Read initial static values of Massive X macros (macro1..16 + macroMW)
        // Massive X stores saved macro knob positions under .../macroValue/normalizedValue
        std::map<juce::String, double> staticMacroVals;
        for (const auto& [k, val] : t.doubles)
        {
            if (k.startsWith ("root/engine/global/macros/")
                && (k.endsWith ("/macroValue/normalizedValue") || k.endsWith ("/Knob/parameterState/normalizedValue")))
            {
                const auto mid = k.substring (26).upToFirstOccurrenceOf ("/", false, false);
                if (mid.startsWith ("macro") && mid != "macroPB" && mid != "macroAT")
                    staticMacroVals[mid] = std::clamp (val, 0.0, 1.0);
            }
        }

        // Index all connected, unmuted modulation targets grouped by parent parameter path
        struct ModLink
        {
            juce::String targetBase;
            juce::String srcPath;
            double normAmt = 0.5;
            bool hasNormAmt = false;
            int64_t rawPitchAmt = 0;
            bool hasRawPitchAmt = false;
        };
        std::map<juce::String, std::vector<ModLink>> modsByParam;
        std::vector<ModLink> allActiveMods;

        for (const auto& [key, connected] : t.bools)
        {
            if (! connected || ! key.endsWith ("/modulationTargetNodeState/isConnected"))
                continue;
            const auto nodeBase = key.dropLastCharacters (11); // drop "isConnected"
            if (t.flag (nodeBase + "isMuted", false))
                continue;

            const auto targetBase = key.upToLastOccurrenceOf ("/modulationTargetNodeState/isConnected", false, false);
            const auto paramPath = targetBase.upToLastOccurrenceOf ("/", false, false);
            ModLink link;
            link.targetBase = targetBase;
            link.srcPath = t.str (nodeBase + "modulationSource");
            if (const auto it = t.doubles.find (targetBase + "/modulationAmountState/normalizedValue"); it != t.doubles.end())
            {
                link.normAmt = it->second;
                link.hasNormAmt = true;
            }
            if (const auto it = t.ints.find (targetBase + "/modulationAmountState/rawValue"); it != t.ints.end())
            {
                link.rawPitchAmt = it->second;
                link.hasRawPitchAmt = true;
            }
            modsByParam[paramPath].push_back (link);
            allActiveMods.push_back (link);
        }

        auto staticMacroValueFor = [&] (const juce::String& srcPath) -> std::optional<double>
        {
            if (! srcPath.contains ("/macros/")) return std::nullopt;
            const auto mid = srcPath.fromLastOccurrenceOf ("/", false, false);
            if (const auto it = staticMacroVals.find (mid); it != staticMacroVals.end())
                return it->second;
            return std::nullopt;
        };

        // Effective normalized value of a Massive X knob AFTER applying saved preset macro / ModWheel offsets
        auto effectiveNorm = [&] (const juce::String& paramPath, double fallback) -> double
        {
            double base = t.num (paramPath + "/Knob/parameterState/normalizedValue", fallback);
            if (const auto it = modsByParam.find (paramPath); it != modsByParam.end())
            {
                for (const auto& link : it->second)
                {
                    if (! link.hasNormAmt) continue;
                    if (const auto mv = staticMacroValueFor (link.srcPath))
                        base += (*mv) * (link.normAmt - 0.5) * 2.0;
                }
            }
            return std::clamp (base, 0.0, 1.0);
        };

        auto hasDynamicModOn = [&] (const juce::String& paramPath) -> bool
        {
            if (const auto it = modsByParam.find (paramPath); it != modsByParam.end())
            {
                for (const auto& link : it->second)
                {
                    if (staticMacroValueFor (link.srcPath).has_value()) continue;
                    if (link.hasNormAmt && std::abs (link.normAmt - 0.5) > 0.015) return true;
                }
            }
            return false;
        };

        // 0b. Parse routing graph
        RoutingGraph graph;
        graph.parse (t, u1);
        const double auxLevel = effectiveNorm (u1 + "audioPluginSlots/AuxiliaryAmplifierSlot/audioPlugins/AuxiliaryAmplifierPlugin/Aux", 0.0);
        std::vector<juce::String> outputSinks { "UnitFX1", "UnitFX2", "UnitFX3" };
        if (auxLevel > 0.02)
            outputSinks.push_back ("Aux");

        auto nodeReachesOutput = [&] (const juce::String& n) { return graph.canReach (n, outputSinks); };
        auto nodeHitsFilter = [&] (const juce::String& n) { return graph.canReach (n, { "Filter" }) && nodeReachesOutput ("Filter"); };
        auto nodeBypassesFilter = [&] (const juce::String& n) { return graph.canReach (n, outputSinks, "Filter"); };

        const bool filterSlotActive = t.flag (u1 + "audioPluginSlots/FilterSlot/pluginSlotActive", true);
        const juce::String filterPlugin = t.str (u1 + "audioPluginSlots/FilterSlot/selectedPlugin");
        const bool filterEnabled = filterSlotActive && filterPlugin.isNotEmpty()
                                && ! filterPlugin.containsIgnoreCase ("Bypass")
                                && nodeReachesOutput ("Filter");

        // 1. Voice mode, Unison, Glide & Master Pitch (NotePitchPlugin)
        const int voiceAlloc = (int) t.integer (u1 + "genericAdapters/VoicePage/VoiceAllocation/VoiceAllocationEntry/indexState/value", 0);
        v["voiceMode"] = (voiceAlloc == 1) ? 1.0 : (voiceAlloc == 2 ? 2.0 : 0.0);
        const int unisonIdx = (int) t.integer (u1 + "genericAdapters/VoicePage/UnisonVoices/UnisonVoices_1/indexState/value", 0);
        const int unisonVoices = std::clamp (unisonIdx + 1, 1, WaveSynth::maxUnison);
        const juce::String npPref = u1 + "audioPluginSlots/NotePitchSlot/audioPlugins/NotePitchPlugin/";
        const double unisonSpread = effectiveNorm (npPref + "Spread", 0.25);
        const double unisonDetune = effectiveNorm (npPref + "ChordDetune", 0.12);
        const double glideNorm = effectiveNorm (npPref + "Glide", 0.0);
        v["glideTime"] = glideNorm > 0.01 ? normToGlideMs (glideNorm) : 0.0;

        // Unison Chord mode (NotePitchPlugin/Chord + ChordData when unison > 1)
        const double chordAmt = effectiveNorm (npPref + "Chord", 0.0);
        if (unisonVoices > 1 && chordAmt > 0.05)
        {
            const int cIdx = (int) t.integer (npPref + "ChordData/indexState/value", 0);
            v["unisonChord"] = (double) std::clamp ((cIdx % 8) + 1, 1, 8);
        }

        // Master pitch transpose in semitones (milli-semitones in NotePitchPlugin!)
        const double masterPitchSemis = (double) t.integer (npPref + "Pitch/TuningKnob/tuningState/rawValue", 0) / 1000.0;

        bool anyOscDirect = false;
        bool anyOscFiltered = false;

        auto routeForNode = [&] (const juce::String& node) -> double
        {
            if (! filterEnabled) return 0.0;
            const bool hits = nodeHitsFilter (node);
            const bool bypass = nodeBypassesFilter (node);
            if (! hits && bypass) { anyOscDirect = true; return 100.0; }
            if (hits && bypass)   { anyOscDirect = true; anyOscFiltered = true; return 50.0; }
            anyOscFiltered = true;
            return 0.0;
        };

        // 2. Main Oscillators 1 & 2 (OscA / OscB)
        double stdAlg1WeightedSum = 0.0;
        double stdAlg1WeightTotal = 0.0;
        for (int o = 0; o < 2; ++o)
        {
            const juce::String slot = "MainOsc" + juce::String (o + 1) + "Slot";
            const juce::String node = o == 0 ? "OscA" : "OscB";
            const juce::String pref = u1 + "audioPluginSlots/" + slot + "/audioPlugins/Wavetable/";
            const juce::String oid = "osc" + juce::String (o + 1);

            const bool slotActive = t.flag (u1 + "audioPluginSlots/" + slot + "/pluginSlotActive", true);
            const bool wired = nodeReachesOutput (node);
            const double level = effectiveNorm (pref + "Level", o == 0 ? 1.0 : 0.0);
            const bool modDriven = hasDynamicModOn (pref + "Level");
            const bool active = slotActive && wired && (level > 0.005 || modDriven);
            v[oid + "On"] = active ? 1.0 : 0.0;
            if (! active) continue;

            ++out.oscsMapped;
            const juce::String wtHash = t.str (pref + "wavetable/hash");
            const juce::String warpMode = t.str (pref + "Mode/selectedEntryName", "Standard");

            double wtTransposition = 0.0;
            if (auto loaded = loadLocalMxwt (wtHash, wtFolder); loaded.sampled != nullptr)
            {
                out.sampledTables[(size_t) o] = std::move (loaded.sampled);
                wtTransposition = loaded.transpositionSemis;
                v[oid + "Table"] = (double) (int) WaveTables::Table::sampled;
                ++out.localWavetablesLoaded;
            }
            else
            {
                v[oid + "Table"] = (double) pickFallbackTable (out.info, warpMode, o);
            }

            v[oid + "Position"] = effectiveNorm (pref + "Pos", 0.5) * 100.0;

            const int warpIdx = mapWarpMode (warpMode);
            v[oid + "Warp"] = (double) warpIdx;
            if (warpIdx != (int) WaveSynth::Warp::off)
                v[oid + "WarpAmount"] = effectiveNorm (pref + "Alg2/Alg2_3", 0.35) * 100.0;

            // In Massive X "Standard" mode, Alg1_1 is harmonic mellowing/damping (1.0 = full bright,
            // <0.8 = gently damped highs) — NEVER phase-squeeze! Only use Warp2 for non-Standard warp modes.
            const double alg1 = effectiveNorm (pref + "Alg1/Alg1_1", 1.0);
            if (warpMode.equalsIgnoreCase ("Standard"))
            {
                const double w = std::max (0.1, level);
                stdAlg1WeightedSum += alg1 * w;
                stdAlg1WeightTotal += w;
            }
            else if (alg1 < 0.96)
            {
                v[oid + "Warp2"] = std::clamp ((1.0 - alg1) * 55.0, 0.0, 85.0);
            }

            // Combine oscillator pitch + NotePitch master transpose + wavetable transposition
            const double oscSemis = (double) t.integer (pref + "Pitch/TuningKnob/tuningState/rawValue", 0) / 1000.0;
            const double semisTotal = oscSemis + masterPitchSemis + wtTransposition;
            const double semisInt = std::clamp (std::round (semisTotal), -24.0, 24.0);
            const double cents = std::clamp ((semisTotal - semisInt) * 100.0, -100.0, 100.0);
            v[oid + "Pitch"] = semisInt;
            v[oid + "Fine"] = cents;
            // WaveSynth uses oscGain = (vol/100)^2 -> sqrt(level) gives faithful linear gain curve
            v[oid + "Volume"] = std::clamp (std::sqrt (level) * 95.0, 0.0, 100.0);
            v[oid + "Unison"] = (double) unisonVoices;
            v[oid + "UnisonDetune"] = std::clamp (unisonDetune * 45.0 + (unisonVoices > 1 ? 8.0 : 0.0), 0.0, 100.0);
            v[oid + "UnisonSpread"] = unisonSpread * 100.0;
            v[oid + "Route"] = routeForNode (node);
        }

        // 2b. InsertOscPlugin in InsertFX1..3Slot -> WaveSynth Osc 3
        int nextFreeOsc = 3;
        for (int idx = 1; idx <= 3 && nextFreeOsc <= WaveSynth::numOscillators; ++idx)
        {
            const juce::String slot = "InsertFX" + juce::String (idx) + "Slot";
            const juce::String node = "InsertFX" + juce::String (idx);
            const juce::String slotPref = u1 + "audioPluginSlots/" + slot + "/";
            if (! t.flag (slotPref + "pluginSlotActive", true)) continue;
            if (t.str (slotPref + "selectedPlugin") != "InsertOscPlugin") continue;
            if (! nodeReachesOutput (node)) continue;

            const juce::String ipref = slotPref + "audioPlugins/InsertOscPlugin/";
            const double mix = effectiveNorm (ipref + "Mix", 0.0);
            if (mix <= 0.01 && ! hasDynamicModOn (ipref + "Mix")) continue;

            const juce::String oid = "osc" + juce::String (nextFreeOsc++);
            const juce::String mode = t.str (ipref + "Mode/selectedEntryName", "Sine");
            v[oid + "On"] = 1.0;
            v[oid + "Table"] = (double) (int) WaveTables::Table::analog;
            v[oid + "Position"] = mode.containsIgnoreCase ("Pulse") ? 100.0
                                : mode.containsIgnoreCase ("Saw")   ? 66.7
                                : mode.containsIgnoreCase ("Tri")   ? 33.3 : 0.0;
            const double semisTotal = (double) t.integer (ipref + "Pitch/Pitch_1/TuningKnob/tuningState/rawValue", 0) / 1000.0 + masterPitchSemis;
            const double semisInt = std::clamp (std::round (semisTotal), -24.0, 24.0);
            v[oid + "Pitch"] = semisInt;
            v[oid + "Fine"] = std::clamp ((semisTotal - semisInt) * 100.0, -100.0, 100.0);
            v[oid + "Volume"] = std::clamp (std::sqrt (mix) * 82.0, 0.0, 100.0);
            v[oid + "Unison"] = (double) unisonVoices;
            v[oid + "UnisonDetune"] = std::clamp (unisonDetune * 45.0, 0.0, 100.0);
            v[oid + "UnisonSpread"] = unisonSpread * 100.0;
            v[oid + "Route"] = routeForNode (node);
            ++out.oscsMapped;
        }

        // 3. Auxiliary PM Oscillators 1 & 2 -> WaveSynth Osc 4 & 5 FM modulators
        // Check BOTH MainOsc1 and MainOsc2 for PM1 / PM2 routing, support Ratio tuning mode,
        // and activate even when base Level == 0 if Level is dynamically modulated!
        std::array<std::vector<int>, 2> pmDrivesMainOscs; // pmDrivesMainOscs[0] = main oscs (1..2) driven by PM1
        for (int a = 0; a < 2 && nextFreeOsc <= WaveSynth::numOscillators; ++a)
        {
            const juce::String slot = "AuxiliaryOsc" + juce::String (a + 1) + "Slot";
            const juce::String pref = u1 + "audioPluginSlots/" + slot + "/audioPlugins/PhaseModOscPlugin/";
            const juce::String pmTag = "PM" + juce::String (a + 1);
            const double pmAmt = effectiveNorm (pref + "Level", 0.0);
            const bool pmModDriven = hasDynamicModOn (pref + "Level");
            if (pmAmt <= 0.02 && ! pmModDriven)
                continue;

            std::vector<int> targets;
            for (int mo = 1; mo <= 2; ++mo)
            {
                if (v["osc" + juce::String (mo) + "On"] <= 0.5) continue;
                const juce::String mPref = u1 + "audioPluginSlots/MainOsc" + juce::String (mo) + "Slot/audioPlugins/Wavetable/";
                const auto pm1 = t.str (mPref + "PM1/selectedEntryName");
                const auto pm2 = t.str (mPref + "PM2/selectedEntryName");
                if (pm1 == pmTag || pm2 == pmTag)
                    targets.push_back (mo);
            }
            if (targets.empty())
                continue;

            const int modOscIdx = nextFreeOsc++;
            const juce::String oid = "osc" + juce::String (modOscIdx);
            v[oid + "On"] = 1.0;
            v[oid + "Table"] = (double) (int) WaveTables::Table::analog;
            v[oid + "Position"] = t.str (pref + "Mode/selectedEntryName").containsIgnoreCase ("Tri") ? 33.0 : 0.0;
            v[oid + "Volume"] = 0.0; // modulator only
            const bool ratioMode = t.str (pref + "Pitch/TuningKnob/tuningState/tuningMode").equalsIgnoreCase ("Ratio");
            const double pmSemis = ratioMode
                                 ? (double) t.integer (pref + "Pitch/TuningKnob/tuningState/rawValueRatioMode", 0) / 1000.0 * 12.0
                                 : (double) t.integer (pref + "Pitch/TuningKnob/tuningState/rawValue", 0) / 1000.0;
            v[oid + "Pitch"] = std::clamp (std::round (pmSemis + masterPitchSemis), -24.0, 24.0);

            bool anyWired = false;
            for (int mo : targets)
            {
                const juce::String mainOid = "osc" + juce::String (mo);
                if (v[mainOid + "Warp"] == 0.0)
                {
                    v[mainOid + "Warp"] = (double) (int) WaveSynth::Warp::fm;
                    v[mainOid + "FmFrom"] = (double) modOscIdx;
                    v[mainOid + "WarpAmount"] = std::clamp (pmAmt * 65.0, 0.0, 90.0);
                    pmDrivesMainOscs[(size_t) a].push_back (mo);
                    anyWired = true;
                }
            }
            if (anyWired)
                ++out.oscsMapped;
            else
                v[oid + "On"] = 0.0;
        }

        // Guarantee at least Osc 1 is on if all oscs were completely off/disconnected
        // (e.g. self-oscillating filter / feedback-only patches like Raspel Sine)
        bool selfOscFallback = false;
        if (out.oscsMapped == 0)
        {
            selfOscFallback = true;
            v["osc1On"] = 1.0;
            v["osc1Table"] = (double) (int) WaveTables::Table::analog;
            v["osc1Position"] = 0.0; // clean sine base for self-oscillating / exciter patches
            v["osc1Pitch"] = std::clamp (std::round (masterPitchSemis), -24.0, 24.0);
            v["osc1Volume"] = 80.0;
            out.oscsMapped = 1;
        }

        // 4. Noise 1 & 2 (only when slot active AND wired to output; loads user-owned local Noisetables .wav in place!)
        double noiseLvl = 0.0;
        int bestNoiseIdx = 0;
        for (int ni = 1; ni <= 2; ++ni)
        {
            const juce::String nSlot = "Noise" + juce::String (ni) + "Slot";
            const juce::String nNode = "Noise" + juce::String (ni);
            if (! t.flag (u1 + "audioPluginSlots/" + nSlot + "/pluginSlotActive", false)) continue;
            if (! nodeReachesOutput (nNode)) continue;
            const juce::String np = u1 + "audioPluginSlots/" + nSlot + "/audioPlugins/NoisePlayer/";
            const double nl = effectiveNorm (np + "Level", 0.0);
            if (nl > noiseLvl || (nl <= 0.01 && hasDynamicModOn (np + "Level") && bestNoiseIdx == 0))
            {
                noiseLvl = std::max (noiseLvl, nl);
                bestNoiseIdx = ni;
            }
        }
        if (bestNoiseIdx > 0)
        {
            const juce::String np = u1 + "audioPluginSlots/Noise" + juce::String (bestNoiseIdx) + "Slot/audioPlugins/NoisePlayer/";
            const juce::String ntUuid = t.str (np + "noisetable/noisetableId");
            const auto noiseDir = defaultLocalNoisetablesFolder();
            if (auto ns = loadLocalNoiseSample (ntUuid, noiseDir))
            {
                out.noiseSample = std::move (ns);
                const bool keyTrk = t.str (np + "TrackingMode/selectedEntryName").equalsIgnoreCase ("Key");
                const double rtio = effectiveNorm (np + "Rtio", 0.5);
                v["noiseKeyTrack"] = keyTrk ? 1.0 : 0.0;
                v["noisePitch"] = std::clamp ((rtio - 0.5) * 48.0, -36.0, 36.0);
                v["noiseLevel"] = noiseLvl > 0.01 ? std::clamp (std::sqrt (noiseLvl) * 42.0, 0.0, 80.0) : 0.0;
            }
            else
            {
                v["noiseLevel"] = noiseLvl > 0.01 ? std::clamp (std::sqrt (noiseLvl) * 32.0, 0.0, 70.0) : 0.0;
            }
        }
        else
        {
            v["noiseLevel"] = 0.0;
        }

        // 5. FilterSlot -> Filter 1 (+ Filter 2 for Comb Lowpass or SVParallel/SVSerial, plus Filter FM & Feedback!)
        bool combActive = false;
        if (filterEnabled && (anyOscFiltered || ! anyOscDirect))
        {
            const juce::String fPref = u1 + "audioPluginSlots/FilterSlot/audioPlugins/" + filterPlugin + "/";
            const juce::String subType = t.str (fPref + "Type/selectedEntryName", t.str (fPref + "Mode/selectedEntryName"));
            v["filter1Type"] = (double) mapFilterType (filterPlugin, subType);

            if (filterPlugin.containsIgnoreCase ("Comb"))
            {
                combActive = true;
                const double combSemis = (double) t.integer (fPref + "Pitch/TuningKnob/tuningState/rawValue", 0) / 1000.0 + masterPitchSemis;
                const double combHz = std::clamp (261.625565 * std::exp2 (combSemis / 12.0), 20.0, 20000.0);
                const double dec = effectiveNorm (fPref + "Decay", 0.65);
                const double lp = effectiveNorm (fPref + "Lowpass", 0.65);
                v["filter1Cutoff"] = combHz;
                v["filter1Resonance"] = std::clamp (dec * 90.0, 25.0, 94.0);
                v["filter1Drive"] = 0.0;
                v["filter1KeyTrack"] = 100.0;

                if (! anyOscDirect)
                {
                    v["filter2Type"] = (double) (int) WaveSynth::FilterType::ladder12;
                    v["filter2Cutoff"] = mxCutoffHz (lp);
                    v["filter2Resonance"] = 0.0;
                    v["filter2Drive"] = 0.0;
                    v["filter2KeyTrack"] = 30.0;
                }
            }
            else if (filterPlugin.containsIgnoreCase ("Creak"))
            {
                const double pt = effectiveNorm (fPref + "Pitch", 0.6);
                const double rs = effectiveNorm (fPref + "Res", 0.2);
                const double ktr = effectiveNorm (fPref + "KTR", 0.25);
                v["filter1Cutoff"] = mxCutoffHz (pt);
                v["filter1Resonance"] = std::clamp (rs * 82.0, 0.0, 92.0);
                v["filter1Drive"] = 0.0;
                v["filter1KeyTrack"] = std::clamp (ktr * 100.0, 0.0, 100.0);
            }
            else
            {
                const double cutNorm = t.doubles.count (fPref + "Cutoff/Knob/parameterState/normalizedValue")
                                     ? effectiveNorm (fPref + "Cutoff", 0.72)
                                     : effectiveNorm (fPref + "Freq", 0.72);
                const double resNorm = t.doubles.count (fPref + "Res/Knob/parameterState/normalizedValue")
                                     ? effectiveNorm (fPref + "Res", 0.15)
                                     : effectiveNorm (fPref + "Resonance", 0.15);
                const bool hasLoad = t.doubles.count (fPref + "Load/Knob/parameterState/normalizedValue") > 0;
                const double drvNorm = hasLoad
                                     ? effectiveNorm (fPref + "Load", 0.5)
                                     : effectiveNorm (fPref + "Drive", 0.0);
                const double ktrNorm = t.doubles.count (fPref + "KTR/Knob/parameterState/normalizedValue")
                                     ? effectiveNorm (fPref + "KTR", 0.25)
                                     : effectiveNorm (fPref + "Keytrack", 0.25);

                v["filter1Cutoff"] = selfOscFallback ? std::max (500.0, mxCutoffHz (cutNorm)) : mxCutoffHz (cutNorm);
                v["filter1Resonance"] = std::clamp (resNorm * 80.0, 0.0, 90.0);
                v["filter1Drive"] = hasLoad
                                  ? std::clamp (std::max (0.0, (drvNorm - 0.5) * 2.0) * 55.0, 0.0, 75.0)
                                  : std::clamp (drvNorm * 55.0, 0.0, 75.0);
                v["filter1KeyTrack"] = std::clamp (ktrNorm * 100.0, 0.0, 100.0);

                // Dual-filter SVParallel / SVSerial -> engage Filter 2 cleanly when no osc bypasses Filter 1
                if (! anyOscDirect && (filterPlugin.containsIgnoreCase ("SVParallel") || filterPlugin.containsIgnoreCase ("SVSerial")))
                {
                    const double bw = effectiveNorm (fPref + "Bandwidth", 0.5);
                    const double cut2Norm = std::clamp (cutNorm + (bw - 0.5) * 0.6, 0.05, 0.98);
                    v["filter2Type"] = (double) (int) (filterPlugin.containsIgnoreCase ("SVParallel") ? WaveSynth::FilterType::svfBand : WaveSynth::FilterType::svfLow);
                    v["filter2Cutoff"] = mxCutoffHz (cut2Norm);
                    v["filter2Resonance"] = std::clamp (resNorm * 65.0, 0.0, 80.0);
                    v["filter2KeyTrack"] = std::clamp (ktrNorm * 100.0, 0.0, 100.0);
                    v["filterRouting"] = filterPlugin.containsIgnoreCase ("SVParallel") ? 1.0 : 0.0;
                }

                // Audio-rate Filter FM (OscA/OscB -> FilterMod cable + FMA/FM knob)
                auto hasDirectEdge = [&] (const juce::String& sNode, const juce::String& dNode)
                {
                    if (const auto it = graph.edges.find (sNode); it != graph.edges.end())
                        return std::find (it->second.begin(), it->second.end(), dNode) != it->second.end();
                    return false;
                };
                const bool oscAToFm = hasDirectEdge ("OscA", "FilterMod");
                const bool oscBToFm = hasDirectEdge ("OscB", "FilterMod");
                if (oscAToFm || oscBToFm)
                {
                    const double fmKnob = t.doubles.count (fPref + "FMA/Knob/parameterState/normalizedValue")
                                        ? effectiveNorm (fPref + "FMA", 0.0)
                                        : effectiveNorm (fPref + "FM", 0.0);
                    // BlueMonark FMA is centered at 0.5 or 0..1; only apply audible FM when actively set
                    const bool hasFma = t.doubles.count (fPref + "FMA/Knob/parameterState/normalizedValue") > 0;
                    const double fmDepth = hasFma ? std::max (0.0, (fmKnob - 0.5) * 2.0) : fmKnob;
                    if (fmDepth > 0.04)
                    {
                        v["filter1FmAmount"] = std::clamp (fmDepth * 20.0, 0.0, 50.0);
                        v["filter1FmSource"] = oscBToFm && ! oscAToFm ? 1.0 : 0.0;
                    }
                }

                // Post-filter feedback loop (Filter -> FbkIn & FbkOut -> Filter + FeedbackAmplifierPlugin/Level)
                if (hasDirectEdge ("Filter", "FbkIn") && hasDirectEdge ("FbkOut", "Filter"))
                {
                    const double fbk = effectiveNorm (u1 + "audioPluginSlots/FeedbackAmplifierSlot/audioPlugins/FeedbackAmplifierPlugin/Level", 0.0);
                    if (fbk > 0.02)
                        v["filterFeedback"] = std::clamp (fbk * 75.0, 0.0, 90.0);
                }
            }

            if (anyOscDirect)
                v["filterRouting"] = 1.0; // Parallel with Filter 2 = off -> oscNRoute=100 bypasses Filter 1!
        }
        else
        {
            v["filter1Type"] = (double) (int) WaveSynth::FilterType::off;
        }

        // 6. Envelopes & LFOs (calibrated times + effective modulator output levels!)
        std::map<juce::String, int> modSlotToSource;
        std::map<juce::String, double> modSlotLevel;

        double ampEnvLevel = 1.0;
        {
            const juce::String aPref = u1 + "modulationPluginSlots/Mod1AmpEnvSlot/modulationPlugins/AmpEnvelope/";
            const double att = effectiveNorm (aPref + "Attack", 0.0);
            const double dec = effectiveNorm (aPref + "Decay", 0.35);
            const double h1  = effectiveNorm (aPref + "Hold1", 0.0);
            const double sus = effectiveNorm (aPref + "Sustain", 0.75);
            const double rel = effectiveNorm (aPref + "Release", 0.25);
            const double vel = effectiveNorm (aPref + "Velocity", 0.5);
            const double dShape = effectiveNorm (aPref + "DecayShape", 0.5);
            ampEnvLevel = effectiveNorm (aPref + "Level", 1.0);

            // If Sustain is modulated upward by another envelope (e.g. Acid Lazers), avoid dying instantly
            double effSus = sus;
            if (effSus < 0.02 && hasDynamicModOn (aPref + "Sustain"))
                effSus = 0.25;

            v["env1Attack"]  = std::max (1.0, mxAttackMs (att));
            v["env1Decay"]   = std::clamp (mxDecayMs (dec) + h1 * 1200.0, 10.0, 10000.0);
            v["env1Sustain"] = effSus * 100.0;
            v["env1Release"] = std::max (10.0, mxDecayMs (rel));
            if (t.str (aPref + "Mode/selectedEntryName").equalsIgnoreCase ("OneShot"))
                v["env1Release"] = std::max (v["env1Release"], v["env1Decay"]);
            v["env1Curve"]   = std::clamp ((0.5 - dShape) * 120.0 + 75.0, -40.0, 95.0);
            v["ampVelocity"] = vel * 100.0;
            modSlotToSource["Mod1AmpEnvSlot"] = WaveSynth::env1;
            modSlotLevel["Mod1AmpEnvSlot"] = ampEnvLevel;
        }

        int nextEnv = 2; // env2..env4
        int nextLfo = 1; // lfo1..lfo4

        // First collect which Mod2..9 slots are actually referenced by active modulation links
        auto slotIsUsed = [&] (const juce::String& slotToken)
        {
            for (const auto& link : allActiveMods)
                if (link.srcPath.contains (slotToken))
                    return true;
            return false;
        };

        for (int m = 2; m <= 9; ++m)
        {
            const juce::String slotName = "Mod" + juce::String (m) + "Slot";
            if (! slotIsUsed (slotName)) continue;

            const juce::String plug = t.str (u1 + "modulationPluginSlots/" + slotName + "/selectedPlugin");
            if (plug.isEmpty()) continue;

            const juce::String mPref = u1 + "modulationPluginSlots/" + slotName + "/modulationPlugins/" + plug + "/";
            const double mLvl = plug.containsIgnoreCase ("Exciter")
                              ? effectiveNorm (mPref + "Peak", 1.0)
                              : effectiveNorm (mPref + "Level", 1.0);
            if (mLvl < 0.01) continue;

            if (plug.containsIgnoreCase ("Exciter") && nextEnv <= WaveSynth::numEnvelopes)
            {
                const juce::String eid = "env" + juce::String (nextEnv);
                const double hold = effectiveNorm (mPref + "Hold", 0.2);
                const double ratio = effectiveNorm (mPref + "Ratio", 0.5);
                v[eid + "Attack"]  = std::clamp (mxAttackMs (hold * ratio * 0.35), 1.0, 1200.0);
                v[eid + "Decay"]   = std::clamp (mxModDecayMs (0.20 + hold * 0.45), 40.0, 6000.0);
                v[eid + "Sustain"] = std::clamp ((hold - 0.30) * 95.0, 0.0, 78.0);
                v[eid + "Release"] = std::clamp (mxModDecayMs (0.20 + hold * 0.35), 40.0, 5000.0);
                v[eid + "Curve"]   = 65.0;
                modSlotToSource[slotName] = WaveSynth::env1 + (nextEnv - 1);
                modSlotLevel[slotName] = mLvl;
                ++nextEnv;
            }
            else if (plug.containsIgnoreCase ("Envelope") && nextEnv <= WaveSynth::numEnvelopes)
            {
                const juce::String eid = "env" + juce::String (nextEnv);
                const double att = effectiveNorm (mPref + "Attack", 0.0);
                const double dec = effectiveNorm (mPref + "Decay", 0.35);
                const double h1  = effectiveNorm (mPref + "Hold1", 0.0);
                const double sus = effectiveNorm (mPref + "Sustain", 0.0);
                const double rel = effectiveNorm (mPref + "Release", 0.25);
                const double dShape = effectiveNorm (mPref + "DecayShape", 0.5);
                v[eid + "Attack"]  = mxAttackMs (att);
                v[eid + "Decay"]   = std::clamp (mxModDecayMs (dec) + h1 * 1500.0, 10.0, 10000.0);
                v[eid + "Sustain"] = sus * 100.0;
                v[eid + "Release"] = std::max (10.0, mxModDecayMs (rel));
                v[eid + "Curve"]   = std::clamp ((0.5 - dShape) * 120.0 + 75.0, -40.0, 95.0);
                modSlotToSource[slotName] = WaveSynth::env1 + (nextEnv - 1);
                modSlotLevel[slotName] = mLvl;
                ++nextEnv;
            }
            else if (plug.containsIgnoreCase ("LFO") && nextLfo <= WaveSynth::numLfos)
            {
                const juce::String lid = "lfo" + juce::String (nextLfo);
                const double rateNorm = t.doubles.count (mPref + "Rate/Rate_1/Knob/parameterState/normalizedValue")
                                      ? effectiveNorm (mPref + "Rate/Rate_1", 0.35)
                                      : effectiveNorm (mPref + "Rate", 0.35);
                v[lid + "Rate"] = std::clamp (0.04 * std::pow (400.0, rateNorm), 0.04, 20.0);

                // Map real Massive X LFO Shape, LoopMode (Free / Retrigger / One Shot) and Sync
                if (plug.containsIgnoreCase ("Random"))
                {
                    v[lid + "Shape"] = 5.0; // S&H
                }
                else
                {
                    const double shp = effectiveNorm (mPref + "Shape", 0.5);
                    v[lid + "Shape"] = shp < 0.18 ? 3.0   // Saw Down
                                     : shp < 0.38 ? 1.0   // Triangle
                                     : shp < 0.65 ? 0.0   // Sine
                                     : shp < 0.85 ? 2.0   // Saw Up
                                                  : 4.0;  // Square
                }
                const auto loopMode = t.str (mPref + "LoopMode/selectedEntryName");
                v[lid + "Mode"] = loopMode.containsIgnoreCase ("One") ? 2.0
                                : loopMode.containsIgnoreCase ("RST") ? 1.0 : 0.0;
                const bool synced = t.str (mPref + "RateMode/selectedEntryName").equalsIgnoreCase ("Sync");
                v[lid + "Sync"] = synced ? 1.0 : 0.0;
                if (synced)
                {
                    const double tSel = effectiveNorm (mPref + "TempoSelector/TempoSelector_1", 0.5);
                    v[lid + "Division"] = (double) std::clamp ((int) std::lround (3.0 + tSel * 10.0), 2, 13);
                }

                modSlotToSource[slotName] = WaveSynth::lfoSource (nextLfo - 1);
                modSlotLevel[slotName] = mLvl;
                ++nextLfo;
            }
        }

        // 7. Performers -> WaveSynth 16-node MSEG Curve LFOs (interpolated by real X-time coordinate!)
        const int curveShapeIdx = WaveSynth::lfoShapeNames().indexOf ("Curve");
        for (int p = 0; p < 3 && nextLfo <= WaveSynth::numLfos; ++p)
        {
            const juce::String pSlot = "Performer" + juce::String (p + 1) + "Slot";
            if (! slotIsUsed (pSlot)) continue;

            const double pLvl = effectiveNorm (u1 + "Performers/" + pSlot + "/PerformerPlugin/Level", 1.0);
            if (pLvl < 0.02) continue;

            const juce::String ptsKey = u1 + "Performers/performers/performer " + juce::String (p) + "/page 0/points";
            const auto it = t.intVecs.find (ptsKey);
            if (it == t.intVecs.end() || it->second.size() < 4) continue;

            const auto& pts = it->second;
            const size_t numPts = pts.size() / 2;
            if (numPts < 2) continue;

            const juce::String lid = "lfo" + juce::String (nextLfo);
            if (curveShapeIdx >= 0)
                v[lid + "Shape"] = (double) curveShapeIdx;
            v[lid + "Sync"] = 1.0;
            const double pRate = effectiveNorm (u1 + "Performers/" + pSlot + "/PerformerPlugin/Rate", 0.5);
            v[lid + "Division"] = pRate < 0.30 ? 2.0 : (pRate < 0.65 ? 3.0 : (pRate < 0.85 ? 4.0 : 7.0));

            // Interpolate Y by actual X-time coordinate across [xMin .. xMax]
            const double xMin = (double) pts[0];
            const double xMax = std::max (xMin + 1.0, (double) pts[(numPts - 1) * 2]);
            for (int step = 0; step < WaveSynth::numSteps; ++step)
            {
                const double targetX = xMin + (xMax - xMin) * ((double) step / (double) (WaveSynth::numSteps - 1));
                size_t seg = 0;
                while (seg + 1 < numPts && (double) pts[(seg + 1) * 2] < targetX)
                    ++seg;
                double yRaw = (double) pts[seg * 2 + 1];
                if (seg + 1 < numPts)
                {
                    const double xa = (double) pts[seg * 2], xb = (double) pts[(seg + 1) * 2];
                    const double ya = (double) pts[seg * 2 + 1], yb = (double) pts[(seg + 1) * 2 + 1];
                    const double f = xb > xa ? std::clamp ((targetX - xa) / (xb - xa), 0.0, 1.0) : 0.0;
                    yRaw = ya + f * (yb - ya);
                }
                const double yNorm = std::clamp (yRaw / 536870912.0, 0.0, 1.0);
                v[lid + "Step" + juce::String (step + 1)] = yNorm * 100.0;
            }

            modSlotToSource[pSlot] = WaveSynth::lfoSource (nextLfo - 1);
            modSlotLevel[pSlot] = pLvl;
            ++nextLfo;
        }

        // 8. Macros 1..4 names
        for (int m = 0; m < WaveSynth::numMacros; ++m)
        {
            const auto mName = t.str ("root/engine/global/macros/macro" + juce::String (m + 1) + "/macroName/value").trim();
            if (mName.isNotEmpty() && mName != "Macro " + juce::String (m + 1))
            {
                out.macroNames[(size_t) m] = mName;
                ++out.macrosMapped;
            }
        }

        // 9. Modulation Matrix -> WaveSynth 24 slots
        int modSlot = 1;
        auto addMod = [&] (int source, const juce::String& destId, double amountPct)
        {
            if (modSlot > WaveSynth::numSlots || source == WaveSynth::none || destId.isEmpty() || std::abs (amountPct) < 1.0)
                return;
            const int dIdx = destinationIndexFor (destId);
            if (dIdx <= 0) return;

            const juce::String ms = "mod" + juce::String (modSlot);
            v[ms + "Source"] = (double) source;
            v[ms + "Destination"] = (double) dIdx;
            v[ms + "Amount"] = std::clamp (amountPct, -100.0, 100.0);
            ++modSlot;
            ++out.modsMapped;
        };

        auto resolveSource = [&] (const juce::String& srcPath, double& outScale) -> int
        {
            outScale = 1.0;
            if (srcPath.isEmpty()) return WaveSynth::none;
            if (srcPath.contains ("macroMW")) return WaveSynth::modWheel;
            if (srcPath.contains ("macroAT")) return WaveSynth::aftertouch;
            if (srcPath.contains ("/macros/macro1") && srcPath.endsWith ("macro1")) return WaveSynth::macro1;
            if (srcPath.contains ("/macros/macro2") && srcPath.endsWith ("macro2")) return WaveSynth::macro2;
            if (srcPath.contains ("/macros/macro3") && srcPath.endsWith ("macro3")) return WaveSynth::macro3;
            if (srcPath.contains ("/macros/macro4") && srcPath.endsWith ("macro4")) return WaveSynth::macro4;
            if (srcPath.contains ("Velocity")) return WaveSynth::velocity;
            if (srcPath.contains ("Keytracker") || srcPath.contains ("Keytrack")) return WaveSynth::key;
            if (srcPath.contains ("VoiceDeviation")) return WaveSynth::random;

            for (const auto& [slotKey, wsSrc] : modSlotToSource)
            {
                if (srcPath.contains (slotKey))
                {
                    if (const auto lv = modSlotLevel.find (slotKey); lv != modSlotLevel.end())
                        outScale = lv->second;
                    return wsSrc;
                }
            }
            return WaveSynth::none;
        };

        for (const auto& link : allActiveMods)
        {
            double srcScale = 1.0;
            const int src = resolveSource (link.srcPath, srcScale);
            if (src == WaveSynth::none || srcScale < 0.01) continue;

            // Pitch modulation uses milli-semitone integer rawValue (WaveSynth pitch range = 48 st)
            if (link.hasRawPitchAmt && link.rawPitchAmt != 0 && link.targetBase.contains ("/Pitch/"))
            {
                const double pct = ((double) link.rawPitchAmt / 1000.0) / 48.0 * 100.0 * srcScale;
                if (link.targetBase.contains ("NotePitchPlugin/Pitch/"))
                {
                    for (int o = 1; o <= 3; ++o)
                        if (v["osc" + juce::String (o) + "On"] > 0.5)
                            addMod (src, "osc" + juce::String (o) + "Pitch", pct);
                }
                else if (link.targetBase.contains ("MainOsc1Slot/"))
                    addMod (src, "osc1Pitch", pct);
                else if (link.targetBase.contains ("MainOsc2Slot/"))
                    addMod (src, "osc2Pitch", pct);
                continue;
            }

            if (! link.hasNormAmt) continue;

            // Route AuxiliaryOsc1/2 Level modulations to the main oscillators they FM-modulate!
            if ((link.targetBase.contains ("AuxiliaryOsc1Slot/") || link.targetBase.contains ("AuxiliaryOsc2Slot/"))
                && link.targetBase.contains ("/Level/"))
            {
                const int pmIdx = link.targetBase.contains ("AuxiliaryOsc2Slot/") ? 1 : 0;
                const double pct = (link.normAmt - 0.5) * 130.0 * srcScale;
                for (int mo : pmDrivesMainOscs[(size_t) pmIdx])
                    addMod (src, "osc" + juce::String (mo) + "WarpAmount", pct);
                continue;
            }

            const auto destId = mapTargetPathToDestId (link.targetBase + "/");
            if (destId.isEmpty()) continue;

            double pct = (link.normAmt - 0.5) * 200.0 * srcScale;
            if (destId == "filter1Cutoff")
                pct *= 1.129; // Massive X cutoff spans 11.255 oct vs WaveSynth 9.966 oct
            else if (destId == "ampLevel")
                pct *= 0.22;  // WaveSynth ampLevel spans 46 dB vs Massive X 0..1 linear mixdown gain
            addMod (src, destId, pct);
        }

        // Also wire explicit 1-to-1 macro assignments (macro1..4) so Torqwave's 4 Macro knobs work live
        // (WaveSynth macros default to 0, so this adds interactive control without shifting the saved tone)
        for (int m = 0; m < WaveSynth::numMacros; ++m)
        {
            const auto path = t.str ("root/engine/global/macros/macro" + juce::String (m + 1) + "/macroAssignment/oneToOneMappingPath");
            if (path.isNotEmpty())
            {
                const auto destId = mapTargetPathToDestId (path + "/");
                if (destId.isNotEmpty())
                    addMod (WaveSynth::macro1 + m, destId, 50.0);
            }
        }

        // Safety guard: if no oscillator has audible base volume AND no mapped mod slot drives osc volume,
        // avoid rendering pure silence on exotic self-oscillating filter / feedback-only patches.
        {
            bool anyAudible = false;
            for (int o = 1; o <= 3; ++o)
                if (v["osc" + juce::String (o) + "On"] > 0.5 && v["osc" + juce::String (o) + "Volume"] > 2.0)
                    anyAudible = true;
            if (! anyAudible)
            {
                const int dVol1 = destinationIndexFor ("osc1Volume");
                const int dVol2 = destinationIndexFor ("osc2Volume");
                bool volModded = false;
                for (int s = 1; s < modSlot; ++s)
                {
                    const int dst = (int) std::lround (v["mod" + juce::String (s) + "Destination"]);
                    if ((dst == dVol1 || dst == dVol2) && v["mod" + juce::String (s) + "Amount"] > 5.0)
                        volModded = true;
                }
                if (! volModded)
                {
                    v["osc1On"] = 1.0;
                    v["osc1Volume"] = 75.0;
                    if (v.count ("filter1Cutoff") && v["filter1Cutoff"] < 350.0)
                        v["filter1Cutoff"] = 500.0;
                }
            }
        }

        // 10. Insert FX & Unit FX -> WaveSynth built-in Drive / Chorus / Phaser / Delay / Reverb / EQ / OTT / FreqShift
        double vcaGainScale = 1.0;
        for (const auto& slot : { "InsertFX1Slot", "InsertFX2Slot", "InsertFX3Slot", "UnitFX1Slot", "UnitFX2Slot", "UnitFX3Slot" })
        {
            const juce::String slotStr (slot);
            const juce::String node = slotStr.dropLastCharacters (4); // drop "Slot"
            const juce::String slotPref = u1 + "audioPluginSlots/" + slotStr + "/";
            if (! t.flag (slotPref + "pluginSlotActive", true)) continue;
            if (slotStr.startsWith ("InsertFX") && ! nodeReachesOutput (node)) continue;

            const juce::String plug = t.str (slotPref + "selectedPlugin");
            if (plug.isEmpty() || plug.containsIgnoreCase ("Bypass") || plug == "InsertOscPlugin")
                continue;

            const juce::String fxPref = slotPref + "audioPlugins/" + plug + "/";

            if (plug == "CorrectionFilterAndVca")
            {
                // Apply static VCA output trim only (utility filter bands use custom non-standard curves
                // and frequently sit in feedback/parallel paths where a series Filter 2 chokes the signal)
                const double kn3 = effectiveNorm (fxPref + "kn3", 1.0);
                if (kn3 < 0.90 && ! hasDynamicModOn (fxPref + "kn3"))
                    vcaGainScale *= std::max (0.20, kn3);
                continue;
            }

            if (plug == "StandardEQ" && v["fxEqOn"] == 0.0)
            {
                const double bass = (effectiveNorm (fxPref + "BassLev", 0.5) - 0.5) * 24.0;
                const double peak = (effectiveNorm (fxPref + "PeakLev", 0.5) - 0.5) * 24.0;
                const double hi   = (effectiveNorm (fxPref + "HiLev", 0.5) - 0.5) * 24.0;
                if (std::abs (bass) > 0.3 || std::abs (peak) > 0.3 || std::abs (hi) > 0.3)
                {
                    v["fxEqOn"] = 1.0;
                    v["fxEqLowGain"]  = std::clamp (bass, -15.0, 15.0);
                    v["fxEqMidFreq"]  = std::clamp (100.0 * std::pow (80.0, effectiveNorm (fxPref + "PeakF", 0.5)), 100.0, 8000.0);
                    v["fxEqMidGain"]  = std::clamp (peak, -15.0, 15.0);
                    v["fxEqMidQ"]     = std::clamp (0.4 * std::pow (12.0, effectiveNorm (fxPref + "PeakQ", 0.3)), 0.3, 8.0);
                    v["fxEqHighFreq"] = std::clamp (2000.0 * std::pow (8.0, effectiveNorm (fxPref + "HiF", 0.5)), 2000.0, 16000.0);
                    v["fxEqHighGain"] = std::clamp (hi, -15.0, 15.0);
                    ++out.fxMapped;
                }
                continue;
            }

            if (plug == "BassEnhancer" && v["fxEqOn"] == 0.0)
            {
                const double bDw = effectiveNorm (fxPref + "DW", 0.0);
                const double bIn = effectiveNorm (fxPref + "Input", 0.5);
                if (bDw > 0.05)
                {
                    v["fxEqOn"] = 1.0;
                    v["fxEqLowGain"] = std::clamp (bDw * std::max (0.4, bIn) * 8.0, 1.5, 8.0);
                    ++out.fxMapped;
                }
                continue;
            }

            if (plug.containsIgnoreCase ("OTT") && v["fxCompOn"] == 0.0)
            {
                const double amt = t.doubles.count (fxPref + "Amount/Knob/parameterState/normalizedValue")
                                 ? effectiveNorm (fxPref + "Amount", 0.35)
                                 : effectiveNorm (fxPref + "DW", 0.35);
                if (amt > 0.02)
                {
                    v["fxCompOn"] = 1.0;
                    v["fxCompAmount"] = std::clamp (amt * 85.0, 5.0, 90.0);
                    v["fxCompGain"] = 0.0;
                    ++out.fxMapped;
                }
                continue;
            }

            const double dw = t.doubles.count (fxPref + "DW/Knob/parameterState/normalizedValue")
                            ? effectiveNorm (fxPref + "DW", 0.0)
                            : effectiveNorm (fxPref + "Mix", 0.0);
            if (dw <= 0.02) continue;

            if (plug == "Anima")
            {
                const double smear = effectiveNorm (fxPref + "Smear", 0.5);
                const double fb    = effectiveNorm (fxPref + "FB", 0.3);
                if (v["fxChorusOn"] == 0.0)
                {
                    v["fxChorusOn"] = 1.0;
                    v["fxChorusMix"] = std::clamp (dw * 55.0, 8.0, 65.0);
                    v["fxChorusDepth"] = std::clamp (30.0 + smear * 45.0, 20.0, 80.0);
                    ++out.fxMapped;
                }
                if (v["fxReverbOn"] == 0.0 && fb > 0.25)
                {
                    v["fxReverbOn"] = 1.0;
                    v["fxReverbMix"] = std::clamp (dw * 40.0, 6.0, 50.0);
                    v["fxReverbSize"] = std::clamp (45.0 + smear * 45.0, 30.0, 95.0);
                    v["fxReverbDecay"] = std::clamp (1.2 + fb * 3.0, 0.8, 5.5);
                    ++out.fxMapped;
                }
            }
            else if (plug == "InsertSnHPlugin" && v["fxDriveOn"] == 0.0)
            {
                const double pt = (double) t.integer (fxPref + "Pitch/TuningKnob/tuningState/rawValue", 0) / 1000.0;
                const double ptNorm = std::clamp ((pt + 24.0) / 96.0, 0.0, 1.0);
                v["fxDriveOn"] = 1.0;
                v["fxDriveType"] = 5.0; // Crush
                v["fxDriveAmount"] = std::clamp ((1.0 - ptNorm) * 30.0 + 8.0, 8.0, 42.0);
                v["fxDriveMix"] = std::clamp (dw * 40.0, 8.0, 45.0);
                ++out.fxMapped;
            }
            else if (plug.containsIgnoreCase ("FreqShifter") && v["fxFreqShiftOn"] == 0.0)
            {
                const double sh = (effectiveNorm (fxPref + "Shift", 0.5) - 0.5) * 400.0;
                if (std::abs (sh) > 0.5)
                {
                    v["fxFreqShiftOn"] = 1.0;
                    v["fxFreqShiftHz"] = std::clamp (sh, -500.0, 500.0);
                    v["fxFreqShiftMix"] = std::clamp (dw * 100.0, 5.0, 100.0);
                    ++out.fxMapped;
                }
            }
            else if ((plug.containsIgnoreCase ("Dist") || plug.containsIgnoreCase ("Folder") || plug.containsIgnoreCase ("BitCrusher") || plug.containsIgnoreCase ("NonLinear")) && v["fxDriveOn"] == 0.0)
            {
                const double drv = t.doubles.count (fxPref + "Drive/Drive/Knob/parameterState/normalizedValue")
                                 ? effectiveNorm (fxPref + "Drive/Drive", 0.4)
                                 : effectiveNorm (fxPref + "Drive", 0.4);
                if (drv > 0.02)
                {
                    v["fxDriveOn"] = 1.0;
                    v["fxDriveType"] = plug.containsIgnoreCase ("BitCrusher") ? 5.0 : (plug.containsIgnoreCase ("Folder") ? 4.0 : 0.0);
                    v["fxDriveAmount"] = std::clamp (drv * 75.0, 5.0, 95.0);
                    v["fxDriveMix"] = std::clamp (dw * 100.0, 10.0, 100.0);
                    ++out.fxMapped;
                }
            }
            else if ((plug.containsIgnoreCase ("Chorus") || plug.containsIgnoreCase ("Dimension") || plug.containsIgnoreCase ("Flanger") || plug.containsIgnoreCase ("Expander")) && v["fxChorusOn"] == 0.0)
            {
                v["fxChorusOn"] = 1.0;
                v["fxChorusMix"] = std::clamp (dw * 85.0, 5.0, 90.0);
                v["fxChorusDepth"] = std::clamp (effectiveNorm (fxPref + "Depth", 0.45) * 80.0, 10.0, 90.0);
                ++out.fxMapped;
            }
            else if (plug.containsIgnoreCase ("Phaser") && v["fxPhaserOn"] == 0.0)
            {
                v["fxPhaserOn"] = 1.0;
                v["fxPhaserMix"] = std::clamp (dw * 90.0, 5.0, 95.0);
                v["fxPhaserFeedback"] = std::clamp (effectiveNorm (fxPref + "Feed", 0.45) * 85.0, 0.0, 90.0);
                ++out.fxMapped;
            }
            else if (plug.containsIgnoreCase ("Delay") && v["fxDelayOn"] == 0.0)
            {
                const double fb = t.doubles.count (fxPref + "FB/Knob/parameterState/normalizedValue")
                                ? effectiveNorm (fxPref + "FB", 0.3)
                                : effectiveNorm (fxPref + "Feed", 0.3);
                v["fxDelayOn"] = 1.0;
                v["fxDelayMix"] = std::clamp (dw * 75.0, 5.0, 75.0);
                v["fxDelayFeedback"] = std::clamp (fb * 80.0, 0.0, 82.0);
                ++out.fxMapped;
            }
            else if (plug.containsIgnoreCase ("Reverb") && v["fxReverbOn"] == 0.0)
            {
                v["fxReverbOn"] = 1.0;
                v["fxReverbMix"] = std::clamp (dw * 80.0, 5.0, 85.0);
                v["fxReverbSize"] = std::clamp (effectiveNorm (fxPref + "Size", 0.5) * 100.0, 10.0, 100.0);
                v["fxReverbDecay"] = std::clamp (0.4 + effectiveNorm (fxPref + "Feed", 0.4) * 5.0, 0.2, 12.0);
                ++out.fxMapped;
            }
        }

        // Apply gentle high-shelf harmonic damping when Standard-mode oscillators have Alg1_1 < 0.78
        if (stdAlg1WeightTotal > 0.0)
        {
            const double avgStdAlg1 = stdAlg1WeightedSum / stdAlg1WeightTotal;
            if (avgStdAlg1 < 0.78)
            {
                const double dampDb = std::clamp ((avgStdAlg1 - 0.80) * 12.0, -8.5, 0.0);
                if (v["fxEqOn"] == 0.0)
                {
                    v["fxEqOn"] = 1.0;
                    v["fxEqHighFreq"] = 2400.0;
                    v["fxEqHighGain"] = dampDb;
                }
                else
                {
                    v["fxEqHighGain"] = std::clamp (v["fxEqHighGain"] + dampDb * 0.65, -15.0, 15.0);
                }
            }
        }

        // 11. Calibrated master gain staging from Massive X output/Level, PolyphonicMixdown/Level, AmpEnvelope/Level
        int audibleOscs = 0;
        for (int o = 1; o <= 3; ++o)
            if (v["osc" + juce::String (o) + "On"] > 0.5 && v["osc" + juce::String (o) + "Volume"] > 5.0)
                ++audibleOscs;
        const double outLvl = effectiveNorm ("root/engine/global/output/Level", 0.5);
        const double mixLvl = effectiveNorm (u1 + "audioPluginSlots/PolyphonicMixdownSlot/audioPlugins/PolyphonicMixdown/Level", 0.85);
        const double gainScale = std::clamp (std::pow (std::max (0.05, outLvl * 2.0), 0.65) * mixLvl * std::max (0.15, ampEnvLevel) * vcaGainScale, 0.10, 2.0);
        double gainDb = juce::Decibels::gainToDecibels (gainScale, -24.0) - 4.5;
        if (audibleOscs > 1)
            gainDb -= 3.0 * std::log2 ((double) audibleOscs);
        if (v["fxDriveOn"] > 0.5)
            gainDb -= 3.5;
        if (v["fxReverbOn"] > 0.5 && v["fxReverbMix"] > 45.0)
            gainDb -= (v["fxReverbMix"] - 45.0) * 0.22;
        if (combActive)
            gainDb -= 1.0;
        v["ampLevel"] = std::clamp (gainDb, -24.0, 2.0);
    }
}

//==============================================================================
juce::File defaultLocalWavetablesFolder()
{
   #if JUCE_MAC
    const juce::File dir ("/Library/Application Support/Native Instruments/Massive X/Wavetables");
   #elif JUCE_WINDOWS
    const juce::File dir = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory)
                               .getParentDirectory().getChildFile ("Program Files/Common Files/Native Instruments/Massive X/Wavetables");
   #else
    const juce::File dir;
   #endif
    return dir.isDirectory() ? dir : juce::File();
}

juce::File defaultLocalNoisetablesFolder()
{
   #if JUCE_MAC
    const juce::File dir ("/Library/Application Support/Native Instruments/Massive X/Noisetables");
   #elif JUCE_WINDOWS
    const juce::File dir = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory)
                               .getParentDirectory().getChildFile ("Program Files/Common Files/Native Instruments/Massive X/Noisetables");
   #else
    const juce::File dir;
   #endif
    return dir.isDirectory() ? dir : juce::File();
}

juce::Array<juce::File> defaultLocalPresetFolders()
{
    juce::Array<juce::File> folders;
    auto addIfDir = [&] (const juce::File& d)
    {
        if (d.isDirectory() && ! folders.contains (d))
            folders.add (d);
    };

   #if JUCE_MAC
    // Auto-discover Massive X Factory Library & all installed Massive X Expansions under /Users/Shared
    const juce::File sharedDir ("/Users/Shared");
    if (sharedDir.isDirectory())
    {
        for (const auto& child : sharedDir.findChildFiles (juce::File::findDirectories, false, "*Massive X*"))
        {
            const auto p = child.getChildFile ("Presets");
            addIfDir (p.isDirectory() ? p : child);
        }
    }
    addIfDir (juce::File ("/Library/Application Support/Native Instruments/Massive X/Presets"));
    addIfDir (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                  .getChildFile ("Native Instruments/User Content/Massive X"));
   #elif JUCE_WINDOWS
    const juce::File pubDocs ("C:/Users/Public/Documents");
    if (pubDocs.isDirectory())
    {
        for (const auto& child : pubDocs.findChildFiles (juce::File::findDirectories, false, "*Massive X*"))
        {
            const auto p = child.getChildFile ("Presets");
            addIfDir (p.isDirectory() ? p : child);
        }
    }
    addIfDir (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                  .getChildFile ("Native Instruments/User Content/Massive X"));
   #endif
    return folders;
}

bool scanPresetHeader (const juce::File& file, IndexedPreset& out)
{
    if (! file.existsAsFile() || file.getSize() < 48)
        return false;

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return false;

    uint8 buf[8192];
    const int n = in.read (buf, (int) sizeof (buf));
    if (n < 24 || std::memcmp (buf, "RIFF", 4) != 0 || std::memcmp (buf + 8, "NIKS", 4) != 0)
        return false;

    const uint8* nisiPtr = nullptr; size_t nisiLen = 0;
    const uint8* plidPtr = nullptr; size_t plidLen = 0;

    size_t pos = 12;
    while (pos + 8 <= (size_t) n)
    {
        const uint32 sz = (uint32) buf[pos + 4] | ((uint32) buf[pos + 5] << 8)
                        | ((uint32) buf[pos + 6] << 16) | ((uint32) buf[pos + 7] << 24);
        if (pos + 8 + sz > (size_t) n)
            break;
        if (std::memcmp (buf + pos, "NISI", 4) == 0)      { nisiPtr = buf + pos + 8; nisiLen = sz; }
        else if (std::memcmp (buf + pos, "PLID", 4) == 0) { plidPtr = buf + pos + 8; plidLen = sz; }
        pos += 8 + (size_t) sz + (sz & 1u);
    }

    if (plidPtr == nullptr || ! parsePlidIsMassiveX (plidPtr, plidLen))
        return false;

    PresetInfo info;
    if (nisiPtr != nullptr)
        parseNisi (nisiPtr, nisiLen, info);

    out.name = info.name.isNotEmpty() ? info.name : file.getFileNameWithoutExtension();
    out.bank = info.bank;
    if (out.bank.isEmpty())
    {
        auto parent = file.getParentDirectory();
        if (parent.getFileName().equalsIgnoreCase ("Presets") && parent.getParentDirectory().exists())
            parent = parent.getParentDirectory();
        out.bank = parent.getFileName().isNotEmpty() ? parent.getFileName() : "Massive X";
    }
    out.category = info.category.isNotEmpty() ? info.category
                 : (info.types.size() > 0 ? info.types[0] : juce::String ("Uncategorized"));
    out.author = info.author;
    out.path = file.getFullPathName();
    return true;
}

std::vector<IndexedPreset> scanPresetFolders (const juce::Array<juce::File>& folders)
{
    std::vector<IndexedPreset> results;
    std::map<juce::String, bool> seenPaths;

    for (const auto& folder : folders)
    {
        if (! folder.isDirectory())
            continue;

        const auto files = folder.findChildFiles (juce::File::findFiles, true, "*.nksf");
        for (const auto& f : files)
        {
            const auto key = f.getFullPathName();
            if (seenPaths.count (key))
                continue;
            seenPaths[key] = true;

            IndexedPreset item;
            if (scanPresetHeader (f, item))
                results.push_back (std::move (item));
        }
    }

    std::sort (results.begin(), results.end(), [] (const IndexedPreset& a, const IndexedPreset& b)
    {
        if (const int c = a.bank.compareNatural (b.bank); c != 0)         return c < 0;
        if (const int c = a.category.compareNatural (b.category); c != 0) return c < 0;
        return a.name.compareNatural (b.name) < 0;
    });
    return results;
}

juce::File importedIndexFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Torqwave")
               .getChildFile ("MassiveXImported.json");
}

std::vector<IndexedPreset> loadIndexFile (const juce::File& indexFile)
{
    std::vector<IndexedPreset> results;
    if (! indexFile.existsAsFile())
        return results;

    const auto parsed = juce::JSON::parse (indexFile);
    if (auto* arr = parsed.getArray())
    {
        results.reserve ((size_t) arr->size());
        for (const auto& entry : *arr)
        {
            if (auto* obj = entry.getDynamicObject())
            {
                IndexedPreset item;
                item.name     = obj->getProperty ("n").toString();
                item.bank     = obj->getProperty ("b").toString();
                item.category = obj->getProperty ("c").toString();
                item.author   = obj->getProperty ("a").toString();
                item.path     = obj->getProperty ("p").toString();
                if (item.name.isNotEmpty() && item.path.isNotEmpty())
                    results.push_back (std::move (item));
            }
        }
    }
    return results;
}

bool saveIndexFile (const juce::File& indexFile, const std::vector<IndexedPreset>& presets)
{
    indexFile.getParentDirectory().createDirectory();
    juce::Array<juce::var> arr;
    arr.ensureStorageAllocated ((int) presets.size());
    for (const auto& p : presets)
    {
        auto obj = new juce::DynamicObject();
        obj->setProperty ("n", p.name);
        obj->setProperty ("b", p.bank);
        obj->setProperty ("c", p.category);
        obj->setProperty ("a", p.author);
        obj->setProperty ("p", p.path);
        arr.add (juce::var (obj));
    }
    const auto text = juce::JSON::toString (juce::var (arr), true);
    return indexFile.replaceWithText (text);
}

ImportedLibrary& ImportedLibrary::shared()
{
    static ImportedLibrary instance;
    return instance;
}

void ImportedLibrary::ensureLoadedLocked()
{
    if (! loaded)
    {
        items = loadIndexFile (importedIndexFile());
        loaded = true;
    }
}

std::vector<IndexedPreset> ImportedLibrary::presets()
{
    std::lock_guard<std::mutex> lock (mutex);
    ensureLoadedLocked();
    return items;
}

int ImportedLibrary::importFolders (const juce::Array<juce::File>& folders, bool merge)
{
    auto scanned = scanPresetFolders (folders);
    std::lock_guard<std::mutex> lock (mutex);
    ensureLoadedLocked();

    if (merge && ! items.empty())
    {
        std::map<juce::String, IndexedPreset> byPath;
        for (const auto& existing : items)
            byPath[existing.path] = existing;
        for (const auto& added : scanned)
            byPath[added.path] = added;

        items.clear();
        items.reserve (byPath.size());
        for (auto& [k, v] : byPath)
            items.push_back (std::move (v));

        std::sort (items.begin(), items.end(), [] (const IndexedPreset& a, const IndexedPreset& b)
        {
            if (const int c = a.bank.compareNatural (b.bank); c != 0)         return c < 0;
            if (const int c = a.category.compareNatural (b.category); c != 0) return c < 0;
            return a.name.compareNatural (b.name) < 0;
        });
    }
    else
    {
        items = std::move (scanned);
    }

    saveIndexFile (importedIndexFile(), items);
    return (int) items.size();
}

void ImportedLibrary::clear()
{
    std::lock_guard<std::mutex> lock (mutex);
    items.clear();
    loaded = true;
    importedIndexFile().deleteFile();
}

bool isMassiveXPreset (const juce::File& file)
{
    if (! file.existsAsFile() || file.getSize() < 48)
        return false;

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return false;

    uint8 buf[4096];
    const int n = in.read (buf, (int) sizeof (buf));
    if (n < 24 || std::memcmp (buf, "RIFF", 4) != 0 || std::memcmp (buf + 8, "NIKS", 4) != 0)
        return false;

    size_t pos = 12;
    while (pos + 8 <= (size_t) n)
    {
        const uint32 sz = (uint32) buf[pos + 4] | ((uint32) buf[pos + 5] << 8)
                        | ((uint32) buf[pos + 6] << 16) | ((uint32) buf[pos + 7] << 24);
        const size_t bodySize = (size_t) sz;
        if (bodySize > (size_t) n - (pos + 8))
            break;
        if (std::memcmp (buf + pos, "PLID", 4) == 0)
            return parsePlidIsMassiveX (buf + pos + 8, bodySize);
        const size_t step = 8 + bodySize + (bodySize & 1u);
        if (step > (size_t) n - pos)
            break;
        pos += step;
    }
    return false;
}

ImportResult importMemory (const void* data, size_t size, const juce::File& localWavetablesFolder)
{
    ImportResult out;
    if (data == nullptr || size < 32)
    {
        out.error = "This file is too small to be a Massive X (.nksf) preset.";
        return out;
    }

    const auto* b = (const uint8*) data;
    if (std::memcmp (b, "RIFF", 4) != 0 || std::memcmp (b + 8, "NIKS", 4) != 0)
    {
        out.error = "This is not an NI NKSF (RIFF/NIKS) preset file.";
        return out;
    }

    const uint8* nisiPtr = nullptr; size_t nisiLen = 0;
    const uint8* plidPtr = nullptr; size_t plidLen = 0;
    const uint8* pchkPtr = nullptr; size_t pchkLen = 0;

    size_t pos = 12;
    while (pos + 8 <= size)
    {
        const uint32 sz = (uint32) b[pos + 4] | ((uint32) b[pos + 5] << 8)
                        | ((uint32) b[pos + 6] << 16) | ((uint32) b[pos + 7] << 24);
        if (sz > size - (pos + 8))
        {
            out.error = "The NKSF preset container is truncated or damaged.";
            return out;
        }
        if (std::memcmp (b + pos, "NISI", 4) == 0)      { nisiPtr = b + pos + 8; nisiLen = sz; }
        else if (std::memcmp (b + pos, "PLID", 4) == 0) { plidPtr = b + pos + 8; plidLen = sz; }
        else if (std::memcmp (b + pos, "PCHK", 4) == 0) { pchkPtr = b + pos + 8; pchkLen = sz; }
        pos += 8 + (size_t) sz + (sz & 1u);
    }

    if (plidPtr != nullptr && ! parsePlidIsMassiveX (plidPtr, plidLen))
    {
        out.error = "This .nksf preset belongs to another instrument, not Massive X.";
        return out;
    }

    if (pchkPtr == nullptr || pchkLen <= 24)
    {
        out.error = "This .nksf preset has no Massive X patch payload (PCHK).";
        return out;
    }

    if (nisiPtr != nullptr)
        parseNisi (nisiPtr, nisiLen, out.info);

    // Locate zlib header (0x78 0x9c / 0x78 0xda / 0x78 0x01) at +20 (or scan first 32 bytes)
    size_t zlibOff = 20;
    if (pchkPtr[zlibOff] != 0x78)
    {
        bool found = false;
        for (size_t off = 4; off + 6 < std::min<size_t> (pchkLen, 48); ++off)
        {
            if (pchkPtr[off] == 0x78 && (pchkPtr[off + 1] == 0x9c || pchkPtr[off + 1] == 0xda || pchkPtr[off + 1] == 0x01))
            {
                zlibOff = off;
                found = true;
                break;
            }
        }
        if (! found)
        {
            out.error = "Could not locate uncompressed Massive X patch data inside PCHK.";
            return out;
        }
    }

    juce::MemoryBlock dec;
    if (! inflateZlib (pchkPtr + zlibOff, pchkLen - zlibOff, dec))
    {
        out.error = "Could not decompress the Massive X patch payload.";
        return out;
    }

    MxTree tree;
    if (! parsePchkTree ((const uint8*) dec.getData(), dec.getSize(), tree))
    {
        out.error = "Could not parse the Massive X parameter tree.";
        return out;
    }

    if (out.info.name.isEmpty())
        out.info.name = tree.str ("meta/presetName", "Imported Massive X");

    const auto wtDir = localWavetablesFolder.isDirectory() ? localWavetablesFolder : defaultLocalWavetablesFolder();
    translateTree (tree, wtDir, out);

    out.ok = true;
    out.summary = out.info.name
        + (out.info.author.isNotEmpty() ? " by " + out.info.author : "")
        + " — " + juce::String (out.oscsMapped) + " osc, "
        + juce::String (out.modsMapped) + " mod routes, "
        + juce::String (out.macrosMapped) + " macros, "
        + juce::String (out.fxMapped) + " FX"
        + (out.localWavetablesLoaded > 0
               ? " (" + juce::String (out.localWavetablesLoaded) + " local .mxwt wavetable" + (out.localWavetablesLoaded == 1 ? "" : "s") + " loaded in place)"
               : " (mapped to Torqwave built-in wavetables)");
    return out;
}

ImportResult importFile (const juce::File& nksfFile, const juce::File& localWavetablesFolder)
{
    ImportResult out;
    if (! nksfFile.existsAsFile())
    {
        out.error = "Preset file not found: " + nksfFile.getFullPathName();
        return out;
    }
    constexpr juce::int64 maxNksfBytes = (juce::int64) 32 << 20;
    if (nksfFile.getSize() > maxNksfBytes)
    {
        out.error = "Preset file exceeds 32 MB limit: " + nksfFile.getFileName();
        return out;
    }
    juce::MemoryBlock raw;
    if (! nksfFile.loadFileAsData (raw))
    {
        out.error = "Could not read preset file: " + nksfFile.getFullPathName();
        return out;
    }
    out = importMemory (raw.getData(), raw.getSize(), localWavetablesFolder);
    if (out.ok && out.info.name.isEmpty())
        out.info.name = nksfFile.getFileNameWithoutExtension();
    return out;
}

bool applyToSynth (BuiltInEffects::BasicSynthProcessor& synth, const ImportResult& imported)
{
    if (! imported.ok)
        return false;

    for (int o = 0; o < WaveSynth::numOscillators; ++o)
        synth.setSampledTable (o, imported.sampledTables[(size_t) o]);

    synth.setNoiseSample (imported.noiseSample);
    synth.setPresetValues (imported.values);
    synth.setPatchName (imported.info.name.isNotEmpty() ? imported.info.name : "Massive X Import");

    for (int m = 0; m < WaveSynth::numMacros; ++m)
        synth.setMacroName (m, imported.macroNames[(size_t) m]);

    return true;
}
}
