#include "tq/Deflate.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>

namespace tq
{
namespace
{
    constexpr std::array<uint32_t, 256> makeCrc32Table() noexcept
    {
        std::array<uint32_t, 256> table {};
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        return table;
    }

    constexpr auto kCrc32Table = makeCrc32Table();

    // RFC 1951 length & distance tables
    constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    constexpr uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    // LSB-first bit reader for RFC 1951
    class BitReader
    {
    public:
        explicit BitReader (std::span<const uint8_t> bytes) noexcept : data (bytes) {}

        bool readBits (int count, uint32_t& out) noexcept
        {
            while (bitsInBuf < count)
            {
                if (bytePos >= data.size())
                    return false;
                bitBuf |= static_cast<uint64_t> (data[bytePos++]) << bitsInBuf;
                bitsInBuf += 8;
            }
            out = static_cast<uint32_t> (bitBuf & ((1ull << count) - 1ull));
            bitBuf >>= count;
            bitsInBuf -= count;
            return true;
        }

        void alignToByte() noexcept
        {
            const int drop = bitsInBuf & 7;
            bitBuf >>= drop;
            bitsInBuf -= drop;
        }

        bool readAlignedBytes (uint8_t* dst, size_t n) noexcept
        {
            alignToByte();
            while (n > 0 && bitsInBuf >= 8)
            {
                *dst++ = static_cast<uint8_t> (bitBuf & 0xffu);
                bitBuf >>= 8;
                bitsInBuf -= 8;
                --n;
            }
            if (bytePos + n > data.size())
                return false;
            if (n > 0)
            {
                std::memcpy (dst, data.data() + bytePos, n);
                bytePos += n;
            }
            return true;
        }

    private:
        std::span<const uint8_t> data;
        size_t bytePos = 0;
        uint64_t bitBuf = 0;
        int bitsInBuf = 0;
    };

    // Canonical Huffman decoder (max code length 15 bits)
    struct HuffmanTable
    {
        static constexpr int kMaxBits = 15;
        std::array<uint16_t, kMaxBits + 1> counts {};
        std::vector<uint16_t> symbols;

        bool build (std::span<const uint8_t> lengths)
        {
            counts.fill (0);
            for (uint8_t l : lengths)
            {
                if (l > kMaxBits)
                    return false;
                if (l > 0)
                    ++counts[l];
            }

            // Check for oversubscribed tree (except empty / single-symbol edge cases)
            int left = 1;
            for (int len = 1; len <= kMaxBits; ++len)
            {
                left <<= 1;
                left -= counts[static_cast<size_t> (len)];
                if (left < 0)
                    return false;
            }

            std::array<uint16_t, kMaxBits + 1> offsets {};
            uint16_t total = 0;
            for (int len = 1; len <= kMaxBits; ++len)
            {
                offsets[static_cast<size_t> (len)] = total;
                total = static_cast<uint16_t> (total + counts[static_cast<size_t> (len)]);
            }

            symbols.assign (total, 0);
            for (size_t sym = 0; sym < lengths.size(); ++sym)
            {
                const uint8_t l = lengths[sym];
                if (l > 0)
                    symbols[offsets[l]++] = static_cast<uint16_t> (sym);
            }
            return true;
        }

        bool decode (BitReader& br, uint16_t& symOut) const noexcept
        {
            int code = 0;
            int first = 0;
            int idx = 0;
            for (int len = 1; len <= kMaxBits; ++len)
            {
                uint32_t bit = 0;
                if (! br.readBits (1, bit))
                    return false;
                code |= static_cast<int> (bit);
                const int count = counts[static_cast<size_t> (len)];
                if (code - count < first)
                {
                    symOut = symbols[static_cast<size_t> (idx + (code - first))];
                    return true;
                }
                idx += count;
                first = (first + count) << 1;
                code <<= 1;
            }
            return false;
        }
    };

    bool buildFixedTables (HuffmanTable& litLen, HuffmanTable& dist)
    {
        std::array<uint8_t, 288> ll {};
        for (int i = 0; i <= 143; ++i)   ll[static_cast<size_t> (i)] = 8;
        for (int i = 144; i <= 255; ++i) ll[static_cast<size_t> (i)] = 9;
        for (int i = 256; i <= 279; ++i) ll[static_cast<size_t> (i)] = 7;
        for (int i = 280; i <= 287; ++i) ll[static_cast<size_t> (i)] = 8;

        std::array<uint8_t, 32> dl {};
        dl.fill (5);

        return litLen.build (ll) && dist.build (dl);
    }

