#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace tq
{
namespace
{
    // RFC 9639 CRC-8 (poly 0x07) & CRC-16 (poly 0x8005)
    uint8_t flacCrc8 (const uint8_t* data, size_t len) noexcept
    {
        uint8_t crc = 0;
        for (size_t i = 0; i < len; ++i)
        {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc & 0x80u) ? static_cast<uint8_t> ((crc << 1) ^ 0x07u) : static_cast<uint8_t> (crc << 1);
        }
        return crc;
    }

    uint16_t flacCrc16 (const uint8_t* data, size_t len) noexcept
    {
        uint16_t crc = 0;
        for (size_t i = 0; i < len; ++i)
        {
            crc ^= static_cast<uint16_t> (data[i]) << 8;
            for (int b = 0; b < 8; ++b)
                crc = (crc & 0x8000u) ? static_cast<uint16_t> ((crc << 1) ^ 0x8005u) : static_cast<uint16_t> (crc << 1);
        }
        return crc;
    }

    // MSB-first bit reader for FLAC
    class FlacBitReader
    {
    public:
        FlacBitReader (const uint8_t* ptr, size_t len, size_t startByte = 0) noexcept
            : data (ptr), size (len), bytePos (startByte) {}

        [[nodiscard]] size_t byteOffset() const noexcept { return bytePos; }
        [[nodiscard]] bool eof() const noexcept { return bytePos >= size && bitsLeft == 0; }

        bool readBits (int count, uint32_t& out) noexcept
        {
            if (count == 0) { out = 0; return true; }
            uint32_t val = 0;
            while (count > 0)
            {
                if (bitsLeft == 0)
                {
                    if (bytePos >= size) return false;
                    bitBuf = data[bytePos++];
                    bitsLeft = 8;
                }
                const int take = min (count, bitsLeft);
                val = (val << take) | ((bitBuf >> (bitsLeft - take)) & ((1u << take) - 1u));
                bitsLeft -= take;
                count -= take;
            }
            out = val;
            return true;
        }

        bool readSignedBits (int count, int32_t& out) noexcept
        {
            uint32_t u = 0;
            if (! readBits (count, u)) return false;
            if (count > 0 && count < 32 && (u & (1u << (count - 1))) != 0)
                u |= (~0u << count);
            out = static_cast<int32_t> (u);
            return true;
        }

        bool readUnary (uint32_t& countOut) noexcept
        {
            uint32_t zeros = 0;
            while (true)
            {
                if (bitsLeft == 0)
                {
                    if (bytePos >= size) return false;
                    bitBuf = data[bytePos++];
                    bitsLeft = 8;
                }
                const int bit = (bitBuf >> (--bitsLeft)) & 1;
                if (bit == 1)
                {
                    countOut = zeros;
                    return true;
                }
                if (++zeros > 1000000u)
                    return false;
            }
        }

        bool readUtf8Uint64 (uint64_t& out) noexcept
        {
            alignToByte();
            if (bytePos >= size) return false;
            const uint8_t first = data[bytePos++];
            if ((first & 0x80u) == 0) { out = first; return true; }

            int extra = 0;
            uint64_t val = 0;
            if ((first & 0xe0u) == 0xc0u)      { extra = 1; val = first & 0x1fu; }
            else if ((first & 0xf0u) == 0xe0u) { extra = 2; val = first & 0x0fu; }
            else if ((first & 0xf8u) == 0xf0u) { extra = 3; val = first & 0x07u; }
            else if ((first & 0xfcu) == 0xf8u) { extra = 4; val = first & 0x03u; }
            else if ((first & 0xfeu) == 0xfcu) { extra = 5; val = first & 0x01u; }
            else if (first == 0xfeu)           { extra = 6; val = 0; }
            else return false;

            if (bytePos + static_cast<size_t> (extra) > size) return false;
            for (int i = 0; i < extra; ++i)
            {
                const uint8_t b = data[bytePos++];
                if ((b & 0xc0u) != 0x80u) return false;
                val = (val << 6) | (b & 0x3fu);
            }
            out = val;
            return true;
        }

        void alignToByte() noexcept { bitsLeft = 0; }

    private:
        const uint8_t* data = nullptr;
        size_t size = 0;
        size_t bytePos = 0;
        uint8_t bitBuf = 0;
        int bitsLeft = 0;
    };

    // MSB-first bit writer for FLAC
    class FlacBitWriter
    {
    public:
        void writeBits (uint32_t value, int count)
        {
            for (int i = count - 1; i >= 0; --i)
            {
                curByte = static_cast<uint8_t> ((curByte << 1) | ((value >> i) & 1u));
                if (++bitsUsed == 8)
                {
                    out.push_back (curByte);
                    curByte = 0;
                    bitsUsed = 0;
                }
            }
        }

        void writeSignedBits (int32_t value, int count)
        {
            const uint32_t mask = (count >= 32) ? 0xffffffffu : ((1u << count) - 1u);
            writeBits (static_cast<uint32_t> (value) & mask, count);
        }

        void writeUnary (uint32_t zeros)
        {
            while (zeros >= 32) { writeBits (0u, 32); zeros -= 32; }
            if (zeros > 0) writeBits (0u, static_cast<int> (zeros));
            writeBits (1u, 1);
        }

        void writeUtf8Uint64 (uint64_t v)
        {
            alignToByte();
            if (v < 0x80ull)
            {
                out.push_back (static_cast<uint8_t> (v));
            }
            else if (v < 0x800ull)
            {
                out.push_back (static_cast<uint8_t> (0xc0u | (v >> 6)));
                out.push_back (static_cast<uint8_t> (0x80u | (v & 0x3fu)));
            }
            else if (v < 0x10000ull)
            {
                out.push_back (static_cast<uint8_t> (0xe0u | (v >> 12)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 6) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | (v & 0x3fu)));
            }
            else if (v < 0x200000ull)
            {
                out.push_back (static_cast<uint8_t> (0xf0u | (v >> 18)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 12) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 6) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | (v & 0x3fu)));
            }
            else if (v < 0x4000000ull)
            {
                out.push_back (static_cast<uint8_t> (0xf8u | (v >> 24)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 18) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 12) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 6) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | (v & 0x3fu)));
            }
            else
            {
                out.push_back (static_cast<uint8_t> (0xfcu | (v >> 30)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 24) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 18) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 12) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | ((v >> 6) & 0x3fu)));
                out.push_back (static_cast<uint8_t> (0x80u | (v & 0x3fu)));
            }
        }

        void alignToByte()
        {
            if (bitsUsed > 0)
            {
                curByte = static_cast<uint8_t> (curByte << (8 - bitsUsed));
                out.push_back (curByte);
                curByte = 0;
                bitsUsed = 0;
            }
        }

        std::vector<uint8_t> out;

    private:
        uint8_t curByte = 0;
        int bitsUsed = 0;
    };

    bool decodeResidual (FlacBitReader& br, int blockSize, int predictorOrder, int32_t* outSamples)
    {
        uint32_t method = 0;
        if (! br.readBits (2, method) || method > 1)
            return false;

        const int paramBits = (method == 0) ? 4 : 5;
        const uint32_t escapeCode = (method == 0) ? 15u : 31u;

        uint32_t partOrder = 0;
        if (! br.readBits (4, partOrder))
            return false;

        const int numPartitions = 1 << partOrder;
        if (numPartitions > blockSize || (blockSize % numPartitions) != 0)
            return false;

        const int partBaseSamples = blockSize >> partOrder;
        int outIdx = predictorOrder;

        for (int p = 0; p < numPartitions; ++p)
        {
            const int count = (p == 0) ? (partBaseSamples - predictorOrder) : partBaseSamples;
            if (count < 0 || outIdx + count > blockSize)
                return false;

            uint32_t riceParam = 0;
            if (! br.readBits (paramBits, riceParam))
                return false;

            if (riceParam == escapeCode)
            {
                uint32_t rawBits = 0;
                if (! br.readBits (5, rawBits))
                    return false;
                for (int i = 0; i < count; ++i)
                {
                    int32_t val = 0;
                    if (! br.readSignedBits (static_cast<int> (rawBits), val))
                        return false;
                    outSamples[outIdx++] = val;
                }
            }
            else
            {
                for (int i = 0; i < count; ++i)
                {
                    uint32_t q = 0, r = 0;
                    if (! br.readUnary (q)) return false;
                    if (riceParam > 0 && ! br.readBits (static_cast<int> (riceParam), r)) return false;
                    const uint32_t folded = (q << riceParam) | r;
                    const uint32_t half = folded >> 1;
                    const int32_t val = static_cast<int32_t> ((folded & 1u) ? (~half) : half);
                    outSamples[outIdx++] = val;
                }
            }
        }
        return true;
    }

    bool decodeSubframe (FlacBitReader& br, int blockSize, int bps, int32_t* outSamples)
    {
        uint32_t padZero = 0, typeCode = 0, wastedFlag = 0;
        if (! br.readBits (1, padZero) || padZero != 0
            || ! br.readBits (6, typeCode)
            || ! br.readBits (1, wastedFlag))
            return false;

        int wastedBits = 0;
        if (wastedFlag != 0)
        {
            uint32_t zeros = 0;
            if (! br.readUnary (zeros))
                return false;
            wastedBits = static_cast<int> (zeros) + 1;
            bps -= wastedBits;
            if (bps <= 0)
                return false;
        }

        if (typeCode == 0) // CONSTANT
        {
            int32_t val = 0;
            if (! br.readSignedBits (bps, val))
                return false;
            std::fill (outSamples, outSamples + blockSize, val);
        }
        else if (typeCode == 1) // VERBATIM
        {
            for (int i = 0; i < blockSize; ++i)
                if (! br.readSignedBits (bps, outSamples[i]))
                    return false;
        }
        else if (typeCode >= 8 && typeCode <= 12) // FIXED
        {
            const int order = static_cast<int> (typeCode - 8);
            if (order > blockSize)
                return false;
            for (int i = 0; i < order; ++i)
                if (! br.readSignedBits (bps, outSamples[i]))
                    return false;
            if (! decodeResidual (br, blockSize, order, outSamples))
                return false;

            for (int i = order; i < blockSize; ++i)
            {
                int64_t pred = 0;
                switch (order)
                {
                    case 0: pred = 0; break;
                    case 1: pred = outSamples[i - 1]; break;
                    case 2: pred = 2LL * outSamples[i - 1] - outSamples[i - 2]; break;
                    case 3: pred = 3LL * outSamples[i - 1] - 3LL * outSamples[i - 2] + outSamples[i - 3]; break;
                    case 4: pred = 4LL * outSamples[i - 1] - 6LL * outSamples[i - 2] + 4LL * outSamples[i - 3] - outSamples[i - 4]; break;
                    default: break;
                }
                outSamples[i] = static_cast<int32_t> (pred + outSamples[i]);
            }
        }
        else if (typeCode >= 32 && typeCode <= 63) // LPC
        {
            const int order = static_cast<int> (typeCode - 31);
            if (order > blockSize)
                return false;
            for (int i = 0; i < order; ++i)
                if (! br.readSignedBits (bps, outSamples[i]))
                    return false;

            uint32_t precMinus1 = 0;
            int32_t shift = 0;
            if (! br.readBits (4, precMinus1) || precMinus1 == 15 || ! br.readSignedBits (5, shift))
                return false;
            if (shift < 0)
                return false;

            const int prec = static_cast<int> (precMinus1) + 1;
            int32_t coeffs[32] {};
            for (int i = 0; i < order; ++i)
                if (! br.readSignedBits (prec, coeffs[i]))
                    return false;

            if (! decodeResidual (br, blockSize, order, outSamples))
                return false;

            for (int i = order; i < blockSize; ++i)
            {
                int64_t sum = 0;
                for (int j = 0; j < order; ++j)
                    sum += static_cast<int64_t> (coeffs[j]) * static_cast<int64_t> (outSamples[i - 1 - j]);
                outSamples[i] = static_cast<int32_t> ((sum >> shift) + outSamples[i]);
            }
        }
        else
        {
            return false;
        }

        if (wastedBits > 0)
        {
            if (wastedBits >= 32)
                return false;
            for (int i = 0; i < blockSize; ++i)
                outSamples[i] = static_cast<int32_t> (static_cast<uint32_t> (outSamples[i]) << wastedBits);
        }

        return true;
    }

    class FlacReader final : public AudioFileReader
    {
    public:
        AudioBuffer<float> decoded;

        bool readSamples (float* const* destChannels, int numDestChannels,
                          int destStartSample, int64_t startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0)
                return true;

            for (int ch = 0; ch < numDestChannels; ++ch)
                if (destChannels[ch])
                    std::memset (destChannels[ch] + destStartSample, 0, static_cast<size_t> (numSamples) * sizeof (float));

            if (startSampleInFile >= lengthInSamples)
                return true;

            int64_t srcStart = startSampleInFile;
            int dstOff = destStartSample;
            int count = numSamples;
            if (srcStart < 0)
            {
                const int64_t skip = min (static_cast<int64_t> (count), -srcStart);
                dstOff += static_cast<int> (skip);
                count  -= static_cast<int> (skip);
                srcStart = 0;
            }
            if (count <= 0 || srcStart >= lengthInSamples)
                return true;

            count = static_cast<int> (min (static_cast<int64_t> (count), lengthInSamples - srcStart));
            const int copyCh = min (numDestChannels, decoded.getNumChannels());

            for (int ch = 0; ch < copyCh; ++ch)
                if (destChannels[ch])
                    std::memcpy (destChannels[ch] + dstOff,
                                 decoded.getReadPointer (ch, static_cast<int> (srcStart)),
                                 static_cast<size_t> (count) * sizeof (float));

            if (decoded.getNumChannels() == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                std::memcpy (destChannels[1] + dstOff, destChannels[0] + dstOff, static_cast<size_t> (count) * sizeof (float));

            return true;
        }
    };

    // Simple RFC 9639 FLAC writer (fixed predictors 0..4 + optimal Rice coding + mid-side stereo)
    class FlacWriter final : public AudioFileWriter
    {
    public:
        std::ofstream out;
        uint32_t frameNumber = 0;
        uint64_t totalSamplesWritten = 0;
        uint32_t minBlock = 4096, maxBlock = 4096;
        uint32_t minFrame = 0xffffffu, maxFrame = 0;
        std::vector<std::vector<int32_t>> pending;
        bool finalized = false;

        static constexpr int kBlockSize = 4096;

        ~FlacWriter() override { finalize(); }

        static uint64_t estimateRiceBits (const int32_t* res, int start, int count, int k) noexcept
        {
            uint64_t bits = 0;
            for (int i = start; i < count; ++i)
            {
                const int32_t v = res[i];
                const uint32_t folded = (v < 0) ? static_cast<uint32_t> (-2 * v - 1) : static_cast<uint32_t> (2 * v);
                bits += (folded >> k) + 1u + static_cast<uint32_t> (k);
            }
            return bits;
        }

        static void encodeSubframe (FlacBitWriter& bw, const int32_t* samples, int blockSize, int bps)
        {
            // Check CONSTANT
            bool isConst = true;
            for (int i = 1; i < blockSize; ++i)
                if (samples[i] != samples[0]) { isConst = false; break; }

            if (isConst)
            {
                bw.writeBits (0u, 1);
                bw.writeBits (0u, 6);
                bw.writeBits (0u, 1);
                bw.writeSignedBits (samples[0], bps);
                return;
            }

            // Evaluate FIXED orders 0..4 and pick lowest bit-cost (or VERBATIM if cheaper)
            std::vector<int32_t> bestRes (static_cast<size_t> (blockSize));
            std::vector<int32_t> curRes (static_cast<size_t> (blockSize));
            int bestOrder = -1;
            int bestK = 0;
            uint64_t bestBits = static_cast<uint64_t> (blockSize) * static_cast<uint64_t> (bps);

            for (int order = 0; order <= min (4, blockSize - 1); ++order)
            {
                uint64_t absSum = 0;
                bool overflow = false;
                for (int i = order; i < blockSize; ++i)
                {
                    int64_t pred = 0;
                    switch (order)
                    {
                        case 0: pred = 0; break;
                        case 1: pred = samples[i - 1]; break;
                        case 2: pred = 2LL * samples[i - 1] - samples[i - 2]; break;
                        case 3: pred = 3LL * samples[i - 1] - 3LL * samples[i - 2] + samples[i - 3]; break;
                        case 4: pred = 4LL * samples[i - 1] - 6LL * samples[i - 2] + 4LL * samples[i - 3] - samples[i - 4]; break;
                        default: break;
                    }
                    const int64_t r = static_cast<int64_t> (samples[i]) - pred;
                    if (r < -0x3fffffffLL || r > 0x3fffffffLL) { overflow = true; break; }
                    curRes[static_cast<size_t> (i)] = static_cast<int32_t> (r);
                    absSum += static_cast<uint64_t> (r < 0 ? -r : r);
                }
                if (overflow) continue;

                const double mean = static_cast<double> (absSum) / static_cast<double> (max (1, blockSize - order));
                const int approxK = clamp (0, 28, mean > 1.0 ? static_cast<int> (std::floor (std::log2 (mean))) : 0);

                for (int k = max (0, approxK - 1); k <= min (30, approxK + 2); ++k)
                {
                    const uint64_t total = static_cast<uint64_t> (order * bps) + 16u + estimateRiceBits (curRes.data(), order, blockSize, k);
                    if (total < bestBits)
                    {
                        bestBits = total;
                        bestOrder = order;
                        bestK = k;
                        bestRes = curRes;
                    }
                }
            }

            if (bestOrder < 0)
            {
                // VERBATIM
                bw.writeBits (0u, 1);
                bw.writeBits (1u, 6);
                bw.writeBits (0u, 1);
                for (int i = 0; i < blockSize; ++i)
                    bw.writeSignedBits (samples[i], bps);
                return;
            }

            bw.writeBits (0u, 1);
            bw.writeBits (static_cast<uint32_t> (8 + bestOrder), 6);
            bw.writeBits (0u, 1);
            for (int i = 0; i < bestOrder; ++i)
                bw.writeSignedBits (samples[i], bps);

            const bool useRice2 = (bestK >= 15);
            bw.writeBits (useRice2 ? 1u : 0u, 2);
            bw.writeBits (0u, 4);   // single partition (order 0)
            bw.writeBits (static_cast<uint32_t> (bestK), useRice2 ? 5 : 4);

            const uint32_t mask = (bestK > 0) ? ((1u << bestK) - 1u) : 0u;
            for (int i = bestOrder; i < blockSize; ++i)
            {
                const int32_t v = bestRes[static_cast<size_t> (i)];
                const uint32_t folded = (v < 0) ? static_cast<uint32_t> (-2 * v - 1) : static_cast<uint32_t> (2 * v);
                bw.writeUnary (folded >> bestK);
                if (bestK > 0)
                    bw.writeBits (folded & mask, bestK);
            }
        }

        bool flushFrame (int count)
        {
            if (count <= 0) return true;

            FlacBitWriter bw;
            bw.writeBits (0x3ffeu, 14);   // sync code
            bw.writeBits (0u, 1);         // reserved
            bw.writeBits (0u, 1);         // fixed block size

            // Block size code
            uint32_t bsCode = 7;
            if (count == 4096) bsCode = 12;
            else if (count <= 256) bsCode = 6;
            bw.writeBits (bsCode, 4);

            // Sample rate code (0 = read from STREAMINFO)
            bw.writeBits (0u, 4);

            // Channel assignment: stereo mid-side (10) if 2ch, else independent (numChannels - 1)
            const bool useMidSide = (numChannels == 2);
            bw.writeBits (useMidSide ? 10u : static_cast<uint32_t> (numChannels - 1), 4);

            // Sample size code
            uint32_t ssCode = 0;
            if (bitsPerSample == 8)       ssCode = 1;
            else if (bitsPerSample == 16) ssCode = 4;
            else if (bitsPerSample == 24) ssCode = 6;
            bw.writeBits (ssCode, 3);
            bw.writeBits (0u, 1);

            bw.writeUtf8Uint64 (frameNumber++);

            if (bsCode == 6)
                bw.writeBits (static_cast<uint32_t> (count - 1), 8);
            else if (bsCode == 7)
                bw.writeBits (static_cast<uint32_t> (count - 1), 16);

            bw.alignToByte();
            const uint8_t crc8 = flacCrc8 (bw.out.data(), bw.out.size());
            bw.out.push_back (crc8);

            if (useMidSide)
            {
                std::vector<int32_t> mid (static_cast<size_t> (count)), side (static_cast<size_t> (count));
                for (int i = 0; i < count; ++i)
                {
                    const int32_t l = pending[0][static_cast<size_t> (i)];
                    const int32_t r = pending[1][static_cast<size_t> (i)];
                    mid[static_cast<size_t> (i)]  = (l + r) >> 1;
                    side[static_cast<size_t> (i)] = l - r;
                }
                encodeSubframe (bw, mid.data(), count, bitsPerSample);
                encodeSubframe (bw, side.data(), count, bitsPerSample + 1);
            }
            else
            {
                for (int ch = 0; ch < numChannels; ++ch)
                    encodeSubframe (bw, pending[static_cast<size_t> (ch)].data(), count, bitsPerSample);
            }

            bw.alignToByte();
            const uint16_t crc16 = flacCrc16 (bw.out.data(), bw.out.size());
            bw.out.push_back (static_cast<uint8_t> (crc16 >> 8));
            bw.out.push_back (static_cast<uint8_t> (crc16 & 0xffu));

            out.write (reinterpret_cast<const char*> (bw.out.data()), static_cast<std::streamsize> (bw.out.size()));
            if (! out)
                return false;

            const uint32_t frameBytes = static_cast<uint32_t> (bw.out.size());
            minFrame = min (minFrame, frameBytes);
            maxFrame = max (maxFrame, frameBytes);
            minBlock = min (minBlock, static_cast<uint32_t> (count));
            maxBlock = max (maxBlock, static_cast<uint32_t> (count));
            totalSamplesWritten += static_cast<uint64_t> (count);
            return true;
        }

        bool write (const float* const* channels, int numSamples) override
        {
            if (! out || numSamples <= 0)
                return static_cast<bool> (out);

            const double scale = static_cast<double> (1LL << (bitsPerSample - 1));
            const int32_t lo = -(1 << (bitsPerSample - 1));
            const int32_t hi =  (1 << (bitsPerSample - 1)) - 1;

            for (int i = 0; i < numSamples; ++i)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const double s = channels[ch] ? static_cast<double> (channels[ch][i]) : 0.0;
                    const int32_t q = static_cast<int32_t> (clamp (static_cast<int64_t> (lo), static_cast<int64_t> (hi),
                                                                   static_cast<int64_t> (std::llround (s * scale))));
                    pending[static_cast<size_t> (ch)].push_back (q);
                }

                if (static_cast<int> (pending[0].size()) == kBlockSize)
                {
                    if (! flushFrame (kBlockSize))
                        return false;
                    for (auto& chVec : pending)
                        chVec.clear();
                }
            }
            return true;
        }

        bool finalize() override
        {
            if (finalized || ! out)
                return true;
            finalized = true;

            if (! pending.empty() && ! pending[0].empty())
            {
                flushFrame (static_cast<int> (pending[0].size()));
                for (auto& chVec : pending)
                    chVec.clear();
            }

            if (totalSamplesWritten == 0)
                minBlock = maxBlock = minFrame = maxFrame = 0;

            // Patch STREAMINFO (starts at byte 8, length 34 bytes)
            uint8_t info[34] {};
            ByteOrder::writeBE16 (info + 0, static_cast<uint16_t> (minBlock));
            ByteOrder::writeBE16 (info + 2, static_cast<uint16_t> (maxBlock));
            info[4] = static_cast<uint8_t> ((minFrame >> 16) & 0xffu);
            info[5] = static_cast<uint8_t> ((minFrame >> 8) & 0xffu);
            info[6] = static_cast<uint8_t> (minFrame & 0xffu);
            info[7] = static_cast<uint8_t> ((maxFrame >> 16) & 0xffu);
            info[8] = static_cast<uint8_t> ((maxFrame >> 8) & 0xffu);
            info[9] = static_cast<uint8_t> (maxFrame & 0xffu);

            const uint32_t sr = static_cast<uint32_t> (std::lround (sampleRate));
            const uint64_t packed = (static_cast<uint64_t> (sr & 0xfffffu) << 44)
                                  | (static_cast<uint64_t> ((numChannels - 1) & 7u) << 41)
                                  | (static_cast<uint64_t> ((bitsPerSample - 1) & 31u) << 36)
                                  | (totalSamplesWritten & 0xfffffffffull);
            for (int i = 0; i < 8; ++i)
                info[10 + i] = static_cast<uint8_t> ((packed >> (56 - i * 8)) & 0xffu);

            out.seekp (8, std::ios::beg);
            out.write (reinterpret_cast<const char*> (info), 34);
            out.flush();
            return static_cast<bool> (out);
        }
    };

    class FlacCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "FLAC file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".flac" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 16, 24 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return true; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            if (bytes.size() < 42 || std::memcmp (bytes.data(), "fLaC", 4) != 0)
                return nullptr;

            size_t pos = 4;
            bool lastMeta = false;
            bool hasStreamInfo = false;
            int streamSr = 0, streamCh = 0, streamBps = 0;
            uint64_t totalSamples = 0;
            MetadataMap meta;

            while (! lastMeta && pos + 4 <= bytes.size())
            {
                const uint8_t hdr = bytes[pos];
                lastMeta = (hdr & 0x80u) != 0;
                const uint8_t type = hdr & 0x7fu;
                const uint32_t len = (static_cast<uint32_t> (bytes[pos + 1]) << 16)
                                   | (static_cast<uint32_t> (bytes[pos + 2]) << 8)
                                   | static_cast<uint32_t> (bytes[pos + 3]);
                pos += 4;
                if (static_cast<size_t> (len) > bytes.size() - pos)
                    return nullptr;

                if (type == 0 && len >= 34) // STREAMINFO
                {
                    const uint8_t* p = bytes.data() + pos;
                    uint64_t packed = 0;
                    for (int i = 0; i < 8; ++i)
                        packed = (packed << 8) | p[10 + i];
                    streamSr     = static_cast<int> ((packed >> 44) & 0xfffffu);
                    streamCh     = static_cast<int> (((packed >> 41) & 7u) + 1u);
                    streamBps    = static_cast<int> (((packed >> 36) & 31u) + 1u);
                    totalSamples = packed & 0xfffffffffull;
                    hasStreamInfo = true;
                }
                else if (type == 4 && len >= 8) // VORBIS_COMMENT
                {
                    const uint8_t* p = bytes.data() + pos;
                    const uint32_t vendorLen = ByteOrder::readLE32 (p);
                    if (static_cast<size_t> (vendorLen) <= static_cast<size_t> (len) - 4u)
                    {
                        size_t vp = 4u + static_cast<size_t> (vendorLen);
                        if (vp + 4u <= static_cast<size_t> (len))
                        {
                            const uint32_t count = ByteOrder::readLE32 (p + vp);
                            vp += 4u;
                            for (uint32_t i = 0; i < count && vp + 4u <= static_cast<size_t> (len); ++i)
                            {
                                const uint32_t clen = ByteOrder::readLE32 (p + vp);
                                vp += 4u;
                                if (static_cast<size_t> (clen) > static_cast<size_t> (len) - vp) break;
                                std::string_view entry (reinterpret_cast<const char*> (p + vp), clen);
                                const size_t eq = entry.find ('=');
                                if (eq != std::string_view::npos)
                                    meta[std::string (entry.substr (0, eq))] = std::string (entry.substr (eq + 1));
                                vp += clen;
                            }
                        }
                    }
                }
                pos += len;
            }

            if (! hasStreamInfo || streamSr <= 0 || streamCh <= 0 || streamCh > 8 || streamBps < 4 || streamBps > 32)
                return nullptr;

            // Decode all frames
            std::vector<std::vector<float>> channels (static_cast<size_t> (streamCh));
            if (totalSamples > 0 && totalSamples < 200000000ull)
                for (auto& c : channels)
                    c.reserve (static_cast<size_t> (totalSamples));

            FlacBitReader br (bytes.data(), bytes.size(), pos);
            static constexpr int kSampleRates[12] = { 0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000 };
            static constexpr int kSampleSizes[8]  = { 0, 8, 12, 0, 16, 20, 24, 32 };

            std::vector<int32_t> subBuf[8];

            while (! br.eof())
            {
                br.alignToByte();
                const size_t frameStart = br.byteOffset();
                if (frameStart + 6 > bytes.size())
                    break;

                uint32_t sync = 0, res0 = 0, varBlock = 0, bsCode = 0, srCode = 0, chAssign = 0, ssCode = 0, res1 = 0;
                if (! br.readBits (14, sync) || sync != 0x3ffeu
                    || ! br.readBits (1, res0) || res0 != 0
                    || ! br.readBits (1, varBlock)
                    || ! br.readBits (4, bsCode)
                    || ! br.readBits (4, srCode)
                    || ! br.readBits (4, chAssign)
                    || ! br.readBits (3, ssCode)
                    || ! br.readBits (1, res1) || res1 != 0)
                    return nullptr;

                uint64_t frameOrSampleNum = 0;
                if (! br.readUtf8Uint64 (frameOrSampleNum))
                    return nullptr;

                int blockSize = 0;
                if (bsCode == 1)      blockSize = 192;
                else if (bsCode >= 2 && bsCode <= 5) blockSize = 576 << (bsCode - 2);
                else if (bsCode == 6) { uint32_t v = 0; if (! br.readBits (8, v)) return nullptr; blockSize = static_cast<int> (v) + 1; }
                else if (bsCode == 7) { uint32_t v = 0; if (! br.readBits (16, v)) return nullptr; blockSize = static_cast<int> (v) + 1; }
                else if (bsCode >= 8 && bsCode <= 15) blockSize = 256 << (bsCode - 8);
                else return nullptr;

                int frameSr = streamSr;
                if (srCode >= 1 && srCode <= 11) frameSr = kSampleRates[srCode];
                else if (srCode == 12) { uint32_t v = 0; if (! br.readBits (8, v)) return nullptr; frameSr = static_cast<int> (v) * 1000; }
                else if (srCode == 13) { uint32_t v = 0; if (! br.readBits (16, v)) return nullptr; frameSr = static_cast<int> (v); }
                else if (srCode == 14) { uint32_t v = 0; if (! br.readBits (16, v)) return nullptr; frameSr = static_cast<int> (v) * 10; }
                else if (srCode == 15) return nullptr;
                (void) frameSr;

                const int frameBps = (ssCode == 0) ? streamBps : kSampleSizes[ssCode];
                if (frameBps <= 0) return nullptr;

                const int frameCh = (chAssign < 8) ? static_cast<int> (chAssign + 1) : (chAssign <= 10 ? 2 : 0);
                if (frameCh != streamCh)
                    return nullptr;

                br.alignToByte();
                const size_t hdrLen = br.byteOffset() - frameStart;
                uint32_t storedCrc8 = 0;
                if (! br.readBits (8, storedCrc8) || static_cast<uint8_t> (storedCrc8) != flacCrc8 (bytes.data() + frameStart, hdrLen))
                    return nullptr;

                for (int ch = 0; ch < frameCh; ++ch)
                {
                    subBuf[ch].resize (static_cast<size_t> (blockSize));
                    int subBps = frameBps;
                    if ((chAssign == 8 && ch == 1) || (chAssign == 9 && ch == 0) || (chAssign == 10 && ch == 1))
                        ++subBps;
                    if (! decodeSubframe (br, blockSize, subBps, subBuf[ch].data()))
                        return nullptr;
                }

                // Undo stereo decorrelation (64-bit intermediates prevent signed 32-bit overflow
                // and negative left-shift UB on malformed/adversarial FLAC frames).
                if (chAssign == 8) // left-side
                {
                    for (int i = 0; i < blockSize; ++i)
                    {
                        const auto idx = static_cast<size_t> (i);
                        subBuf[1][idx] = static_cast<int32_t> (static_cast<int64_t> (subBuf[0][idx]) - static_cast<int64_t> (subBuf[1][idx]));
                    }
                }
                else if (chAssign == 9) // right-side
                {
                    for (int i = 0; i < blockSize; ++i)
                    {
                        const auto idx = static_cast<size_t> (i);
                        subBuf[0][idx] = static_cast<int32_t> (static_cast<int64_t> (subBuf[0][idx]) + static_cast<int64_t> (subBuf[1][idx]));
                    }
                }
                else if (chAssign == 10) // mid-side
                {
                    for (int i = 0; i < blockSize; ++i)
                    {
                        const auto idx = static_cast<size_t> (i);
                        const int64_t side = static_cast<int64_t> (subBuf[1][idx]);
                        const int64_t mid  = static_cast<int64_t> (subBuf[0][idx]) * 2LL + (side & 1LL);
                        subBuf[0][idx] = static_cast<int32_t> ((mid + side) >> 1);
                        subBuf[1][idx] = static_cast<int32_t> ((mid - side) >> 1);
                    }
                }

                br.alignToByte();
                const size_t bodyLen = br.byteOffset() - frameStart;
                uint32_t storedCrc16 = 0;
                if (! br.readBits (16, storedCrc16) || static_cast<uint16_t> (storedCrc16) != flacCrc16 (bytes.data() + frameStart, bodyLen))
                    return nullptr;

                const double invScale = 1.0 / static_cast<double> (1LL << (frameBps - 1));
                for (int ch = 0; ch < frameCh; ++ch)
                {
                    auto& dst = channels[static_cast<size_t> (ch)];
                    const size_t prevSz = dst.size();
                    dst.resize (prevSz + static_cast<size_t> (blockSize));
                    for (int i = 0; i < blockSize; ++i)
                        dst[prevSz + static_cast<size_t> (i)] = static_cast<float> (static_cast<double> (subBuf[ch][static_cast<size_t> (i)]) * invScale);
                }
            }

            auto reader = std::make_unique<FlacReader>();
            reader->formatName = "FLAC file";
            reader->sampleRate = static_cast<double> (streamSr);
            reader->numChannels = streamCh;
            reader->bitsPerSample = streamBps;
            reader->usesFloatingPointData = false;
            reader->metadata = std::move (meta);

            const int totalFrames = static_cast<int> (channels[0].size());
            reader->lengthInSamples = totalFrames;
            reader->decoded.setSize (streamCh, totalFrames);
            for (int ch = 0; ch < streamCh; ++ch)
                reader->decoded.copyFrom (ch, 0, channels[static_cast<size_t> (ch)].data(), totalFrames);

            return reader;
        }

        std::unique_ptr<AudioFileWriter> createFileWriter (const std::filesystem::path& path,
                                                           const AudioWriteOptions& opt) const override
        {
            if (opt.numChannels <= 0 || opt.numChannels > 8 || opt.sampleRate <= 0.0
                || (opt.bitsPerSample != 8 && opt.bitsPerSample != 16 && opt.bitsPerSample != 24))
                return nullptr;

            auto w = std::make_unique<FlacWriter>();
            w->out.open (path, std::ios::binary | std::ios::trunc);
            if (! w->out)
                return nullptr;

            w->sampleRate = opt.sampleRate;
            w->numChannels = opt.numChannels;
            w->bitsPerSample = opt.bitsPerSample;
            w->usesFloatingPointData = false;
            w->pending.resize (static_cast<size_t> (opt.numChannels));

            // Placeholder fLaC + last-metadata STREAMINFO (34 bytes)
            uint8_t preamble[42] {};
            preamble[0] = 'f'; preamble[1] = 'L'; preamble[2] = 'a'; preamble[3] = 'C';
            preamble[4] = 0x80u;   // isLast=1, type=0 (STREAMINFO)
            preamble[5] = 0; preamble[6] = 0; preamble[7] = 34;
            w->out.write (reinterpret_cast<const char*> (preamble), 42);
            return w;
        }
    };
}

std::unique_ptr<AudioCodec> createFlacCodec()
{
    return std::make_unique<FlacCodec>();
}
}
