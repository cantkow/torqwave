#include "tq/ImageCodec.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace tq
{
namespace
{
    // Standard ITU-T T.81 zig-zag scan order
    constexpr uint8_t kZigZag[64] = {
         0,  1,  8, 16,  9,  2,  3, 10,
        17, 24, 32, 25, 18, 11,  4,  5,
        12, 19, 26, 33, 40, 48, 41, 34,
        27, 20, 13,  6,  7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36,
        29, 22, 15, 23, 30, 37, 44, 51,
        58, 59, 52, 45, 38, 31, 39, 46,
        53, 60, 61, 54, 47, 55, 62, 63
    };

    // Standard Annex K luminance & chrominance quantization tables
    constexpr uint8_t kStdLumQuant[64] = {
        16, 11, 10, 16,  24,  40,  51,  61,
        12, 12, 14, 19,  26,  58,  60,  55,
        14, 13, 16, 24,  40,  57,  69,  56,
        14, 17, 22, 29,  51,  87,  80,  62,
        18, 22, 37, 56,  68, 109, 103,  77,
        24, 35, 55, 64,  81, 104, 113,  92,
        49, 64, 78, 87, 103, 121, 120, 101,
        72, 92, 95, 98, 112, 100, 103,  99
    };
    constexpr uint8_t kStdChrQuant[64] = {
        17, 18, 24, 47, 99, 99, 99, 99,
        18, 21, 26, 66, 99, 99, 99, 99,
        24, 26, 56, 99, 99, 99, 99, 99,
        47, 66, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99
    };

    // Standard Annex K Huffman specs (bits 1..16 + values)
    constexpr uint8_t kDcLumBits[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
    constexpr uint8_t kDcLumVals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
    constexpr uint8_t kDcChrBits[16] = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
    constexpr uint8_t kDcChrVals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };

    constexpr uint8_t kAcLumBits[16] = { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125 };
    constexpr uint8_t kAcLumVals[162] = {
        0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
        0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
        0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
        0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
        0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
        0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
        0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
        0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
        0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
        0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
        0xf9,0xfa
    };

    constexpr uint8_t kAcChrBits[16] = { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119 };
    constexpr uint8_t kAcChrVals[162] = {
        0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
        0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
        0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
        0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
        0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
        0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
        0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
        0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
        0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
        0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
        0xf9,0xfa
    };

    inline uint8_t clampByte (int v) noexcept { return static_cast<uint8_t> (clamp (0, 255, v)); }

    // Precomputed 8x8 DCT cosine matrix: C[u][x] = alpha(u) * cos((2x+1)*u*pi/16)
    struct DctBasis
    {
        double c[8][8] {};
        DctBasis() noexcept
        {
            for (int u = 0; u < 8; ++u)
            {
                const double alpha = (u == 0) ? (1.0 / std::sqrt (2.0)) : 1.0;
                for (int x = 0; x < 8; ++x)
                    c[u][x] = 0.5 * alpha * std::cos ((2.0 * x + 1.0) * u * pi / 16.0);
            }
        }
    };

    const DctBasis& dctBasis() noexcept
    {
        static const DctBasis basis;
        return basis;
    }

    // Separable 8x8 IDCT: freq[8][8] -> spatial[64] shifted by +128
    void idct8x8 (const float freq[64], uint8_t out[64]) noexcept
    {
        const auto& B = dctBasis().c;
        double tmp[64] {};

        for (int y = 0; y < 8; ++y)
        {
            for (int x = 0; x < 8; ++x)
            {
                double sum = 0.0;
                for (int u = 0; u < 8; ++u)
                    sum += freq[y * 8 + u] * B[u][x];
                tmp[y * 8 + x] = sum;
            }
        }

        for (int y = 0; y < 8; ++y)
        {
            for (int x = 0; x < 8; ++x)
            {
                double sum = 0.0;
                for (int v = 0; v < 8; ++v)
                    sum += tmp[v * 8 + x] * B[v][y];
                out[y * 8 + x] = clampByte (static_cast<int> (std::lround (sum + 128.0)));
            }
        }
    }

    // Separable 8x8 FDCT: spatial (already -128) -> freq[64]
    void fdct8x8 (const double in[64], double out[64]) noexcept
    {
        const auto& B = dctBasis().c;
        double tmp[64] {};

        for (int y = 0; y < 8; ++y)
        {
            for (int u = 0; u < 8; ++u)
            {
                double sum = 0.0;
                for (int x = 0; x < 8; ++x)
                    sum += in[y * 8 + x] * B[u][x];
                tmp[y * 8 + u] = sum;
            }
        }

        for (int v = 0; v < 8; ++v)
        {
            for (int u = 0; u < 8; ++u)
            {
                double sum = 0.0;
                for (int y = 0; y < 8; ++y)
                    sum += tmp[y * 8 + u] * B[v][y];
                out[v * 8 + u] = sum;
            }
        }
    }

    struct JpegHuffDec
    {
        bool valid = false;
        std::array<int, 17> counts {};
        std::vector<uint8_t> values;

        bool build (const uint8_t bits[16], const uint8_t* vals, size_t valCount)
        {
            counts.fill (0);
            size_t total = 0;
            for (int i = 0; i < 16; ++i)
            {
                counts[static_cast<size_t> (i + 1)] = bits[i];
                total += bits[i];
            }
            if (total > valCount)
                return false;
            values.assign (vals, vals + total);
            valid = true;
            return true;
        }
    };

    class JpegBitReader
    {
    public:
        JpegBitReader (std::span<const uint8_t> bytes, size_t startPos) noexcept
            : data (bytes), pos (startPos) {}

        bool readBit (int& bitOut) noexcept
        {
            if (bitsLeft == 0)
            {
                if (! nextByte (bitBuf))
                    return false;
                bitsLeft = 8;
            }
            --bitsLeft;
            bitOut = (bitBuf >> bitsLeft) & 1;
            return true;
        }

        bool readBits (int count, int& out) noexcept
        {
            int v = 0;
            for (int i = 0; i < count; ++i)
            {
                int b = 0;
                if (! readBit (b))
                    return false;
                v = (v << 1) | b;
            }
            out = v;
            return true;
        }

        bool decodeHuff (const JpegHuffDec& h, uint8_t& symOut) noexcept
        {
            if (! h.valid)
                return false;
            int code = 0;
            int first = 0;
            int idx = 0;
            for (int len = 1; len <= 16; ++len)
            {
                int bit = 0;
                if (! readBit (bit))
                    return false;
                code = (code << 1) | bit;
                const int cnt = h.counts[static_cast<size_t> (len)];
                if (code - cnt < first)
                {
                    symOut = h.values[static_cast<size_t> (idx + (code - first))];
                    return true;
                }
                idx += cnt;
                first = (first + cnt) << 1;
            }
            return false;
        }

        void skipRestartMarker() noexcept
        {
            bitsLeft = 0;
            if (pos + 2 <= data.size() && data[pos] == 0xffu && data[pos + 1] >= 0xd0u && data[pos + 1] <= 0xd7u)
                pos += 2;
        }

    private:
        bool nextByte (uint8_t& out) noexcept
        {
            if (pos >= data.size())
                return false;
            const uint8_t b = data[pos++];
            if (b == 0xffu)
            {
                while (pos < data.size() && data[pos] == 0xffu)
                    ++pos;
                if (pos >= data.size())
                    return false;
                const uint8_t next = data[pos++];
                if (next == 0x00u)
                {
                    out = 0xffu;
                    return true;
                }
                // Encountered marker inside entropy stream: rewind so restart/EOI sees it
                pos -= 2;
                out = 0;
                return false;
            }
            out = b;
            return true;
        }

        std::span<const uint8_t> data;
        size_t pos = 0;
        uint8_t bitBuf = 0;
        int bitsLeft = 0;
    };

    inline int extendSign (int v, int bits) noexcept
    {
        if (bits <= 0 || bits > 15) return 0;
        const int vt = 1 << (bits - 1);
        return v < vt ? v + (-(1 << bits) + 1) : v;
    }

    // Encoder Huffman table
    struct JpegHuffEnc
    {
        uint16_t code[256] {};
        uint8_t len[256] {};

        void build (const uint8_t bits[16], const uint8_t* vals) noexcept
        {
            std::memset (code, 0, sizeof (code));
            std::memset (len, 0, sizeof (len));
            uint16_t c = 0;
            int idx = 0;
            for (int l = 1; l <= 16; ++l)
            {
                for (int i = 0; i < bits[l - 1]; ++i)
                {
                    const uint8_t sym = vals[idx++];
                    code[sym] = c++;
                    len[sym] = static_cast<uint8_t> (l);
                }
                c <<= 1;
            }
        }
    };

    class JpegBitWriter
    {
    public:
        explicit JpegBitWriter (std::vector<uint8_t>& dst) : out (dst) {}

        void writeBits (uint32_t val, int count)
        {
            for (int i = count - 1; i >= 0; --i)
            {
                bitBuf = (bitBuf << 1) | ((val >> i) & 1u);
                if (++bitsInBuf == 8)
                {
                    const uint8_t b = static_cast<uint8_t> (bitBuf & 0xffu);
                    out.push_back (b);
                    if (b == 0xffu)
                        out.push_back (0x00u);   // byte stuffing
                    bitBuf = 0;
                    bitsInBuf = 0;
                }
            }
        }

        void flush()
        {
            if (bitsInBuf > 0)
                writeBits ((1u << (8 - bitsInBuf)) - 1u, 8 - bitsInBuf);
        }

    private:
        std::vector<uint8_t>& out;
        uint32_t bitBuf = 0;
        int bitsInBuf = 0;
    };

    int bitCategory (int v) noexcept
    {
        int a = std::abs (v);
        int cat = 0;
        while (a > 0) { a >>= 1; ++cat; }
        return cat;
    }

    void encodeBlock (JpegBitWriter& bw, const double spatial[64], const uint8_t quant[64],
                      const JpegHuffEnc& dcHuff, const JpegHuffEnc& acHuff, int& prevDc)
    {
        double dct[64] {};
        fdct8x8 (spatial, dct);

        int zz[64] {};
        for (int i = 0; i < 64; ++i)
            zz[i] = static_cast<int> (std::lround (dct[kZigZag[i]] / static_cast<double> (quant[i])));

        // DC differential
        const int diff = zz[0] - prevDc;
        prevDc = zz[0];
        const int dcCat = bitCategory (diff);
        bw.writeBits (dcHuff.code[dcCat], dcHuff.len[dcCat]);
        if (dcCat > 0)
        {
            const uint32_t bits = static_cast<uint32_t> (diff < 0 ? diff + ((1 << dcCat) - 1) : diff);
            bw.writeBits (bits, dcCat);
        }

        // AC RLE
        int lastNonZero = 63;
        while (lastNonZero > 0 && zz[lastNonZero] == 0)
            --lastNonZero;

        int zeroRun = 0;
        for (int i = 1; i <= lastNonZero; ++i)
        {
            if (zz[i] == 0)
            {
                ++zeroRun;
                if (zeroRun == 16)
                {
                    bw.writeBits (acHuff.code[0xf0], acHuff.len[0xf0]);   // ZRL
                    zeroRun = 0;
                }
            }
            else
            {
                const int cat = bitCategory (zz[i]);
                const uint8_t sym = static_cast<uint8_t> ((zeroRun << 4) | cat);
                bw.writeBits (acHuff.code[sym], acHuff.len[sym]);
                const uint32_t bits = static_cast<uint32_t> (zz[i] < 0 ? zz[i] + ((1 << cat) - 1) : zz[i]);
                bw.writeBits (bits, cat);
                zeroRun = 0;
            }
        }

        if (lastNonZero < 63)
            bw.writeBits (acHuff.code[0x00], acHuff.len[0x00]);   // EOB
    }
}

std::optional<ImageBuffer> decodeJpeg (std::span<const uint8_t> jpegBytes, std::string* errorOut)
{
    if (jpegBytes.size() < 4 || jpegBytes[0] != 0xffu || jpegBytes[1] != 0xd8u)
    {
        if (errorOut) *errorOut = "Invalid JPEG SOI marker";
        return std::nullopt;
    }

    std::array<std::array<uint16_t, 64>, 4> qtables {};
    std::array<bool, 4> qvalid {};
    std::array<JpegHuffDec, 4> dcHuff {}, acHuff {};

    struct Comp
    {
        uint8_t id = 0;
        int hSamp = 1, vSamp = 1;
        uint8_t qId = 0;
        uint8_t dcId = 0, acId = 0;
        int dcPred = 0;
    };

    int width = 0, height = 0;
    int maxH = 1, maxV = 1;
    uint16_t restartInterval = 0;
    std::vector<Comp> comps;
    bool seenSof = false;

    size_t pos = 2;
    size_t sosDataPos = 0;
    bool seenSos = false;

    while (pos + 2 <= jpegBytes.size())
    {
        if (jpegBytes[pos] != 0xffu)
        {
            ++pos;
            continue;
        }
        while (pos < jpegBytes.size() && jpegBytes[pos] == 0xffu)
            ++pos;
        if (pos >= jpegBytes.size())
            break;

        const uint8_t marker = jpegBytes[pos++];
        if (marker == 0xd9u) // EOI
            break;
        if (marker == 0x00u || (marker >= 0xd0u && marker <= 0xd8u))
            continue;

        if (pos + 2 > jpegBytes.size())
        {
            if (errorOut) *errorOut = "Truncated JPEG marker length";
            return std::nullopt;
        }
        const uint16_t segLen = ByteOrder::readBE16 (jpegBytes.data() + pos);
        if (segLen < 2 || pos + segLen > jpegBytes.size())
        {
            if (errorOut) *errorOut = "Invalid JPEG segment length";
            return std::nullopt;
        }
        const uint8_t* seg = jpegBytes.data() + pos + 2;
        const size_t segPayload = segLen - 2;
        pos += segLen;

        if (marker == 0xdbu) // DQT
        {
            size_t p = 0;
            while (p < segPayload)
            {
                const uint8_t info = seg[p++];
                const int prec = info >> 4;
                const int tid  = info & 0x0f;
                const size_t bytesNeeded = (prec == 0) ? 64u : 128u;
                if (tid >= 4 || p + bytesNeeded > segPayload)
                {
                    if (errorOut) *errorOut = "Invalid JPEG DQT table";
                    return std::nullopt;
                }
                for (int i = 0; i < 64; ++i)
                {
                    qtables[static_cast<size_t> (tid)][static_cast<size_t> (i)] =
                        (prec == 0) ? seg[p++] : ByteOrder::readBE16 (seg + p + static_cast<size_t> (i * 2));
                }
                if (prec != 0) p += 128;
                qvalid[static_cast<size_t> (tid)] = true;
            }
        }
        else if (marker == 0xc4u) // DHT
        {
            size_t p = 0;
            while (p < segPayload)
            {
                if (p + 17 > segPayload)
                {
                    if (errorOut) *errorOut = "Truncated JPEG DHT header";
                    return std::nullopt;
                }
                const uint8_t info = seg[p++];
                const int cls = info >> 4;
                const int tid = info & 0x0f;
                if (cls > 1 || tid >= 4)
                {
                    if (errorOut) *errorOut = "Invalid JPEG DHT class/id";
                    return std::nullopt;
                }
                const uint8_t* bits = seg + p;
                p += 16;
                size_t total = 0;
                for (int i = 0; i < 16; ++i) total += bits[i];
                if (p + total > segPayload)
                {
                    if (errorOut) *errorOut = "Truncated JPEG DHT values";
                    return std::nullopt;
                }
                auto& tbl = (cls == 0) ? dcHuff[static_cast<size_t> (tid)] : acHuff[static_cast<size_t> (tid)];
                if (! tbl.build (bits, seg + p, total))
                {
                    if (errorOut) *errorOut = "Failed building JPEG Huffman table";
                    return std::nullopt;
                }
                p += total;
            }
        }
        else if (marker == 0xddu) // DRI
        {
            if (segPayload >= 2)
                restartInterval = ByteOrder::readBE16 (seg);
        }
        else if (marker == 0xc0u) // SOF0 (Baseline DCT)
        {
            if (segPayload < 6)
            {
                if (errorOut) *errorOut = "Truncated JPEG SOF0";
                return std::nullopt;
            }
            const uint8_t precision = seg[0];
            height = ByteOrder::readBE16 (seg + 1);
            width  = ByteOrder::readBE16 (seg + 3);
            const uint8_t numComps = seg[5];
            if (precision != 8 || width <= 0 || height <= 0 || width > 16384 || height > 16384
                || static_cast<uint64_t> (width) * static_cast<uint64_t> (height) > 33554432ULL
                || (numComps != 1 && numComps != 3) || segPayload < static_cast<size_t> (6 + numComps * 3))
            {
                if (errorOut) *errorOut = "Unsupported JPEG SOF0 parameters";
                return std::nullopt;
            }
            comps.clear();
            maxH = maxV = 1;
            for (int i = 0; i < numComps; ++i)
            {
                Comp c;
                c.id = seg[6 + i * 3];
                c.hSamp = seg[7 + i * 3] >> 4;
                c.vSamp = seg[7 + i * 3] & 0x0f;
                c.qId   = seg[8 + i * 3];
                if (c.hSamp < 1 || c.hSamp > 4 || c.vSamp < 1 || c.vSamp > 4 || c.qId >= 4)
                {
                    if (errorOut) *errorOut = "Invalid JPEG component sampling factors";
                    return std::nullopt;
                }
                maxH = max (maxH, c.hSamp);
                maxV = max (maxV, c.vSamp);
                comps.push_back (c);
            }
            seenSof = true;
        }
        else if (marker == 0xc2u) // SOF2 (Progressive)
        {
            if (errorOut) *errorOut = "Progressive JPEG (SOF2) not supported by baseline decoder";
            return std::nullopt;
        }
        else if (marker == 0xdau) // SOS
        {
            if (! seenSof || segPayload < 1)
            {
                if (errorOut) *errorOut = "JPEG SOS before SOF0";
                return std::nullopt;
            }
            const uint8_t ns = seg[0];
            if (ns != comps.size() || segPayload < static_cast<size_t> (1 + ns * 2 + 3))
            {
                if (errorOut) *errorOut = "Invalid JPEG SOS header";
                return std::nullopt;
            }
            for (int i = 0; i < ns; ++i)
            {
                const uint8_t cid = seg[1 + i * 2];
                const uint8_t tdta = seg[2 + i * 2];
                for (auto& c : comps)
                {
                    if (c.id == cid)
                    {
                        c.dcId = tdta >> 4;
                        c.acId = tdta & 0x0f;
                    }
                }
            }
            sosDataPos = pos;
            seenSos = true;
            break;
        }
    }

    if (! seenSof || ! seenSos)
    {
        if (errorOut) *errorOut = "Incomplete JPEG stream";
        return std::nullopt;
    }

    for (const auto& c : comps)
    {
        if (! qvalid[c.qId] || c.dcId >= 4 || c.acId >= 4 || ! dcHuff[c.dcId].valid || ! acHuff[c.acId].valid)
        {
            if (errorOut) *errorOut = "Missing JPEG quantization or Huffman table";
            return std::nullopt;
        }
    }

    const int mcuW = maxH * 8;
    const int mcuH = maxV * 8;
    const int mcusX = (width  + mcuW - 1) / mcuW;
    const int mcusY = (height + mcuH - 1) / mcuH;

    // Each baseline DCT MCU encodes at least 1 Huffman DC symbol (>= 1 bit per component).
    // Reject truncated/forged headers claiming millions of MCUs before allocating the RGBA buffer.
    const uint64_t totalMcus = static_cast<uint64_t> (mcusX) * static_cast<uint64_t> (mcusY);
    const uint64_t scanBytes = (sosDataPos <= jpegBytes.size()) ? static_cast<uint64_t> (jpegBytes.size() - sosDataPos) : 0ULL;
    if (totalMcus == 0 || totalMcus > scanBytes * 8ULL + 16ULL)
    {
        if (errorOut) *errorOut = "Truncated JPEG scan data for declared image dimensions";
        return std::nullopt;
    }

    ImageBuffer out;
    out.width  = width;
    out.height = height;
    out.rgba.assign (static_cast<size_t> (width) * static_cast<size_t> (height) * 4u, 255);

    JpegBitReader br (jpegBytes, sosDataPos);
    int mcuCount = 0;

    // Scratch buffers for one MCU per component (up to 4x4 blocks * 64 pixels)
    std::vector<uint8_t> compPixels[3];
    for (size_t ci = 0; ci < comps.size(); ++ci)
        compPixels[ci].resize (static_cast<size_t> (comps[ci].hSamp * 8 * comps[ci].vSamp * 8));

    for (int my = 0; my < mcusY; ++my)
    {
        for (int mx = 0; mx < mcusX; ++mx)
        {
            if (restartInterval > 0 && mcuCount > 0 && (mcuCount % restartInterval) == 0)
            {
                br.skipRestartMarker();
                for (auto& c : comps) c.dcPred = 0;
            }
            ++mcuCount;

            for (size_t ci = 0; ci < comps.size(); ++ci)
            {
                auto& c = comps[ci];
                const auto& qt = qtables[c.qId];
                const int compW = c.hSamp * 8;

                for (int by = 0; by < c.vSamp; ++by)
                {
                    for (int bx = 0; bx < c.hSamp; ++bx)
                    {
                        float block[64] {};

                        // DC
                        uint8_t dcCat = 0;
                        if (! br.decodeHuff (dcHuff[c.dcId], dcCat))
                        {
                            if (errorOut) *errorOut = "Failed decoding JPEG DC symbol";
                            return std::nullopt;
                        }
                        int dcVal = 0;
                        if (dcCat > 0)
                        {
                            if (dcCat > 11 || ! br.readBits (dcCat, dcVal))
                            {
                                if (errorOut) *errorOut = "Failed decoding JPEG DC bits";
                                return std::nullopt;
                            }
                            dcVal = extendSign (dcVal, dcCat);
                        }
                        c.dcPred += dcVal;
                        block[0] = static_cast<float> (c.dcPred * qt[0]);

                        // AC
                        for (int k = 1; k < 64; )
                        {
                            uint8_t sym = 0;
                            if (! br.decodeHuff (acHuff[c.acId], sym))
                            {
                                if (errorOut) *errorOut = "Failed decoding JPEG AC symbol";
                                return std::nullopt;
                            }
                            if (sym == 0x00u)
                                break; // EOB
                            const int run = sym >> 4;
                            const int cat = sym & 0x0f;
                            k += run;
                            if (k >= 64)
                                break;
                            if (cat > 0)
                            {
                                int acVal = 0;
                                if (cat > 11 || ! br.readBits (cat, acVal))
                                {
                                    if (errorOut) *errorOut = "Failed decoding JPEG AC bits";
                                    return std::nullopt;
                                }
                                acVal = extendSign (acVal, cat);
                                block[kZigZag[k]] = static_cast<float> (acVal * qt[static_cast<size_t> (k)]);
                            }
                            ++k;
                        }

                        uint8_t spatial[64] {};
                        idct8x8 (block, spatial);
                        for (int py = 0; py < 8; ++py)
                        {
                            std::memcpy (compPixels[ci].data() + static_cast<size_t> ((by * 8 + py) * compW + bx * 8),
                                         spatial + py * 8, 8);
                        }
                    }
                }
            }

            // Convert MCU to RGBA output
            for (int py = 0; py < mcuH; ++py)
            {
                const int imgY = my * mcuH + py;
                if (imgY >= height) break;

                for (int px = 0; px < mcuW; ++px)
                {
                    const int imgX = mx * mcuW + px;
                    if (imgX >= width) break;

                    uint8_t* dst = out.rgba.data() + static_cast<size_t> (imgY * width + imgX) * 4u;
                    if (comps.size() == 1)
                    {
                        const uint8_t yv = compPixels[0][static_cast<size_t> (py * (comps[0].hSamp * 8) + px)];
                        dst[0] = yv; dst[1] = yv; dst[2] = yv; dst[3] = 255;
                    }
                    else
                    {
                        auto sample = [&] (size_t ci) noexcept -> int {
                            const int sx = (px * comps[ci].hSamp) / maxH;
                            const int sy = (py * comps[ci].vSamp) / maxV;
                            return compPixels[ci][static_cast<size_t> (sy * (comps[ci].hSamp * 8) + sx)];
                        };
                        const double Y  = sample (0);
                        const double Cb = sample (1) - 128.0;
                        const double Cr = sample (2) - 128.0;
                        dst[0] = clampByte (static_cast<int> (std::lround (Y + 1.402 * Cr)));
                        dst[1] = clampByte (static_cast<int> (std::lround (Y - 0.344136 * Cb - 0.714136 * Cr)));
                        dst[2] = clampByte (static_cast<int> (std::lround (Y + 1.772 * Cb)));
                        dst[3] = 255;
                    }
                }
            }
        }
    }

    return out;
}

std::vector<uint8_t> encodeJpeg (const ImageBuffer& img, int quality)
{
    if (! img.isValid())
        return {};

    const int q = clamp (1, 100, quality);
    const int scale = (q < 50) ? (5000 / q) : (200 - q * 2);

    uint8_t qLum[64] {}, qChr[64] {};
    for (int i = 0; i < 64; ++i)
    {
        qLum[i] = static_cast<uint8_t> (clamp (1, 255, (static_cast<int> (kStdLumQuant[kZigZag[i]]) * scale + 50) / 100));
        qChr[i] = static_cast<uint8_t> (clamp (1, 255, (static_cast<int> (kStdChrQuant[kZigZag[i]]) * scale + 50) / 100));
    }

    JpegHuffEnc dcLum, dcChr, acLum, acChr;
    dcLum.build (kDcLumBits, kDcLumVals);
    dcChr.build (kDcChrBits, kDcChrVals);
    acLum.build (kAcLumBits, kAcLumVals);
    acChr.build (kAcChrBits, kAcChrVals);

    std::vector<uint8_t> out;
    out.reserve (static_cast<size_t> (img.width * img.height) / 2 + 1024);

    auto pushBE16 = [&out] (uint16_t v) {
        out.push_back (static_cast<uint8_t> (v >> 8));
        out.push_back (static_cast<uint8_t> (v & 0xffu));
    };

    // SOI + JFIF APP0
    out.push_back (0xffu); out.push_back (0xd8u);
    static constexpr uint8_t kApp0[] = {
        0xff, 0xe0, 0x00, 0x10, 'J','F','I','F', 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
    };
    out.insert (out.end(), kApp0, kApp0 + sizeof (kApp0));

    // DQT (0 = Lum, 1 = Chr)
    auto writeDqt = [&] (uint8_t id, const uint8_t table[64]) {
        out.push_back (0xffu); out.push_back (0xdbu);
        pushBE16 (67);
        out.push_back (id);
        out.insert (out.end(), table, table + 64);
    };
    writeDqt (0, qLum);
    writeDqt (1, qChr);

    // SOF0 (8-bit, 3 components 4:4:4)
    out.push_back (0xffu); out.push_back (0xc0u);
    pushBE16 (17);
    out.push_back (8);
    pushBE16 (static_cast<uint16_t> (img.height));
    pushBE16 (static_cast<uint16_t> (img.width));
    out.push_back (3);
    out.push_back (1); out.push_back (0x11u); out.push_back (0);
    out.push_back (2); out.push_back (0x11u); out.push_back (1);
    out.push_back (3); out.push_back (0x11u); out.push_back (1);

    // DHT
    auto writeDht = [&] (uint8_t tcTh, const uint8_t bits[16], const uint8_t* vals, size_t count) {
        out.push_back (0xffu); out.push_back (0xc4u);
        pushBE16 (static_cast<uint16_t> (2 + 1 + 16 + count));
        out.push_back (tcTh);
        out.insert (out.end(), bits, bits + 16);
        out.insert (out.end(), vals, vals + count);
    };
    writeDht (0x00u, kDcLumBits, kDcLumVals, sizeof (kDcLumVals));
    writeDht (0x10u, kAcLumBits, kAcLumVals, sizeof (kAcLumVals));
    writeDht (0x01u, kDcChrBits, kDcChrVals, sizeof (kDcChrVals));
    writeDht (0x11u, kAcChrBits, kAcChrVals, sizeof (kAcChrVals));

    // SOS
    out.push_back (0xffu); out.push_back (0xdau);
    pushBE16 (12);
    out.push_back (3);
    out.push_back (1); out.push_back (0x00u);
    out.push_back (2); out.push_back (0x11u);
    out.push_back (3); out.push_back (0x11u);
    out.push_back (0); out.push_back (63); out.push_back (0);

    JpegBitWriter bw (out);
    int prevY = 0, prevCb = 0, prevCr = 0;

    for (int by = 0; by < img.height; by += 8)
    {
        for (int bx = 0; bx < img.width; bx += 8)
        {
            double yBlk[64] {}, cbBlk[64] {}, crBlk[64] {};
            for (int py = 0; py < 8; ++py)
            {
                const int sy = min (img.height - 1, by + py);
                for (int px = 0; px < 8; ++px)
                {
                    const int sx = min (img.width - 1, bx + px);
                    const uint8_t* p = img.rgba.data() + static_cast<size_t> (sy * img.width + sx) * 4u;
                    const double r = p[0], g = p[1], b = p[2];
                    yBlk[py * 8 + px]  =  0.299 * r + 0.587 * g + 0.114 * b - 128.0;
                    cbBlk[py * 8 + px] = -0.168736 * r - 0.331264 * g + 0.5 * b;
                    crBlk[py * 8 + px] =  0.5 * r - 0.418688 * g - 0.081312 * b;
                }
            }
            encodeBlock (bw, yBlk,  qLum, dcLum, acLum, prevY);
            encodeBlock (bw, cbBlk, qChr, dcChr, acChr, prevCb);
            encodeBlock (bw, crBlk, qChr, dcChr, acChr, prevCr);
        }
    }

    bw.flush();
    // EOI
    out.push_back (0xffu); out.push_back (0xd9u);
    return out;
}
}