    // LSB-first bit writer for RFC 1951
    class BitWriter
    {
    public:
        void writeBits (uint32_t value, int count)
        {
            bitBuf |= static_cast<uint64_t> (value) << bitsInBuf;
            bitsInBuf += count;
            while (bitsInBuf >= 8)
            {
                out.push_back (static_cast<uint8_t> (bitBuf & 0xffu));
                bitBuf >>= 8;
                bitsInBuf -= 8;
            }
        }

        void writeReversedBits (uint32_t value, int count)
        {
            uint32_t rev = 0;
            for (int i = 0; i < count; ++i)
                rev = (rev << 1) | ((value >> i) & 1u);
            writeBits (rev, count);
        }

        void flushToByte()
        {
            if (bitsInBuf > 0)
            {
                out.push_back (static_cast<uint8_t> (bitBuf & 0xffu));
                bitBuf = 0;
                bitsInBuf = 0;
            }
        }

        void writeFixedLitLen (int sym)
        {
            if (sym <= 143)
                writeReversedBits (static_cast<uint32_t> (0x30 + sym), 8);
            else if (sym <= 255)
                writeReversedBits (static_cast<uint32_t> (0x190 + (sym - 144)), 9);
            else if (sym <= 279)
                writeReversedBits (static_cast<uint32_t> (sym - 256), 7);
            else
                writeReversedBits (static_cast<uint32_t> (0xc0 + (sym - 280)), 8);
        }

        void writeFixedDist (int code)
        {
            writeReversedBits (static_cast<uint32_t> (code), 5);
        }

        std::vector<uint8_t> out;

    private:
        uint64_t bitBuf = 0;
        int bitsInBuf = 0;
    };

    void encodeMatchLength (BitWriter& bw, int length)
    {
        for (int i = 28; i >= 0; --i)
        {
            if (length >= kLenBase[i])
            {
                bw.writeFixedLitLen (257 + i);
                if (kLenExtra[i] > 0)
                    bw.writeBits (static_cast<uint32_t> (length - kLenBase[i]), kLenExtra[i]);
                return;
            }
        }
    }

    void encodeMatchDistance (BitWriter& bw, int distance)
    {
        for (int i = 29; i >= 0; --i)
        {
            if (distance >= kDistBase[i])
            {
                bw.writeFixedDist (i);
                if (kDistExtra[i] > 0)
                    bw.writeBits (static_cast<uint32_t> (distance - kDistBase[i]), kDistExtra[i]);
                return;
            }
        }
    }

    std::vector<uint8_t> deflateStored (std::span<const uint8_t> uncompressed)
    {
        std::vector<uint8_t> out;
        size_t pos = 0;
        do
        {
            const size_t chunk = min (static_cast<size_t> (65535), uncompressed.size() - pos);
            const bool isFinal = (pos + chunk >= uncompressed.size());
            out.push_back (isFinal ? 0x01u : 0x00u);
            const uint16_t len = static_cast<uint16_t> (chunk);
            const uint16_t nlen = static_cast<uint16_t> (~len);
            uint8_t hdr[4] {};
            ByteOrder::writeLE16 (hdr, len);
            ByteOrder::writeLE16 (hdr + 2, nlen);
            out.insert (out.end(), hdr, hdr + 4);
            if (chunk > 0)
                out.insert (out.end(), uncompressed.data() + pos, uncompressed.data() + pos + chunk);
            pos += chunk;
        }
        while (pos < uncompressed.size());
        return out;
    }
}

uint32_t crc32 (std::span<const uint8_t> data, uint32_t initial) noexcept
{
    uint32_t c = initial ^ 0xffffffffu;
    for (uint8_t b : data)
        c = kCrc32Table[(c ^ b) & 0xffu] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

uint32_t adler32 (std::span<const uint8_t> data, uint32_t initial) noexcept
{
    constexpr uint32_t kMod = 65521u;
    uint32_t s1 = initial & 0xffffu;
    uint32_t s2 = (initial >> 16) & 0xffffu;
    for (uint8_t b : data)
    {
        s1 = (s1 + b) % kMod;
        s2 = (s2 + s1) % kMod;
    }
    return (s2 << 16) | s1;
}

std::optional<std::vector<uint8_t>> inflateRaw (std::span<const uint8_t> compressed, std::string* errorOut)
{
    BitReader br (compressed);
    std::vector<uint8_t> out;

    uint32_t bfinal = 0;
    do
    {
        uint32_t btype = 0;
        if (! br.readBits (1, bfinal) || ! br.readBits (2, btype))
        {
            if (errorOut) *errorOut = "Truncated DEFLATE block header";
            return std::nullopt;
        }

        if (btype == 0)
        {
            uint8_t hdr[4] {};
            if (! br.readAlignedBytes (hdr, 4))
            {
                if (errorOut) *errorOut = "Truncated stored DEFLATE block header";
                return std::nullopt;
            }
            const uint16_t len  = ByteOrder::readLE16 (hdr);
            const uint16_t nlen = ByteOrder::readLE16 (hdr + 2);
            if (static_cast<uint16_t> (len ^ 0xffffu) != nlen)
            {
                if (errorOut) *errorOut = "Corrupted stored DEFLATE block length check";
                return std::nullopt;
            }
            const size_t oldSize = out.size();
            out.resize (oldSize + len);
            if (len > 0 && ! br.readAlignedBytes (out.data() + oldSize, len))
            {
                if (errorOut) *errorOut = "Truncated stored DEFLATE block payload";
                return std::nullopt;
            }
        }
        else if (btype == 1 || btype == 2)
        {
            HuffmanTable litLen, dist;

            if (btype == 1)
            {
                buildFixedTables (litLen, dist);
            }
            else
            {
                uint32_t hlit = 0, hdist = 0, hclen = 0;
                if (! br.readBits (5, hlit) || ! br.readBits (5, hdist) || ! br.readBits (4, hclen))
                {
                    if (errorOut) *errorOut = "Truncated dynamic Huffman header";
                    return std::nullopt;
                }
                const size_t numLit   = hlit + 257;
                const size_t numDist  = hdist + 1;
                const size_t numCodes = hclen + 4;
                if (numLit > 286 || numDist > 30)
                {
                    if (errorOut) *errorOut = "Invalid dynamic Huffman table counts";
                    return std::nullopt;
                }

                std::array<uint8_t, 19> codeLengths {};
                for (size_t i = 0; i < numCodes; ++i)
                {
                    uint32_t cl = 0;
                    if (! br.readBits (3, cl))
                    {
                        if (errorOut) *errorOut = "Truncated code-length table";
                        return std::nullopt;
                    }
                    codeLengths[kCodeLenOrder[i]] = static_cast<uint8_t> (cl);
                }

                HuffmanTable codeLenTable;
                if (! codeLenTable.build (codeLengths))
                {
                    if (errorOut) *errorOut = "Invalid code-length Huffman tree";
                    return std::nullopt;
                }

                std::vector<uint8_t> allLengths;
                allLengths.reserve (numLit + numDist);
                while (allLengths.size() < numLit + numDist)
                {
                    uint16_t sym = 0;
                    if (! codeLenTable.decode (br, sym))
                    {
                        if (errorOut) *errorOut = "Failed to decode code-length symbol";
                        return std::nullopt;
                    }

                    if (sym < 16)
                    {
                        allLengths.push_back (static_cast<uint8_t> (sym));
                    }
                    else if (sym == 16)
                    {
                        uint32_t rep = 0;
                        if (allLengths.empty() || ! br.readBits (2, rep))
                        {
                            if (errorOut) *errorOut = "Invalid repeat-previous code length";
                            return std::nullopt;
                        }
                        const uint8_t prev = allLengths.back();
                        for (uint32_t r = 0; r < rep + 3; ++r)
                            allLengths.push_back (prev);
                    }
                    else if (sym == 17)
                    {
                        uint32_t rep = 0;
                        if (! br.readBits (3, rep))
                        {
                            if (errorOut) *errorOut = "Truncated zero repeat (17)";
                            return std::nullopt;
                        }
                        allLengths.insert (allLengths.end(), rep + 3, 0);
                    }
                    else if (sym == 18)
                    {
                        uint32_t rep = 0;
                        if (! br.readBits (7, rep))
                        {
                            if (errorOut) *errorOut = "Truncated zero repeat (18)";
                            return std::nullopt;
                        }
                        allLengths.insert (allLengths.end(), rep + 11, 0);
                    }
                    else
                    {
                        if (errorOut) *errorOut = "Invalid code-length symbol";
                        return std::nullopt;
                    }

                    if (allLengths.size() > numLit + numDist)
                    {
                        if (errorOut) *errorOut = "Code-length run exceeded table size";
                        return std::nullopt;
                    }
                }

                if (! litLen.build (std::span<const uint8_t> (allLengths.data(), numLit))
                    || ! dist.build (std::span<const uint8_t> (allLengths.data() + numLit, numDist)))
                {
                    if (errorOut) *errorOut = "Invalid dynamic literal/distance Huffman tree";
                    return std::nullopt;
                }
            }

            while (true)
            {
                uint16_t sym = 0;
                if (! litLen.decode (br, sym))
                {
                    if (errorOut) *errorOut = "Failed to decode DEFLATE symbol";
                    return std::nullopt;
                }
                if (sym < 256)
                {
                    out.push_back (static_cast<uint8_t> (sym));
                }
                else if (sym == 256)
                {
                    break;
                }
                else
                {
                    const int lenIdx = static_cast<int> (sym) - 257;
                    if (lenIdx < 0 || lenIdx >= 29)
                    {
                        if (errorOut) *errorOut = "Invalid DEFLATE length symbol";
                        return std::nullopt;
                    }
                    uint32_t extra = 0;
                    if (kLenExtra[lenIdx] > 0 && ! br.readBits (kLenExtra[lenIdx], extra))
                    {
                        if (errorOut) *errorOut = "Truncated DEFLATE length extra bits";
                        return std::nullopt;
                    }
                    const size_t length = kLenBase[lenIdx] + extra;

                    uint16_t dSym = 0;
                    if (! dist.decode (br, dSym) || dSym >= 30)
                    {
                        if (errorOut) *errorOut = "Invalid DEFLATE distance symbol";
                        return std::nullopt;
                    }
                    uint32_t dExtra = 0;
                    if (kDistExtra[dSym] > 0 && ! br.readBits (kDistExtra[dSym], dExtra))
                    {
                        if (errorOut) *errorOut = "Truncated DEFLATE distance extra bits";
                        return std::nullopt;
                    }
                    const size_t distance = kDistBase[dSym] + dExtra;
                    if (distance == 0 || distance > out.size())
                    {
                        if (errorOut) *errorOut = "DEFLATE back-reference before start of output";
                        return std::nullopt;
                    }

                    // Copy byte-by-byte to support overlapping RLE matches
                    const size_t srcStart = out.size() - distance;
                    out.reserve (out.size() + length);
                    for (size_t i = 0; i < length; ++i)
                        out.push_back (out[srcStart + i]);
                }
            }
        }
        else
        {
            if (errorOut) *errorOut = "Reserved DEFLATE block type 3";
            return std::nullopt;
        }
    }
    while (bfinal == 0);

    return out;
}

std::vector<uint8_t> deflateRaw (std::span<const uint8_t> uncompressed, int level)
{
    if (level <= 0 || uncompressed.empty())
        return deflateStored (uncompressed);

    // LZ77 sliding window (32 KiB) with 3-byte hash chains + fixed Huffman block
    constexpr size_t kWindowSize = 32768;
    constexpr size_t kHashBits   = 15;
    constexpr size_t kHashSize   = 1u << kHashBits;
    constexpr size_t kHashMask   = kHashSize - 1;
    const int maxChain = clamp (4, 128, level * 12);

    std::vector<int32_t> head (kHashSize, -1);
    std::vector<int32_t> prev (uncompressed.size(), -1);

    auto hash3 = [&] (size_t pos) noexcept -> size_t {
        const uint32_t v = (static_cast<uint32_t> (uncompressed[pos]) << 16)
                         | (static_cast<uint32_t> (uncompressed[pos + 1]) << 8)
                         | static_cast<uint32_t> (uncompressed[pos + 2]);
        return ((v * 2654435761u) >> (32 - kHashBits)) & kHashMask;
    };

    BitWriter bw;
    bw.out.reserve (uncompressed.size() / 2 + 16);
    bw.writeBits (1u, 1);   // BFINAL = 1
    bw.writeBits (1u, 2);   // BTYPE  = 1 (fixed Huffman)

    size_t pos = 0;
    const size_t n = uncompressed.size();

    while (pos < n)
    {
        int bestLen = 0;
        int bestDist = 0;

        if (pos + 3 <= n)
        {
            const size_t h = hash3 (pos);
            int32_t cand = head[h];
            prev[pos] = cand;
            head[h] = static_cast<int32_t> (pos);

            int chain = 0;
            const size_t maxMatch = min (static_cast<size_t> (258), n - pos);

            while (cand >= 0 && chain < maxChain)
            {
                const size_t dist = pos - static_cast<size_t> (cand);
                if (dist > kWindowSize)
                    break;

                if (uncompressed[static_cast<size_t> (cand) + static_cast<size_t> (bestLen)]
                    == uncompressed[pos + static_cast<size_t> (bestLen)])
                {
                    size_t len = 0;
                    while (len < maxMatch && uncompressed[static_cast<size_t> (cand) + len] == uncompressed[pos + len])
                        ++len;

                    if (static_cast<int> (len) > bestLen && len >= 3)
                    {
                        bestLen = static_cast<int> (len);
                        bestDist = static_cast<int> (dist);
                        if (len == maxMatch)
                            break;
                    }
                }
                cand = prev[static_cast<size_t> (cand)];
                ++chain;
            }
        }

        if (bestLen >= 3)
        {
            encodeMatchLength (bw, bestLen);
            encodeMatchDistance (bw, bestDist);

            // Insert skipped positions into hash table for better ratios
            for (int k = 1; k < bestLen && pos + static_cast<size_t> (k) + 3 <= n; ++k)
            {
                const size_t p = pos + static_cast<size_t> (k);
                const size_t h = hash3 (p);
                prev[p] = head[h];
                head[h] = static_cast<int32_t> (p);
            }
            pos += static_cast<size_t> (bestLen);
        }
        else
        {
            bw.writeFixedLitLen (uncompressed[pos]);
            ++pos;
        }
    }

    bw.writeFixedLitLen (256);   // End-of-block
    bw.flushToByte();

    // If incompressible data expanded beyond stored size, emit stored block instead
    if (bw.out.size() > uncompressed.size() + 5 + (uncompressed.size() / 65535) * 5)
        return deflateStored (uncompressed);

    return bw.out;
}

std::optional<std::vector<uint8_t>> inflateZlib (std::span<const uint8_t> compressed, std::string* errorOut)
{
    if (compressed.size() < 6)
    {
        if (errorOut) *errorOut = "Truncated zlib stream";
        return std::nullopt;
    }

    const uint8_t cmf = compressed[0];
    const uint8_t flg = compressed[1];
    if ((cmf & 0x0fu) != 8 || (cmf >> 4) > 7 || (((static_cast<uint16_t> (cmf) << 8) | flg) % 31u) != 0)
    {
        if (errorOut) *errorOut = "Invalid zlib header";
        return std::nullopt;
    }

    const size_t offset = (flg & 0x20u) ? 6u : 2u;   // optional FDICT
    if (compressed.size() < offset + 4)
    {
        if (errorOut) *errorOut = "Truncated zlib payload";
        return std::nullopt;
    }

    auto raw = inflateRaw (compressed.subspan (offset, compressed.size() - offset - 4), errorOut);
    if (! raw)
        return std::nullopt;

    const uint32_t expectedAdler = ByteOrder::readBE32 (compressed.data() + compressed.size() - 4);
    const uint32_t actualAdler   = adler32 (*raw);
    if (expectedAdler != actualAdler)
    {
        if (errorOut) *errorOut = "zlib Adler-32 checksum mismatch";
        return std::nullopt;
    }

    return raw;
}

std::vector<uint8_t> deflateZlib (std::span<const uint8_t> uncompressed, int level)
{
    auto raw = deflateRaw (uncompressed, level);
    std::vector<uint8_t> out;
    out.reserve (raw.size() + 6);
    out.push_back (0x78u);   // CMF: 32K window, DEFLATE
    out.push_back (0x9cu);   // FLG: default compression, FCHECK valid (0x789c % 31 == 0)
    out.insert (out.end(), raw.begin(), raw.end());
    uint8_t trailer[4] {};
    ByteOrder::writeBE32 (trailer, adler32 (uncompressed));
    out.insert (out.end(), trailer, trailer + 4);
    return out;
}

//==============================================================================
// PKZIP Reader & Builder
std::optional<ZipArchive> ZipArchive::open (std::span<const uint8_t> archiveBytes, std::string* errorOut)
{
    if (archiveBytes.size() < 22)
    {
        if (errorOut) *errorOut = "ZIP archive too small";
        return std::nullopt;
    }

    // Locate End of Central Directory (0x06054b50) within last 65557 bytes
    const size_t minOff = archiveBytes.size() > 65557 ? archiveBytes.size() - 65557 : 0;
    size_t eocdPos = std::string::npos;
    for (size_t p = archiveBytes.size() - 22; ; --p)
    {
        if (ByteOrder::readLE32 (archiveBytes.data() + p) == 0x06054b50u)
        {
            const uint16_t commentLen = ByteOrder::readLE16 (archiveBytes.data() + p + 20);
            if (p + 22 + commentLen == archiveBytes.size())
            {
                eocdPos = p;
                break;
            }
        }
        if (p == minOff)
            break;
    }

    if (eocdPos == std::string::npos)
    {
        if (errorOut) *errorOut = "Missing ZIP End of Central Directory signature";
        return std::nullopt;
    }

    const uint16_t entryCount = ByteOrder::readLE16 (archiveBytes.data() + eocdPos + 10);
    const uint32_t cdSize     = ByteOrder::readLE32 (archiveBytes.data() + eocdPos + 12);
    const uint32_t cdOffset   = ByteOrder::readLE32 (archiveBytes.data() + eocdPos + 16);

    if (static_cast<size_t> (cdOffset) + cdSize > eocdPos)
    {
        if (errorOut) *errorOut = "ZIP central directory out of bounds";
        return std::nullopt;
    }

    ZipArchive archive;
    archive.storage.assign (archiveBytes.begin(), archiveBytes.end());
    archive.index.reserve (entryCount);

    size_t pos = cdOffset;
    const size_t cdEnd = static_cast<size_t> (cdOffset) + cdSize;

    for (uint16_t i = 0; i < entryCount; ++i)
    {
        if (pos + 46 > cdEnd || ByteOrder::readLE32 (archiveBytes.data() + pos) != 0x02014b50u)
        {
            if (errorOut) *errorOut = "Corrupted ZIP central directory entry";
            return std::nullopt;
        }

        Entry e;
        const uint16_t versionMadeBy = ByteOrder::readLE16 (archiveBytes.data() + pos + 4);
        e.compressionMethod = ByteOrder::readLE16 (archiveBytes.data() + pos + 10);
        e.crc               = ByteOrder::readLE32 (archiveBytes.data() + pos + 16);
        e.compressedSize    = ByteOrder::readLE32 (archiveBytes.data() + pos + 20);
        e.uncompressedSize  = ByteOrder::readLE32 (archiveBytes.data() + pos + 24);
        const uint16_t nameLen    = ByteOrder::readLE16 (archiveBytes.data() + pos + 28);
        const uint16_t extraLen   = ByteOrder::readLE16 (archiveBytes.data() + pos + 30);
        const uint16_t commentLen = ByteOrder::readLE16 (archiveBytes.data() + pos + 32);
        const uint32_t extAttr    = ByteOrder::readLE32 (archiveBytes.data() + pos + 38);
        e.localHeaderOffset       = ByteOrder::readLE32 (archiveBytes.data() + pos + 42);
        const uint8_t hostOs      = static_cast<uint8_t> (versionMadeBy >> 8);
        const uint16_t unixMode   = static_cast<uint16_t> (extAttr >> 16);
        e.isSymbolicLink          = (hostOs == 3 || hostOs == 19) && ((unixMode & 0170000u) == 0120000u);

        if (pos + 46 + nameLen + extraLen + commentLen > cdEnd)
        {
            if (errorOut) *errorOut = "Truncated ZIP central directory metadata";
            return std::nullopt;
        }

        e.name.assign (reinterpret_cast<const char*> (archiveBytes.data() + pos + 46), nameLen);
        archive.index.push_back (std::move (e));
        pos += 46 + nameLen + extraLen + commentLen;
    }

    return archive;
}

const ZipArchive::Entry* ZipArchive::findEntry (std::string_view name) const noexcept
{
    for (const auto& e : index)
        if (e.name == name)
            return &e;
    return nullptr;
}

std::optional<std::vector<uint8_t>> ZipArchive::extract (size_t entryIndex, std::string* errorOut) const
{
    if (entryIndex >= index.size())
    {
        if (errorOut) *errorOut = "ZIP entry index out of range";
        return std::nullopt;
    }

    const auto& e = index[entryIndex];
    const size_t off = e.localHeaderOffset;
    if (off + 30 > storage.size() || ByteOrder::readLE32 (storage.data() + off) != 0x04034b50u)
    {
        if (errorOut) *errorOut = "Invalid ZIP local file header";
        return std::nullopt;
    }

    const uint16_t nameLen  = ByteOrder::readLE16 (storage.data() + off + 26);
    const uint16_t extraLen = ByteOrder::readLE16 (storage.data() + off + 28);
    const size_t dataOff = off + 30 + nameLen + extraLen;

    if (dataOff + e.compressedSize > storage.size())
    {
        if (errorOut) *errorOut = "ZIP entry data out of bounds";
        return std::nullopt;
    }

    const std::span<const uint8_t> payload (storage.data() + dataOff, e.compressedSize);
    std::vector<uint8_t> result;

    if (e.compressionMethod == 0)
    {
        result.assign (payload.begin(), payload.end());
    }
    else if (e.compressionMethod == 8)
    {
        auto inflated = inflateRaw (payload, errorOut);
        if (! inflated)
            return std::nullopt;
        result = std::move (*inflated);
    }
    else
    {
        if (errorOut) *errorOut = "Unsupported ZIP compression method";
        return std::nullopt;
    }

    if (result.size() != e.uncompressedSize)
    {
        if (errorOut) *errorOut = "ZIP entry uncompressed size mismatch";
        return std::nullopt;
    }

    if (crc32 (result) != e.crc)
    {
        if (errorOut) *errorOut = "ZIP entry CRC-32 mismatch";
        return std::nullopt;
    }

    return result;
}

std::optional<ZipArchive> ZipArchive::openFile (const std::filesystem::path& filePath, std::string* errorOut)
{
    std::ifstream in (filePath, std::ios::binary | std::ios::ate);
    if (! in)
    {
        if (errorOut) *errorOut = "Could not open ZIP file";
        return std::nullopt;
    }

    const auto size = in.tellg();
    if (size < 0)
    {
        if (errorOut) *errorOut = "Could not read ZIP file size";
        return std::nullopt;
    }

    std::vector<uint8_t> bytes (static_cast<size_t> (size));
    in.seekg (0, std::ios::beg);
    if (! bytes.empty() && ! in.read (reinterpret_cast<char*> (bytes.data()), static_cast<std::streamsize> (bytes.size())))
    {
        if (errorOut) *errorOut = "Failed reading ZIP file";
        return std::nullopt;
    }

    return open (bytes, errorOut);
}

bool ZipArchive::extractToDirectory (const std::filesystem::path& targetDir,
                                     bool overwriteExisting,
                                     std::string* errorOut) const
{
    std::error_code ec;
    std::filesystem::create_directories (targetDir, ec);
    if (ec)
    {
        if (errorOut) *errorOut = "Could not create target directory: " + ec.message();
        return false;
    }

    const auto canonBase = std::filesystem::weakly_canonical (targetDir, ec);

    for (size_t i = 0; i < index.size(); ++i)
    {
        const auto& e = index[i];
        if (e.isSymbolicLink || e.name.empty())
            continue;

        // Normalize Windows backslashes and reject absolute or parent-escaping paths
        std::string rel = e.name;
        for (char& c : rel)
            if (c == '\\') c = '/';

        const bool isDir = (! rel.empty() && rel.back() == '/');
        while (! rel.empty() && rel.front() == '/')
            rel.erase (rel.begin());

        if (rel.empty())
            continue;

        const std::filesystem::path relPath = std::filesystem::path (rel).lexically_normal();
        if (relPath.is_absolute())
        {
            if (errorOut) *errorOut = "ZIP entry has absolute path: " + e.name;
            return false;
        }
        for (const auto& part : relPath)
        {
            if (part == "..")
            {
                if (errorOut) *errorOut = "ZIP entry attempts path traversal: " + e.name;
                return false;
            }
        }

        const std::filesystem::path dest = targetDir / relPath;
        const auto canonDest = std::filesystem::weakly_canonical (dest, ec);
        if (! canonBase.empty() && ! canonDest.empty())
        {
            auto bIt = canonBase.begin(), dIt = canonDest.begin();
            for (; bIt != canonBase.end(); ++bIt, ++dIt)
            {
                if (dIt == canonDest.end() || *bIt != *dIt)
                {
                    if (errorOut) *errorOut = "ZIP entry escapes target directory: " + e.name;
                    return false;
                }
            }
        }

        if (isDir)
        {
            std::filesystem::create_directories (dest, ec);
            if (ec)
            {
                if (errorOut) *errorOut = "Could not create directory: " + ec.message();
                return false;
            }
            continue;
        }

        if (! overwriteExisting && std::filesystem::exists (dest, ec))
            continue;

        if (dest.has_parent_path())
        {
            std::filesystem::create_directories (dest.parent_path(), ec);
            if (ec)
            {
                if (errorOut) *errorOut = "Could not create parent directory: " + ec.message();
                return false;
            }
        }

        auto bytes = extract (i, errorOut);
        if (! bytes)
            return false;

        // Ensure writable if overwriting a read-only file
        if (overwriteExisting && std::filesystem::exists (dest, ec))
            std::filesystem::permissions (dest, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ec);

        std::ofstream out (dest, std::ios::binary | std::ios::trunc);
        if (! out)
        {
            if (errorOut) *errorOut = "Could not open file for writing: " + dest.string();
            return false;
        }
        if (! bytes->empty() && ! out.write (reinterpret_cast<const char*> (bytes->data()), static_cast<std::streamsize> (bytes->size())))
        {
            if (errorOut) *errorOut = "Failed writing extracted file: " + dest.string();
            return false;
        }
    }

    return true;
}

void ZipArchive::Builder::addEntry (std::string name, std::span<const uint8_t> data, bool compress)
{
    Pending p;
    p.name = std::move (name);
    p.raw.assign (data.begin(), data.end());
    p.compress = compress;
    items.push_back (std::move (p));
}

std::vector<uint8_t> ZipArchive::Builder::build() const
{
    std::vector<uint8_t> out;
    struct Written
    {
        std::string name;
        uint16_t method;
        uint32_t crc;
        uint32_t compSize;
        uint32_t rawSize;
        uint32_t offset;
    };
    std::vector<Written> records;
    records.reserve (items.size());

    auto pushLE16 = [&out] (uint16_t v) {
        uint8_t b[2] {};
        ByteOrder::writeLE16 (b, v);
        out.insert (out.end(), b, b + 2);
    };
    auto pushLE32 = [&out] (uint32_t v) {
        uint8_t b[4] {};
        ByteOrder::writeLE32 (b, v);
        out.insert (out.end(), b, b + 4);
    };

    for (const auto& item : items)
    {
        const uint32_t offset = static_cast<uint32_t> (out.size());
        const uint32_t checksum = crc32 (item.raw);
        std::vector<uint8_t> payload;
        uint16_t method = 0;

        if (item.compress && ! item.raw.empty())
        {
            auto deflated = deflateRaw (item.raw, 6);
            if (deflated.size() < item.raw.size())
            {
                payload = std::move (deflated);
                method = 8;
            }
            else
            {
                payload = item.raw;
            }
        }
        else
        {
            payload = item.raw;
        }

        // Local file header (30 bytes + name)
        pushLE32 (0x04034b50u);
        pushLE16 (20);   // version needed (2.0)
        pushLE16 (0);    // flags
        pushLE16 (method);
        pushLE16 (0);    // mod time
        pushLE16 (0);    // mod date
        pushLE32 (checksum);
        pushLE32 (static_cast<uint32_t> (payload.size()));
        pushLE32 (static_cast<uint32_t> (item.raw.size()));
        pushLE16 (static_cast<uint16_t> (item.name.size()));
        pushLE16 (0);    // extra len
        out.insert (out.end(), item.name.begin(), item.name.end());
        out.insert (out.end(), payload.begin(), payload.end());

        records.push_back ({
            item.name, method, checksum,
            static_cast<uint32_t> (payload.size()),
            static_cast<uint32_t> (item.raw.size()),
            offset
        });
    }

    const uint32_t cdOffset = static_cast<uint32_t> (out.size());

    for (const auto& r : records)
    {
        pushLE32 (0x02014b50u);
        pushLE16 (20);   // version made by
        pushLE16 (20);   // version needed
        pushLE16 (0);    // flags
        pushLE16 (r.method);
        pushLE16 (0);    // mod time
        pushLE16 (0);    // mod date
        pushLE32 (r.crc);
        pushLE32 (r.compSize);
        pushLE32 (r.rawSize);
        pushLE16 (static_cast<uint16_t> (r.name.size()));
        pushLE16 (0);    // extra
        pushLE16 (0);    // comment
        pushLE16 (0);    // disk start
        pushLE16 (0);    // internal attr
        pushLE32 (0);    // external attr
        pushLE32 (r.offset);
        out.insert (out.end(), r.name.begin(), r.name.end());
    }

    const uint32_t cdSize = static_cast<uint32_t> (out.size()) - cdOffset;

    // End of Central Directory (22 bytes)
    pushLE32 (0x06054b50u);
    pushLE16 (0);
    pushLE16 (0);
    pushLE16 (static_cast<uint16_t> (records.size()));
    pushLE16 (static_cast<uint16_t> (records.size()));
    pushLE32 (cdSize);
    pushLE32 (cdOffset);
    pushLE16 (0);

    return out;
}
}
