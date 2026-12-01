#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace tq
{
namespace
{
    //==========================================================================
    // RFC 3533 Ogg container page demuxer (packet assembly + granule positions)
    struct OggPacket
    {
        std::vector<uint8_t> data;
        int64_t granulePos = -1;
    };

    std::vector<OggPacket> extractOggPackets (std::span<const uint8_t> bytes)
    {
        std::vector<OggPacket> packets;
        if (bytes.size() < 27 || std::memcmp (bytes.data(), "OggS", 4) != 0)
            return packets;

        uint32_t targetSerial = 0;
        bool haveSerial = false;
        OggPacket current;
        bool inPacket = false;

        size_t pos = 0;
        while (pos + 27 <= bytes.size())
        {
            if (std::memcmp (bytes.data() + pos, "OggS", 4) != 0)
            {
                ++pos;
                continue;
            }
            const uint8_t version = bytes[pos + 4];
            if (version != 0)
                break;

            const uint8_t headerType = bytes[pos + 5];
            const int64_t granule = static_cast<int64_t> (ByteOrder::readLE64 (bytes.data() + pos + 6));
            const uint32_t serial = ByteOrder::readLE32 (bytes.data() + pos + 14);
            const uint8_t numSegs = bytes[pos + 26];

            if (pos + 27 + numSegs > bytes.size())
                break;

            size_t bodySize = 0;
            for (size_t i = 0; i < numSegs; ++i)
                bodySize += bytes[pos + 27 + i];

            const size_t bodyStart = pos + 27 + numSegs;
            if (bodyStart + bodySize > bytes.size())
                break;

            if (! haveSerial)
            {
                targetSerial = serial;
                haveSerial = true;
            }

            if (serial == targetSerial)
            {
                const bool continued = (headerType & 0x01u) != 0;
                if (! continued && inPacket)
                {
                    current.data.clear();
                    inPacket = false;
                }

                size_t segOff = bodyStart;
                int lastCompleteIndex = -1;
                for (size_t i = 0; i < numSegs; ++i)
                {
                    const uint8_t segLen = bytes[pos + 27 + i];
                    current.data.insert (current.data.end(), bytes.data() + segOff, bytes.data() + segOff + segLen);
                    segOff += segLen;
                    inPacket = true;

                    if (segLen < 255)
                    {
                        lastCompleteIndex = static_cast<int> (packets.size());
                        packets.push_back (std::move (current));
                        current = OggPacket {};
                        inPacket = false;
                    }
                }
                if (lastCompleteIndex >= 0 && granule >= 0)
                    packets[static_cast<size_t> (lastCompleteIndex)].granulePos = granule;
            }

            pos = bodyStart + bodySize;
        }
        return packets;
    }

    //==========================================================================
    // Vorbis I LSB-first bit reader (Xiph.org Vorbis I spec section 2)
    class VorbisBitReader
    {
    public:
        VorbisBitReader (const uint8_t* ptr, size_t len) noexcept : data (ptr), size (len) {}

        [[nodiscard]] bool eof() const noexcept { return bytePos >= size; }

        uint32_t readBits (int count) noexcept
        {
            if (count <= 0) return 0;
            uint32_t out = 0;
            for (int i = 0; i < count; ++i)
            {
                if (bytePos >= size)
                {
                    overrun = true;
                    return out;
                }
                const uint32_t bit = (data[bytePos] >> bitPos) & 1u;
                out |= (bit << i);
                if (++bitPos == 8)
                {
                    bitPos = 0;
                    ++bytePos;
                }
            }
            return out;
        }

        int32_t readSignedBits (int count) noexcept
        {
            return static_cast<int32_t> (readBits (count));
        }

        bool overrun = false;

    private:
        const uint8_t* data = nullptr;
        size_t size = 0;
        size_t bytePos = 0;
        int bitPos = 0;
    };

    inline int ilog (int32_t v) noexcept
    {
        int ret = 0;
        while (v > 0) { ++ret; v >>= 1; }
        return ret;
    }

    // Vorbis I spec section 9.2.2 float32_unpack
    float float32Unpack (uint32_t x) noexcept
    {
        const double mantissa = static_cast<double> (x & 0x1fffffu);
        const bool sign = (x & 0x80000000u) != 0;
        const int exp = static_cast<int> ((x & 0x7fe00000u) >> 21);
        double val = std::ldexp (mantissa, exp - 788);
        return static_cast<float> (sign ? -val : val);
    }

    uint32_t lookup1Values (uint32_t entries, uint32_t dims) noexcept
    {
        if (dims == 0) return 0;
        uint32_t r = static_cast<uint32_t> (std::floor (std::pow (static_cast<double> (entries), 1.0 / static_cast<double> (dims))));
        auto powU = [] (uint32_t base, uint32_t e) -> uint64_t {
            uint64_t p = 1;
            for (uint32_t i = 0; i < e; ++i) p *= base;
            return p;
        };
        while (powU (r + 1, dims) <= entries) ++r;
        while (r > 0 && powU (r, dims) > entries) --r;
        return r;
    }

    //==========================================================================
    // Vorbis I Codebook (Huffman binary tree + VQ lookup)
    struct Codebook
    {
        uint32_t dimensions = 0;
        uint32_t entries = 0;
        uint8_t lookupType = 0;
        std::vector<float> vqTable; // entries * dimensions

        struct Node
        {
            int32_t child[2] = { -1, -1 };
            int32_t symbol = -1;
        };
        std::vector<Node> tree;

        // Exact recursive leftmost-free-slot Vorbis tree builder (guaranteed spec-compliant)
        bool buildTreeExact (const std::vector<uint8_t>& lengths)
        {
            tree.clear();
            tree.push_back (Node {});

            // Track whether a subtree is completely full
            std::vector<uint8_t> full (1, 0);

            auto insert = [&] (auto&& self, int32_t nodeIdx, int depth, int targetDepth, int32_t sym) -> bool {
                if (full[static_cast<size_t> (nodeIdx)])
                    return false;
                if (depth == targetDepth)
                {
                    if (tree[static_cast<size_t> (nodeIdx)].child[0] >= 0
                        || tree[static_cast<size_t> (nodeIdx)].child[1] >= 0
                        || tree[static_cast<size_t> (nodeIdx)].symbol >= 0)
                        return false;
                    tree[static_cast<size_t> (nodeIdx)].symbol = sym;
                    full[static_cast<size_t> (nodeIdx)] = 1;
                    return true;
                }
                for (int side = 0; side < 2; ++side)
                {
                    int32_t ch = tree[static_cast<size_t> (nodeIdx)].child[side];
                    if (ch < 0)
                    {
                        ch = static_cast<int32_t> (tree.size());
                        tree[static_cast<size_t> (nodeIdx)].child[side] = ch;
                        tree.push_back (Node {});
                        full.push_back (0);
                    }
                    if (self (self, ch, depth + 1, targetDepth, sym))
                    {
                        const int32_t c0 = tree[static_cast<size_t> (nodeIdx)].child[0];
                        const int32_t c1 = tree[static_cast<size_t> (nodeIdx)].child[1];
                        if (c0 >= 0 && c1 >= 0 && full[static_cast<size_t> (c0)] && full[static_cast<size_t> (c1)])
                            full[static_cast<size_t> (nodeIdx)] = 1;
                        return true;
                    }
                }
                return false;
            };

            uint32_t usedCount = 0;
            for (uint32_t sym = 0; sym < lengths.size(); ++sym)
            {
                if (lengths[sym] == 0) continue;
                if (lengths[sym] > 32) return false;
                ++usedCount;
                if (! insert (insert, 0, 0, lengths[sym], static_cast<int32_t> (sym)))
                    return false;
            }
            (void) usedCount;
            return true;
        }

        int32_t decodeScalar (VorbisBitReader& br) const noexcept
        {
            if (tree.empty()) return -1;
            int32_t cur = 0;
            while (tree[static_cast<size_t> (cur)].symbol < 0)
            {
                if (br.eof()) return -1;
                const uint32_t bit = br.readBits (1);
                const int32_t nxt = tree[static_cast<size_t> (cur)].child[bit];
                if (nxt < 0) return -1;
                cur = nxt;
            }
            return tree[static_cast<size_t> (cur)].symbol;
        }
    };

    //==========================================================================
    // Vorbis I Floor (0 and 1), Residue (0, 1, 2), Mapping, Mode
    struct FloorConfig
    {
        uint16_t type = 0;

        // Floor 0
        uint8_t f0Order = 0;
        uint16_t f0Rate = 0;
        uint16_t f0BarkMapSize = 0;
        uint8_t f0AmpBits = 0;
        uint8_t f0AmpOffset = 0;
        std::vector<uint8_t> f0Books;

        // Floor 1
        uint8_t f1Partitions = 0;
        std::vector<uint8_t> f1PartitionClass;
        std::vector<uint8_t> f1ClassDims;
        std::vector<uint8_t> f1ClassSubclasses;
        std::vector<uint8_t> f1ClassMasterbooks;
        std::vector<std::vector<int16_t>> f1SubclassBooks;
        uint8_t f1Multiplier = 1;
        std::vector<uint16_t> f1XList;
        std::vector<int> f1SortedOrder;
        std::vector<int> f1LowNeighbor;
        std::vector<int> f1HighNeighbor;
    };

    struct ResidueConfig
    {
        uint16_t type = 0;
        uint32_t begin = 0;
        uint32_t end = 0;
        uint32_t partitionSize = 1;
        uint8_t classifications = 1;
        uint8_t classbook = 0;
        std::vector<uint8_t> cascade;
        std::vector<std::array<int16_t, 8>> books;
    };

    struct MappingConfig
    {
        uint8_t submaps = 1;
        std::vector<uint8_t> couplingMag;
        std::vector<uint8_t> couplingAng;
        std::vector<uint8_t> mux;
        std::vector<uint8_t> submapFloor;
        std::vector<uint8_t> submapResidue;
    };

    struct ModeConfig
    {
        bool blockFlag = false;
        uint8_t mapping = 0;
    };

    // Vorbis I Floor 1 inverse dB lookup table (section 10.1)
    constexpr float kFloor1InverseDb[256] = {
        1.0649863e-07f, 1.1341951e-07f, 1.2079015e-07f, 1.2863978e-07f, 1.3699951e-07f, 1.4590251e-07f, 1.5538408e-07f, 1.6548181e-07f,
        1.7623575e-07f, 1.8768855e-07f, 1.9988561e-07f, 2.1287530e-07f, 2.2670913e-07f, 2.4144197e-07f, 2.5713223e-07f, 2.7384213e-07f,
        2.9163793e-07f, 3.1059021e-07f, 3.3077411e-07f, 3.5226968e-07f, 3.7516214e-07f, 3.9954229e-07f, 4.2550680e-07f, 4.5315863e-07f,
        4.8260743e-07f, 5.1396998e-07f, 5.4737065e-07f, 5.8294187e-07f, 6.2082472e-07f, 6.6116941e-07f, 7.0413592e-07f, 7.4989464e-07f,
        7.9862701e-07f, 8.5052630e-07f, 9.0579828e-07f, 9.6466216e-07f, 1.0273513e-06f, 1.0941144e-06f, 1.1652161e-06f, 1.2409384e-06f,
        1.3215816e-06f, 1.4074654e-06f, 1.4989305e-06f, 1.5963394e-06f, 1.7000785e-06f, 1.8105592e-06f, 1.9282195e-06f, 2.0535261e-06f,
        2.1869758e-06f, 2.3290978e-06f, 2.4804557e-06f, 2.6416497e-06f, 2.8133190e-06f, 2.9961443e-06f, 3.1908506e-06f, 3.3982101e-06f,
        3.6190449e-06f, 3.8542308e-06f, 4.1047004e-06f, 4.3714470e-06f, 4.6555282e-06f, 4.9580707e-06f, 5.2802740e-06f, 5.6234160e-06f,
        5.9888572e-06f, 6.3780469e-06f, 6.7925283e-06f, 7.2339451e-06f, 7.7040476e-06f, 8.2047000e-06f, 8.7378876e-06f, 9.3057248e-06f,
        9.9104632e-06f, 1.0554501e-05f, 1.1240392e-05f, 1.1970856e-05f, 1.2748789e-05f, 1.3577278e-05f, 1.4459606e-05f, 1.5399272e-05f,
        1.6400004e-05f, 1.7465768e-05f, 1.8600792e-05f, 1.9809576e-05f, 2.1096914e-05f, 2.2467911e-05f, 2.3928002e-05f, 2.5482978e-05f,
        2.7139006e-05f, 2.8902651e-05f, 3.0780908e-05f, 3.2781225e-05f, 3.4911534e-05f, 3.7180282e-05f, 3.9596466e-05f, 4.2169667e-05f,
        4.4910090e-05f, 4.7828601e-05f, 5.0936773e-05f, 5.4246931e-05f, 5.7772202e-05f, 6.1526565e-05f, 6.5524908e-05f, 6.9783085e-05f,
        7.4317983e-05f, 7.9147585e-05f, 8.4291040e-05f, 8.9768747e-05f, 9.5602426e-05f, 1.0181521e-04f, 1.0843174e-04f, 1.1547824e-04f,
        1.2298267e-04f, 1.3097477e-04f, 1.3948625e-04f, 1.4855085e-04f, 1.5820453e-04f, 1.6848555e-04f, 1.7943469e-04f, 1.9109536e-04f,
        2.0351382e-04f, 2.1673929e-04f, 2.3082423e-04f, 2.4582449e-04f, 2.6179955e-04f, 2.7881276e-04f, 2.9693158e-04f, 3.1622787e-04f,
        3.3677814e-04f, 3.5866388e-04f, 3.8197188e-04f, 4.0679456e-04f, 4.3323036e-04f, 4.6138411e-04f, 4.9136745e-04f, 5.2329927e-04f,
        5.5730621e-04f, 5.9352311e-04f, 6.3209358e-04f, 6.7317058e-04f, 7.1691700e-04f, 7.6350630e-04f, 8.1312324e-04f, 8.6596457e-04f,
        9.2223983e-04f, 9.8217216e-04f, 1.0459992e-03f, 1.1139742e-03f, 1.1863665e-03f, 1.2634633e-03f, 1.3455702e-03f, 1.4330129e-03f,
        1.5261382e-03f, 1.6253153e-03f, 1.7309374e-03f, 1.8434235e-03f, 1.9632195e-03f, 2.0908006e-03f, 2.2266726e-03f, 2.3713743e-03f,
        2.5254795e-03f, 2.6895994e-03f, 2.8643847e-03f, 3.0505286e-03f, 3.2487691e-03f, 3.4598925e-03f, 3.6847358e-03f, 3.9241906e-03f,
        4.1792066e-03f, 4.4507950e-03f, 4.7400328e-03f, 5.0480668e-03f, 5.3761186e-03f, 5.7254891e-03f, 6.0975636e-03f, 6.4938176e-03f,
        6.9158225e-03f, 7.3652516e-03f, 7.8438871e-03f, 8.3536271e-03f, 8.8964928e-03f, 9.4746370e-03f, 1.0090352e-02f, 1.0746080e-02f,
        1.1444421e-02f, 1.2188144e-02f, 1.2980198e-02f, 1.3823725e-02f, 1.4722068e-02f, 1.5678791e-02f, 1.6697687e-02f, 1.7782797e-02f,
        1.8938423e-02f, 2.0169149e-02f, 2.1479854e-02f, 2.2875735e-02f, 2.4362330e-02f, 2.5945531e-02f, 2.7631618e-02f, 2.9427276e-02f,
        3.1339626e-02f, 3.3376252e-02f, 3.5545228e-02f, 3.7855157e-02f, 4.0315199e-02f, 4.2935108e-02f, 4.5725273e-02f, 4.8696758e-02f,
        5.1861348e-02f, 5.5231591e-02f, 5.8820850e-02f, 6.2643361e-02f, 6.6714279e-02f, 7.1049749e-02f, 7.5666962e-02f, 8.0584227e-02f,
        8.5821044e-02f, 9.1398179e-02f, 9.7337747e-02f, 1.0366330e-01f, 1.1039993e-01f, 1.1757434e-01f, 1.2521498e-01f, 1.3335215e-01f,
        1.4201813e-01f, 1.5124727e-01f, 1.6107617e-01f, 1.7154380e-01f, 1.8269168e-01f, 1.9456402e-01f, 2.0720788e-01f, 2.2067342e-01f,
        2.3501402e-01f, 2.5028656e-01f, 2.6655159e-01f, 2.8387361e-01f, 3.0232132e-01f, 3.2196786e-01f, 3.4289114e-01f, 3.6517414e-01f,
        3.8890521e-01f, 4.1417847e-01f, 4.4109412e-01f, 4.6975890e-01f, 5.0028648e-01f, 5.3279791e-01f, 5.6742212e-01f, 6.0429640e-01f,
        6.4356699e-01f, 6.8538959e-01f, 7.2993007e-01f, 7.7736504e-01f, 8.2788260e-01f, 8.8168307e-01f, 9.3897980e-01f, 1.0000000e+00f
    };

    inline float vorbisSlope (int i, int n) noexcept
    {
        const double x = std::sin ((static_cast<double> (i) + 0.5) / static_cast<double> (n) * (pi * 0.5));
        return static_cast<float> (std::sin (pi * 0.5 * x * x));
    }

    // Fast radix-2 FFT-based IMDCT for power-of-2 Vorbis blocksize N (64..8192)
    // Computes y[k] = sum_{m=0}^{N/2-1} X[m] * cos((pi/N) * (2k + 1 + N/2) * (m + 0.5))
    void vorbisImdct (const float* in, float* out, int N)
    {
        const int N2 = N / 2;
        const int N4 = N / 4;
        const double twoPiOverN = twoPi / static_cast<double> (N);
        const double scale = 2.0 / static_cast<double> (N4); // wait: exact FFT IMDCT normalization below

        // Pre-twiddle into N/4 complex points
        std::vector<double> re (static_cast<size_t> (N4)), im (static_cast<size_t> (N4));
        for (int k = 0; k < N4; ++k)
        {
            const double a = in[2 * k];
            const double b = in[N2 - 1 - 2 * k];
            const double angle = twoPiOverN * (static_cast<double> (k) + 0.125);
            const double c = std::cos (angle);
            const double s = std::sin (angle);
            // Multiply (a + i*b) * (c - i*s) = (a*c + b*s) + i*(b*c - a*s)
            re[static_cast<size_t> (k)] = a * c + b * s;
            im[static_cast<size_t> (k)] = b * c - a * s;
        }

        // In-place radix-2 DIT FFT of size N4 (inverse sign exp(-i*2pi*k*n/N4))
        int bits = 0;
        for (int t = N4; t > 1; t >>= 1) ++bits;
        for (int i = 0; i < N4; ++i)
        {
            int j = 0;
            for (int b = 0; b < bits; ++b)
                j = (j << 1) | ((i >> b) & 1);
            if (j > i)
            {
                std::swap (re[static_cast<size_t> (i)], re[static_cast<size_t> (j)]);
                std::swap (im[static_cast<size_t> (i)], im[static_cast<size_t> (j)]);
            }
        }
        for (int len = 2; len <= N4; len <<= 1)
        {
            const int half = len >> 1;
            const double angStep = -twoPi / static_cast<double> (len);
            const double wStepR = std::cos (angStep);
            const double wStepI = std::sin (angStep);
            for (int start = 0; start < N4; start += len)
            {
                double wR = 1.0, wI = 0.0;
                for (int j = 0; j < half; ++j)
                {
                    const size_t i0 = static_cast<size_t> (start + j);
                    const size_t i1 = static_cast<size_t> (start + j + half);
                    const double tR = wR * re[i1] - wI * im[i1];
                    const double tI = wR * im[i1] + wI * re[i1];
                    re[i1] = re[i0] - tR;
                    im[i1] = im[i0] - tI;
                    re[i0] += tR;
                    im[i0] += tI;
                    const double nextWR = wR * wStepR - wI * wStepI;
                    wI = wR * wStepI + wI * wStepR;
                    wR = nextWR;
                }
            }
        }
        (void) scale;

        // Post-twiddle & unfold into N time-domain samples
        // Standard Duhamel/Sporer IMDCT unfolding:
        std::vector<double> u (static_cast<size_t> (N4)), v (static_cast<size_t> (N4));
        for (int n = 0; n < N4; ++n)
        {
            const double angle = twoPiOverN * (static_cast<double> (n) + 0.125);
            const double c = std::cos (angle);
            const double s = std::sin (angle);
            const double xR = re[static_cast<size_t> (n)];
            const double xI = im[static_cast<size_t> (n)];
            // (xR + i*xI) * (c - i*s)
            u[static_cast<size_t> (n)] =  xR * c + xI * s;
            v[static_cast<size_t> (n)] =  xI * c - xR * s;
        }

        // Exact unfolding for y[p] = sum_{m=0}^{N/2-1} X[m] * cos((pi/(2N))*(2m+1)*(2p + 1 + N/2))
        // Using f(4n + 1) = u[n] and f(N - 4n - 1) = -v[n] with quarter-wave symmetry.
        // Vorbis I spec section 4.3.6 defines inverse MDCT with unit scale (encoder divides by N/2).
        auto fVal = [&] (int A) -> float {
            const int mod = 4 * N;
            A %= mod;
            if (A < 0) A += mod;
            float sign = 1.0f;
            if (A >= 2 * N) { A -= 2 * N; sign = -sign; }
            if (A > N)      { A = 2 * N - A; sign = -sign; }
            if ((A & 3) == 1)
                return sign * static_cast<float> (u[static_cast<size_t> ((A - 1) >> 2)]);
            return -sign * static_cast<float> (v[static_cast<size_t> ((N - 1 - A) >> 2)]);
        };

        for (int p = 0; p < N; ++p)
            out[p] = fVal (2 * p + 1 + N2);
    }

    //==========================================================================
    class VorbisDecoder
    {
    public:
        int channels = 0;
        double sampleRate = 0.0;
        int blocksize[2] = { 0, 0 };
        MetadataMap metadata;

        std::vector<Codebook> codebooks;
        std::vector<FloorConfig> floors;
        std::vector<ResidueConfig> residues;
        std::vector<MappingConfig> mappings;
        std::vector<ModeConfig> modes;

        // Overlap-add state
        std::vector<std::vector<float>> prevRightHalf;
        int prevBlocksize = 0;
        bool hasPrev = false;

        // Precomputed window slopes for blocksize[0] and blocksize[1]
        std::vector<float> winShort, winLong;

        bool parseIdentification (std::span<const uint8_t> pkt)
        {
            if (pkt.size() < 30 || pkt[0] != 1 || std::memcmp (pkt.data() + 1, "vorbis", 6) != 0)
                return false;
            const uint32_t ver = ByteOrder::readLE32 (pkt.data() + 7);
            if (ver != 0) return false;
            channels = pkt[11];
            sampleRate = static_cast<double> (ByteOrder::readLE32 (pkt.data() + 12));
            const uint8_t bs = pkt[28];
            const int b0 = 1 << (bs & 0x0fu);
            const int b1 = 1 << ((bs >> 4) & 0x0fu);
            if (channels <= 0 || sampleRate <= 0.0 || b0 < 64 || b1 < b0 || b1 > 8192 || (pkt[29] & 1u) == 0)
                return false;
            blocksize[0] = b0;
            blocksize[1] = b1;

            winShort.resize (static_cast<size_t> (b0 / 2));
            for (int i = 0; i < b0 / 2; ++i) winShort[static_cast<size_t> (i)] = vorbisSlope (i, b0 / 2);
            winLong.resize (static_cast<size_t> (b1 / 2));
            for (int i = 0; i < b1 / 2; ++i) winLong[static_cast<size_t> (i)] = vorbisSlope (i, b1 / 2);
            return true;
        }

        bool parseComment (std::span<const uint8_t> pkt)
        {
            if (pkt.size() < 15 || pkt[0] != 3 || std::memcmp (pkt.data() + 1, "vorbis", 6) != 0)
                return false;
            size_t pos = 7;
            const uint32_t vendorLen = ByteOrder::readLE32 (pkt.data() + pos);
            pos += 4;
            if (pos + vendorLen + 4 > pkt.size()) return false;
            pos += vendorLen;
            const uint32_t count = ByteOrder::readLE32 (pkt.data() + pos);
            pos += 4;
            for (uint32_t i = 0; i < count && pos + 4 <= pkt.size(); ++i)
            {
                const uint32_t len = ByteOrder::readLE32 (pkt.data() + pos);
                pos += 4;
                if (pos + len > pkt.size()) break;
                std::string s (reinterpret_cast<const char*> (pkt.data() + pos), len);
                pos += len;
                const auto eq = s.find ('=');
                if (eq != std::string::npos)
                    metadata[s.substr (0, eq)] = s.substr (eq + 1);
            }
            return true;
        }

        bool parseSetup (std::span<const uint8_t> pkt)
        {
            if (pkt.size() < 8 || pkt[0] != 5 || std::memcmp (pkt.data() + 1, "vorbis", 6) != 0)
                return false;
            VorbisBitReader br (pkt.data() + 7, pkt.size() - 7);

            // 1. Codebooks
            const uint32_t cbCount = br.readBits (8) + 1;
            codebooks.resize (cbCount);
            for (uint32_t ci = 0; ci < cbCount; ++ci)
            {
                if (br.readBits (24) != 0x564342u) return false;
                auto& cb = codebooks[ci];
                cb.dimensions = br.readBits (16);
                cb.entries    = br.readBits (24);
                const bool ordered = br.readBits (1) != 0;
                std::vector<uint8_t> lengths (cb.entries, 0);

                if (! ordered)
                {
                    const bool sparse = br.readBits (1) != 0;
                    for (uint32_t i = 0; i < cb.entries; ++i)
                    {
                        if (sparse)
                        {
                            if (br.readBits (1) != 0)
                                lengths[i] = static_cast<uint8_t> (br.readBits (5) + 1);
                        }
                        else
                        {
                            lengths[i] = static_cast<uint8_t> (br.readBits (5) + 1);
                        }
                    }
                }
                else
                {
                    uint32_t curLen = br.readBits (5) + 1;
                    uint32_t curEntry = 0;
                    while (curEntry < cb.entries)
                    {
                        const int bits = ilog (static_cast<int32_t> (cb.entries - curEntry));
                        const uint32_t num = br.readBits (bits);
                        for (uint32_t k = 0; k < num && curEntry < cb.entries; ++k)
                            lengths[curEntry++] = static_cast<uint8_t> (curLen);
                        ++curLen;
                    }
                }

                if (br.overrun || ! cb.buildTreeExact (lengths))
                    return false;

                cb.lookupType = static_cast<uint8_t> (br.readBits (4));
                if (cb.lookupType > 2) return false;
                if (cb.lookupType == 1 || cb.lookupType == 2)
                {
                    const float minVal   = float32Unpack (br.readBits (32));
                    const float deltaVal = float32Unpack (br.readBits (32));
                    const uint32_t valBits = br.readBits (4) + 1;
                    const bool seqP = br.readBits (1) != 0;
                    const uint32_t lookupVals = (cb.lookupType == 1)
                        ? lookup1Values (cb.entries, cb.dimensions)
                        : (cb.entries * cb.dimensions);
                    std::vector<uint32_t> mults (lookupVals);
                    for (uint32_t i = 0; i < lookupVals; ++i)
                        mults[i] = br.readBits (static_cast<int> (valBits));

                    cb.vqTable.assign (static_cast<size_t> (cb.entries) * cb.dimensions, 0.0f);
                    for (uint32_t e = 0; e < cb.entries; ++e)
                    {
                        if (lengths[e] == 0) continue;
                        float last = 0.0f;
                        if (cb.lookupType == 1)
                        {
                            uint32_t div = 1;
                            for (uint32_t d = 0; d < cb.dimensions; ++d)
                            {
                                const uint32_t off = (e / div) % max (1u, lookupVals);
                                const float val = static_cast<float> (mults[off]) * deltaVal + minVal + last;
                                cb.vqTable[static_cast<size_t> (e) * cb.dimensions + d] = val;
                                if (seqP) last = val;
                                div *= max (1u, lookupVals);
                            }
                        }
                        else
                        {
                            uint32_t off = e * cb.dimensions;
                            for (uint32_t d = 0; d < cb.dimensions; ++d)
                            {
                                const float val = static_cast<float> (mults[off + d]) * deltaVal + minVal + last;
                                cb.vqTable[static_cast<size_t> (e) * cb.dimensions + d] = val;
                                if (seqP) last = val;
                            }
                        }
                    }
                }
            }

            // 2. Time domain transforms (placeholder)
            const uint32_t tdCount = br.readBits (6) + 1;
            for (uint32_t i = 0; i < tdCount; ++i)
                if (br.readBits (16) != 0) return false;

            // 3. Floors
            const uint32_t flCount = br.readBits (6) + 1;
            floors.resize (flCount);
            for (uint32_t fi = 0; fi < flCount; ++fi)
            {
                auto& fl = floors[fi];
                fl.type = static_cast<uint16_t> (br.readBits (16));
                if (fl.type == 0)
                {
                    fl.f0Order       = static_cast<uint8_t> (br.readBits (8));
                    fl.f0Rate        = static_cast<uint16_t> (br.readBits (16));
                    fl.f0BarkMapSize = static_cast<uint16_t> (br.readBits (16));
                    fl.f0AmpBits     = static_cast<uint8_t> (br.readBits (6));
                    fl.f0AmpOffset   = static_cast<uint8_t> (br.readBits (8));
                    const uint32_t nBooks = br.readBits (4) + 1;
                    fl.f0Books.resize (nBooks);
                    for (uint32_t b = 0; b < nBooks; ++b)
                        fl.f0Books[b] = static_cast<uint8_t> (br.readBits (8));
                }
                else if (fl.type == 1)
                {
                    fl.f1Partitions = static_cast<uint8_t> (br.readBits (5));
                    fl.f1PartitionClass.resize (fl.f1Partitions);
                    int maxClass = -1;
                    for (uint8_t i = 0; i < fl.f1Partitions; ++i)
                    {
                        fl.f1PartitionClass[i] = static_cast<uint8_t> (br.readBits (4));
                        maxClass = max (maxClass, static_cast<int> (fl.f1PartitionClass[i]));
                    }
                    const size_t nClasses = static_cast<size_t> (maxClass + 1);
                    fl.f1ClassDims.resize (nClasses);
                    fl.f1ClassSubclasses.resize (nClasses);
                    fl.f1ClassMasterbooks.resize (nClasses, 0);
                    fl.f1SubclassBooks.resize (nClasses);
                    for (size_t c = 0; c < nClasses; ++c)
                    {
                        fl.f1ClassDims[c] = static_cast<uint8_t> (br.readBits (3) + 1);
                        fl.f1ClassSubclasses[c] = static_cast<uint8_t> (br.readBits (2));
                        if (fl.f1ClassSubclasses[c] != 0)
                            fl.f1ClassMasterbooks[c] = static_cast<uint8_t> (br.readBits (8));
                        const size_t nSub = 1u << fl.f1ClassSubclasses[c];
                        fl.f1SubclassBooks[c].resize (nSub);
                        for (size_t s = 0; s < nSub; ++s)
                            fl.f1SubclassBooks[c][s] = static_cast<int16_t> (static_cast<int32_t> (br.readBits (8)) - 1);
                    }
                    fl.f1Multiplier = static_cast<uint8_t> (br.readBits (2) + 1);
                    const int rangeBits = static_cast<int> (br.readBits (4));
                    fl.f1XList.push_back (0);
                    fl.f1XList.push_back (static_cast<uint16_t> (1u << rangeBits));
                    for (uint8_t i = 0; i < fl.f1Partitions; ++i)
                    {
                        const uint8_t cls = fl.f1PartitionClass[i];
                        for (uint8_t j = 0; j < fl.f1ClassDims[cls]; ++j)
                            fl.f1XList.push_back (static_cast<uint16_t> (br.readBits (rangeBits)));
                    }

                    // Precompute low/high neighbors and sorted order (spec section 7.2.4)
                    const size_t values = fl.f1XList.size();
                    fl.f1LowNeighbor.assign (values, 0);
                    fl.f1HighNeighbor.assign (values, 1);
                    for (size_t i = 2; i < values; ++i)
                    {
                        int lo = 0, hi = 1;
                        uint16_t bestLo = 0, bestHi = 65535;
                        for (size_t j = 0; j < i; ++j)
                        {
                            const uint16_t xj = fl.f1XList[j];
                            if (xj < fl.f1XList[i] && xj >= bestLo) { bestLo = xj; lo = static_cast<int> (j); }
                            if (xj > fl.f1XList[i] && xj <= bestHi) { bestHi = xj; hi = static_cast<int> (j); }
                        }
                        fl.f1LowNeighbor[i] = lo;
                        fl.f1HighNeighbor[i] = hi;
                    }
                    fl.f1SortedOrder.resize (values);
                    for (size_t i = 0; i < values; ++i) fl.f1SortedOrder[i] = static_cast<int> (i);
                    std::sort (fl.f1SortedOrder.begin(), fl.f1SortedOrder.end(),
                               [&] (int a, int b) { return fl.f1XList[static_cast<size_t> (a)] < fl.f1XList[static_cast<size_t> (b)]; });
                }
                else
                {
                    return false;
                }
            }

            // 4. Residues
            const uint32_t resCount = br.readBits (6) + 1;
            residues.resize (resCount);
            for (uint32_t ri = 0; ri < resCount; ++ri)
            {
                auto& r = residues[ri];
                r.type = static_cast<uint16_t> (br.readBits (16));
                if (r.type > 2) return false;
                r.begin = br.readBits (24);
                r.end = br.readBits (24);
                r.partitionSize = br.readBits (24) + 1;
                r.classifications = static_cast<uint8_t> (br.readBits (6) + 1);
                r.classbook = static_cast<uint8_t> (br.readBits (8));
                r.cascade.resize (r.classifications);
                for (uint8_t i = 0; i < r.classifications; ++i)
                {
                    const uint8_t lo = static_cast<uint8_t> (br.readBits (3));
                    const uint8_t hi = br.readBits (1) != 0 ? static_cast<uint8_t> (br.readBits (5)) : 0;
                    r.cascade[i] = static_cast<uint8_t> ((hi << 3) | lo);
                }
                r.books.resize (r.classifications);
                for (uint8_t i = 0; i < r.classifications; ++i)
                {
                    r.books[i].fill (-1);
                    for (int pass = 0; pass < 8; ++pass)
                        if ((r.cascade[i] & (1u << pass)) != 0)
                            r.books[i][static_cast<size_t> (pass)] = static_cast<int16_t> (br.readBits (8));
                }
            }

            // 5. Mappings
            const uint32_t mapCount = br.readBits (6) + 1;
            mappings.resize (mapCount);
            for (uint32_t mi = 0; mi < mapCount; ++mi)
            {
                if (br.readBits (16) != 0) return false;
                auto& m = mappings[mi];
                m.submaps = br.readBits (1) != 0 ? static_cast<uint8_t> (br.readBits (4) + 1) : 1;
                if (br.readBits (1) != 0)
                {
                    const uint32_t steps = br.readBits (8) + 1;
                    const int chBits = ilog (channels - 1);
                    m.couplingMag.resize (steps);
                    m.couplingAng.resize (steps);
                    for (uint32_t s = 0; s < steps; ++s)
                    {
                        m.couplingMag[s] = static_cast<uint8_t> (br.readBits (chBits));
                        m.couplingAng[s] = static_cast<uint8_t> (br.readBits (chBits));
                    }
                }
                if (br.readBits (2) != 0) return false;
                m.mux.assign (static_cast<size_t> (channels), 0);
                if (m.submaps > 1)
                {
                    for (int ch = 0; ch < channels; ++ch)
                        m.mux[static_cast<size_t> (ch)] = static_cast<uint8_t> (br.readBits (4));
                }
                m.submapFloor.resize (m.submaps);
                m.submapResidue.resize (m.submaps);
                for (uint8_t s = 0; s < m.submaps; ++s)
                {
                    (void) br.readBits (8); // time placeholder
                    m.submapFloor[s]   = static_cast<uint8_t> (br.readBits (8));
                    m.submapResidue[s] = static_cast<uint8_t> (br.readBits (8));
                }
            }

            // 6. Modes
            const uint32_t modeCount = br.readBits (6) + 1;
            modes.resize (modeCount);
            for (uint32_t i = 0; i < modeCount; ++i)
            {
                modes[i].blockFlag = br.readBits (1) != 0;
                const uint32_t winType = br.readBits (16);
                const uint32_t txType  = br.readBits (16);
                modes[i].mapping = static_cast<uint8_t> (br.readBits (8));
                if (winType != 0 || txType != 0 || modes[i].mapping >= mappings.size())
                    return false;
            }
            if (br.readBits (1) != 1 || br.overrun)
                return false;

            prevRightHalf.assign (static_cast<size_t> (channels), {});
            return true;
        }

        // Floor 1 packet decode + curve synthesis
        bool decodeFloor1 (VorbisBitReader& br, const FloorConfig& fl, std::vector<float>& curve, int n2) const
        {
            if (br.readBits (1) == 0)
                return false; // unused channel

            static constexpr int kRanges[4] = { 256, 128, 86, 64 };
            const int range = kRanges[clamp (0, 3, static_cast<int> (fl.f1Multiplier) - 1)];
            const int bits = ilog (range - 1);

            const size_t values = fl.f1XList.size();
            std::vector<int> Y (values, 0);
            std::vector<uint8_t> step2 (values, 0);
            Y[0] = static_cast<int> (br.readBits (bits));
            Y[1] = static_cast<int> (br.readBits (bits));
            step2[0] = step2[1] = 1;

            size_t offset = 2;
            for (uint8_t i = 0; i < fl.f1Partitions; ++i)
            {
                const uint8_t cls = fl.f1PartitionClass[i];
                const uint8_t cdim = fl.f1ClassDims[cls];
                const uint8_t cbits = fl.f1ClassSubclasses[cls];
                const uint32_t csub = (1u << cbits) - 1u;
                uint32_t cval = 0;
                if (cbits > 0)
                {
                    const int32_t s = codebooks[fl.f1ClassMasterbooks[cls]].decodeScalar (br);
                    if (s < 0) return false;
                    cval = static_cast<uint32_t> (s);
                }
                for (uint8_t j = 0; j < cdim; ++j)
                {
                    const int16_t book = fl.f1SubclassBooks[cls][cval & csub];
                    cval >>= cbits;
                    if (book >= 0 && static_cast<size_t> (book) < codebooks.size())
                    {
                        const int32_t v = codebooks[static_cast<size_t> (book)].decodeScalar (br);
                        if (v < 0) return false;
                        Y[offset + j] = v;
                    }
                    else
                    {
                        Y[offset + j] = 0;
                    }
                }
                offset += cdim;
            }

            // Amplitude value synthesis (step 2)
            std::vector<int> finalY (values, 0);
            finalY[0] = Y[0];
            finalY[1] = Y[1];
            for (size_t i = 2; i < values; ++i)
            {
                const int lo = fl.f1LowNeighbor[i];
                const int hi = fl.f1HighNeighbor[i];
                const int x0 = fl.f1XList[static_cast<size_t> (lo)];
                const int x1 = fl.f1XList[static_cast<size_t> (hi)];
                const int y0 = finalY[static_cast<size_t> (lo)];
                const int y1 = finalY[static_cast<size_t> (hi)];
                const int x  = fl.f1XList[i];

                // render_point
                const int dy = y1 - y0;
                const int adx = x1 - x0;
                const int ady = std::abs (dy);
                const int err = ady * (x - x0);
                const int off = adx > 0 ? (err / adx) : 0;
                const int predicted = dy < 0 ? (y0 - off) : (y0 + off);

                const int val = Y[i];
                const int highroom = range - predicted;
                const int lowroom  = predicted;
                const int room = min (highroom, lowroom) * 2;
                if (val != 0)
                {
                    step2[static_cast<size_t> (lo)] = 1;
                    step2[static_cast<size_t> (hi)] = 1;
                    step2[i] = 1;
                    if (val >= room)
                        finalY[i] = highroom > lowroom ? (val - lowroom + predicted) : (predicted - val + highroom - 1);
                    else
                        finalY[i] = (val & 1) ? (predicted - ((val + 1) >> 1)) : (predicted + (val >> 1));
                }
                else
                {
                    step2[i] = 0;
                    finalY[i] = predicted;
                }
            }

            // Piecewise-linear curve synthesis into curve[0..n2-1]
            curve.assign (static_cast<size_t> (n2), 0.0f);
            int hx = 0;
            int lx = 0;
            int ly = finalY[0] * fl.f1Multiplier;
            for (size_t s = 1; s < values; ++s)
            {
                const size_t idx = static_cast<size_t> (fl.f1SortedOrder[s]);
                if (! step2[idx]) continue;
                hx = fl.f1XList[idx];
                const int hy = finalY[idx] * fl.f1Multiplier;
                if (hx > lx)
                {
                    // render_line(lx, ly, hx, hy)
                    const int dy = hy - ly;
                    const int adx = hx - lx;
                    const int ady = std::abs (dy);
                    const int base = dy / adx;
                    const int sy = dy < 0 ? (base - 1) : (base + 1);
                    const int adyRem = ady - std::abs (base) * adx;
                    int err = 0;
                    int y = ly;
                    if (lx < n2) curve[static_cast<size_t> (lx)] = kFloor1InverseDb[clamp (0, 255, y)];
                    for (int x = lx + 1; x < min (hx, n2); ++x)
                    {
                        err += adyRem;
                        if (err >= adx) { err -= adx; y += sy; }
                        else            { y += base; }
                        curve[static_cast<size_t> (x)] = kFloor1InverseDb[clamp (0, 255, y)];
                    }
                }
                lx = hx;
                ly = hy;
            }
            const float tailVal = kFloor1InverseDb[clamp (0, 255, ly)];
            for (int x = lx; x < n2; ++x)
                curve[static_cast<size_t> (x)] = tailVal;
            return true;
        }

        // Floor 0 packet decode (Bark LSP)
        bool decodeFloor0 (VorbisBitReader& br, const FloorConfig& fl, std::vector<float>& curve, int n2) const
        {
            const uint32_t amp = br.readBits (fl.f0AmpBits);
            if (amp == 0) return false;
            const uint32_t bookNum = br.readBits (ilog (static_cast<int32_t> (fl.f0Books.size())));
            if (bookNum >= fl.f0Books.size()) return false;
            const auto& cb = codebooks[fl.f0Books[bookNum]];

            std::vector<float> coeffs;
            coeffs.reserve (fl.f0Order + cb.dimensions);
            float last = 0.0f;
            while (coeffs.size() < fl.f0Order)
            {
                const int32_t sym = cb.decodeScalar (br);
                if (sym < 0) return false;
                for (uint32_t d = 0; d < cb.dimensions; ++d)
                    coeffs.push_back (cb.vqTable[static_cast<size_t> (sym) * cb.dimensions + d] + last);
                last = coeffs.back();
            }

            auto bark = [] (double f) {
                return 13.1 * std::atan (0.00074 * f) + 2.24 * std::atan (0.0000000185 * f * f) + 0.0001 * f;
            };
            const double maxBark = bark (0.5 * static_cast<double> (fl.f0Rate));
            const double ampScale = static_cast<double> (amp) * static_cast<double> (fl.f0AmpOffset)
                                  / static_cast<double> ((1u << fl.f0AmpBits) - 1u);

            curve.assign (static_cast<size_t> (n2), 0.0f);
            for (int i = 0; i < n2; ++i)
            {
                const double b = bark (static_cast<double> (fl.f0Rate) * static_cast<double> (i) / (2.0 * static_cast<double> (n2)));
                const int mapIdx = clamp (0, static_cast<int> (fl.f0BarkMapSize) - 1,
                                          static_cast<int> (std::floor (b * static_cast<double> (fl.f0BarkMapSize) / maxBark)));
                const double omega = pi * static_cast<double> (mapIdx) / static_cast<double> (fl.f0BarkMapSize);
                const double cosW = std::cos (omega);
                double p = 1.0, q = 1.0;
                for (int j = 0; j + 1 < fl.f0Order; j += 2)
                {
                    q *= 4.0 * std::pow (std::cos (coeffs[static_cast<size_t> (j)]) - cosW, 2.0);
                    p *= 4.0 * std::pow (std::cos (coeffs[static_cast<size_t> (j + 1)]) - cosW, 2.0);
                }
                if ((fl.f0Order & 1) != 0)
                {
                    q *= 4.0 * std::pow (std::cos (coeffs[static_cast<size_t> (fl.f0Order - 1)]) - cosW, 2.0);
                    p *= 2.0 * (1.0 - cosW * cosW);
                    q *= 0.5;
                }
                else
                {
                    p *= (1.0 - cosW);
                    q *= (1.0 + cosW);
                }
                const double linFloor = std::sqrt (p + q);
                const double db = linFloor > 0.0 ? (ampScale / linFloor - static_cast<double> (fl.f0AmpOffset)) : -140.0;
                curve[static_cast<size_t> (i)] = static_cast<float> (std::exp (0.11512925 * db));
            }
            return true;
        }

        // Residue 0, 1, 2 decode (spec section 8.6)
        void decodeResidue (VorbisBitReader& br, const ResidueConfig& res,
                            std::vector<std::vector<float>>& vecs, const std::vector<int>& activeChs, int n2) const
        {
            const int chCount = static_cast<int> (activeChs.size());
            if (chCount == 0) return;

            const int limitBegin = min (static_cast<int> (res.begin), res.type == 2 ? n2 * chCount : n2);
            const int limitEnd   = min (static_cast<int> (res.end),   res.type == 2 ? n2 * chCount : n2);
            const int pSize = static_cast<int> (res.partitionSize);
            const int partCount = (limitEnd - limitBegin) / pSize;
            if (partCount <= 0) return;

            const auto& classBook = codebooks[res.classbook];
            const int classwordsPerCodeword = max (1, static_cast<int> (classBook.dimensions));
            const int nRead = (res.type == 2) ? 1 : chCount;

            std::vector<std::vector<int>> classifications (static_cast<size_t> (nRead),
                                                           std::vector<int> (static_cast<size_t> (partCount), 0));

            for (int pass = 0; pass < 8; ++pass)
            {
                int pIdx = 0;
                while (pIdx < partCount)
                {
                    if (pass == 0)
                    {
                        for (int j = 0; j < nRead; ++j)
                        {
                            int32_t temp = classBook.decodeScalar (br);
                            if (temp < 0) return;
                            for (int k = classwordsPerCodeword - 1; k >= 0; --k)
                            {
                                if (pIdx + k < partCount)
                                    classifications[static_cast<size_t> (j)][static_cast<size_t> (pIdx + k)] = temp % res.classifications;
                                temp /= res.classifications;
                            }
                        }
                    }

                    for (int k = 0; k < classwordsPerCodeword && pIdx < partCount; ++k, ++pIdx)
                    {
                        for (int j = 0; j < nRead; ++j)
                        {
                            const int cls = classifications[static_cast<size_t> (j)][static_cast<size_t> (pIdx)];
                            const int16_t vqBookIdx = res.books[static_cast<size_t> (cls)][static_cast<size_t> (pass)];
                            if (vqBookIdx < 0) continue;

                            const auto& cb = codebooks[static_cast<size_t> (vqBookIdx)];
                            const int dim = max (1, static_cast<int> (cb.dimensions));
                            const int baseOff = limitBegin + pIdx * pSize;

                            if (res.type == 0)
                            {
                                const int step = pSize / dim;
                                auto& dst = vecs[static_cast<size_t> (activeChs[static_cast<size_t> (j)])];
                                for (int s = 0; s < step; ++s)
                                {
                                    const int32_t sym = cb.decodeScalar (br);
                                    if (sym < 0) return;
                                    const float* vq = cb.vqTable.data() + static_cast<size_t> (sym) * static_cast<size_t> (dim);
                                    for (int d = 0; d < dim; ++d)
                                    {
                                        const int idx = baseOff + s + d * step;
                                        if (idx < n2) dst[static_cast<size_t> (idx)] += vq[d];
                                    }
                                }
                            }
                            else if (res.type == 1)
                            {
                                auto& dst = vecs[static_cast<size_t> (activeChs[static_cast<size_t> (j)])];
                                for (int s = 0; s < pSize; )
                                {
                                    const int32_t sym = cb.decodeScalar (br);
                                    if (sym < 0) return;
                                    const float* vq = cb.vqTable.data() + static_cast<size_t> (sym) * static_cast<size_t> (dim);
                                    for (int d = 0; d < dim && s < pSize; ++d, ++s)
                                    {
                                        const int idx = baseOff + s;
                                        if (idx < n2) dst[static_cast<size_t> (idx)] += vq[d];
                                    }
                                }
                            }
                            else // type 2 (interleaved across all activeChs)
                            {
                                for (int s = 0; s < pSize; )
                                {
                                    const int32_t sym = cb.decodeScalar (br);
                                    if (sym < 0) return;
                                    const float* vq = cb.vqTable.data() + static_cast<size_t> (sym) * static_cast<size_t> (dim);
                                    for (int d = 0; d < dim && s < pSize; ++d, ++s)
                                    {
                                        const int interIdx = baseOff + s;
                                        const int c = interIdx % chCount;
                                        const int idx = interIdx / chCount;
                                        if (idx < n2)
                                            vecs[static_cast<size_t> (activeChs[static_cast<size_t> (c)])][static_cast<size_t> (idx)] += vq[d];
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Decodes one audio packet and appends newly completed PCM frames to outChannels
        void decodeAudioPacket (std::span<const uint8_t> pkt, std::vector<std::vector<float>>& outChannels)
        {
            if (pkt.empty()) return;
            VorbisBitReader br (pkt.data(), pkt.size());
            if (br.readBits (1) != 0) return; // non-audio packet

            const int modeBits = ilog (static_cast<int32_t> (modes.size()) - 1);
            const uint32_t modeIdx = br.readBits (modeBits);
            if (modeIdx >= modes.size()) return;

            const auto& mode = modes[modeIdx];
            const int n = blocksize[mode.blockFlag ? 1 : 0];
            const int n2 = n / 2;

            bool prevWinFlag = false, nextWinFlag = false;
            if (mode.blockFlag)
            {
                prevWinFlag = br.readBits (1) != 0;
                nextWinFlag = br.readBits (1) != 0;
            }

            const auto& map = mappings[mode.mapping];

            // Floor decode per channel
            std::vector<std::vector<float>> floorCurves (static_cast<size_t> (channels));
            std::vector<bool> noResidue (static_cast<size_t> (channels), false);
            for (int ch = 0; ch < channels; ++ch)
            {
                const uint8_t sub = map.mux[static_cast<size_t> (ch)];
                const auto& fl = floors[map.submapFloor[sub]];
                const bool active = (fl.type == 1)
                    ? decodeFloor1 (br, fl, floorCurves[static_cast<size_t> (ch)], n2)
                    : decodeFloor0 (br, fl, floorCurves[static_cast<size_t> (ch)], n2);
                noResidue[static_cast<size_t> (ch)] = ! active;
            }

            // Propagate non-zero coupling flags
            for (size_t s = 0; s < map.couplingMag.size(); ++s)
            {
                const uint8_t m = map.couplingMag[s];
                const uint8_t a = map.couplingAng[s];
                if (! noResidue[m] || ! noResidue[a])
                    noResidue[m] = noResidue[a] = false;
            }

            // Residue decode per submap
            std::vector<std::vector<float>> spectrum (static_cast<size_t> (channels), std::vector<float> (static_cast<size_t> (n2), 0.0f));
            for (uint8_t sub = 0; sub < map.submaps; ++sub)
            {
                const auto& res = residues[map.submapResidue[sub]];
                std::vector<int> subChs;
                for (int ch = 0; ch < channels; ++ch)
                {
                    if (map.mux[static_cast<size_t> (ch)] == sub)
                    {
                        if (res.type == 2)
                            subChs.push_back (ch);
                        else if (! noResidue[static_cast<size_t> (ch)])
                            subChs.push_back (ch);
                    }
                }
                if (res.type == 2)
                {
                    bool anyActive = false;
                    for (int ch : subChs) if (! noResidue[static_cast<size_t> (ch)]) anyActive = true;
                    if (! anyActive) subChs.clear();
                }
                decodeResidue (br, res, spectrum, subChs, n2);
            }

            // Inverse polar channel coupling (reverse order, Vorbis I spec section 4.3.4)
            for (int s = static_cast<int> (map.couplingMag.size()) - 1; s >= 0; --s)
            {
                auto& mag = spectrum[map.couplingMag[static_cast<size_t> (s)]];
                auto& ang = spectrum[map.couplingAng[static_cast<size_t> (s)]];
                for (int i = 0; i < n2; ++i)
                {
                    const float m = mag[static_cast<size_t> (i)];
                    const float a = ang[static_cast<size_t> (i)];
                    if (m >= 0.0f)
                    {
                        if (a > 0.0f) { mag[static_cast<size_t> (i)] = m;     ang[static_cast<size_t> (i)] = m - a; }
                        else          { mag[static_cast<size_t> (i)] = m + a; ang[static_cast<size_t> (i)] = m; }
                    }
                    else
                    {
                        if (a > 0.0f) { mag[static_cast<size_t> (i)] = m;     ang[static_cast<size_t> (i)] = m + a; }
                        else          { mag[static_cast<size_t> (i)] = m - a; ang[static_cast<size_t> (i)] = m; }
                    }
                }
            }

            // Dot product with floor curve + IMDCT + windowing + overlap-add
            const int leftWinLen  = (mode.blockFlag && ! prevWinFlag) ? (blocksize[0] / 2) : (n / 2);
            const int rightWinLen = (mode.blockFlag && ! nextWinFlag) ? (blocksize[0] / 2) : (n / 2);
            const int leftStart  = n / 4 - leftWinLen / 2;
            const int leftEnd    = n / 4 + leftWinLen / 2;
            const int rightStart = 3 * n / 4 - rightWinLen / 2;
            const int rightEnd   = 3 * n / 4 + rightWinLen / 2;
            const auto& leftWin  = (leftWinLen == blocksize[0] / 2) ? winShort : winLong;
            const auto& rightWin = (rightWinLen == blocksize[0] / 2) ? winShort : winLong;

            std::vector<float> td (static_cast<size_t> (n));
            for (int ch = 0; ch < channels; ++ch)
            {
                if (noResidue[static_cast<size_t> (ch)] || floorCurves[static_cast<size_t> (ch)].empty())
                {
                    std::fill (td.begin(), td.end(), 0.0f);
                }
                else
                {
                    auto& spec = spectrum[static_cast<size_t> (ch)];
                    const auto& fl = floorCurves[static_cast<size_t> (ch)];
                    for (int i = 0; i < n2; ++i)
                        spec[static_cast<size_t> (i)] *= fl[static_cast<size_t> (i)];
                    vorbisImdct (spec.data(), td.data(), n);
                }

                // Apply Vorbis window
                for (int i = 0; i < leftStart; ++i) td[static_cast<size_t> (i)] = 0.0f;
                for (int i = leftStart; i < leftEnd; ++i)
                    td[static_cast<size_t> (i)] *= leftWin[static_cast<size_t> (i - leftStart)];
                for (int i = rightStart; i < rightEnd; ++i)
                    td[static_cast<size_t> (i)] *= rightWin[static_cast<size_t> (rightEnd - 1 - i)];
                for (int i = rightEnd; i < n; ++i) td[static_cast<size_t> (i)] = 0.0f;

                if (hasPrev)
                {
                    const int overlap = min (prevBlocksize, n) / 2;
                    const int curOff  = (n - prevBlocksize > 0) ? (n / 4 - prevBlocksize / 4) : 0;
                    const int prevOff = (prevBlocksize - n > 0) ? (prevBlocksize / 4 - n / 4) : 0;
                    const int outFrames = (prevBlocksize + n) / 4;

                    auto& dst = outChannels[static_cast<size_t> (ch)];
                    const size_t base = dst.size();
                    dst.resize (base + static_cast<size_t> (outFrames));

                    const auto& prev = prevRightHalf[static_cast<size_t> (ch)];
                    for (int i = 0; i < prevOff; ++i)
                        dst[base + static_cast<size_t> (i)] = prev[static_cast<size_t> (i)];
                    for (int i = 0; i < overlap; ++i)
                        dst[base + static_cast<size_t> (prevOff + i)] =
                            prev[static_cast<size_t> (prevOff + i)] + td[static_cast<size_t> (curOff + i)];
                    for (int i = 0; i < curOff; ++i)
                        dst[base + static_cast<size_t> (prevOff + overlap + i)] = td[static_cast<size_t> (curOff + overlap + i)];
                }

                prevRightHalf[static_cast<size_t> (ch)].assign (td.begin() + n2, td.end());
            }

            prevBlocksize = n;
            hasPrev = true;
        }
    };

    //==========================================================================
    class OggVorbisReader final : public AudioFileReader
    {
    public:
        std::vector<std::vector<float>> pcm;

        bool readSamples (float* const* destChannels, int numDestChannels,
                          int destStartSample, int64_t startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0) return true;
            for (int ch = 0; ch < numDestChannels; ++ch)
                if (destChannels[ch])
                    std::memset (destChannels[ch] + destStartSample, 0, static_cast<size_t> (numSamples) * sizeof (float));

            if (numChannels <= 0 || startSampleInFile >= lengthInSamples) return true;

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
            if (count <= 0 || srcStart >= lengthInSamples) return true;
            count = static_cast<int> (min (static_cast<int64_t> (count), lengthInSamples - srcStart));

            const int copyCh = min (numDestChannels, numChannels);
            for (int ch = 0; ch < copyCh; ++ch)
                if (destChannels[ch])
                    std::memcpy (destChannels[ch] + dstOff,
                                 pcm[static_cast<size_t> (ch)].data() + srcStart,
                                 static_cast<size_t> (count) * sizeof (float));

            if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                std::memcpy (destChannels[1] + dstOff, destChannels[0] + dstOff, static_cast<size_t> (count) * sizeof (float));
            return true;
        }
    };

    class OggVorbisCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "Ogg-Vorbis file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".ogg" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 16, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return false; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            const auto packets = extractOggPackets (bytes);
            if (packets.size() < 3)
                return nullptr;

            VorbisDecoder dec;
            if (! dec.parseIdentification (packets[0].data)
                || ! dec.parseComment (packets[1].data)
                || ! dec.parseSetup (packets[2].data))
                return nullptr;

            auto reader = std::make_unique<OggVorbisReader>();
            reader->formatName = "Ogg-Vorbis file";
            reader->sampleRate = dec.sampleRate;
            reader->numChannels = dec.channels;
            reader->bitsPerSample = 32;
            reader->usesFloatingPointData = true;
            reader->metadata = std::move (dec.metadata);
            reader->pcm.resize (static_cast<size_t> (dec.channels));

            int64_t lastGranule = -1;
            for (size_t i = 3; i < packets.size(); ++i)
            {
                dec.decodeAudioPacket (packets[i].data, reader->pcm);
                if (packets[i].granulePos >= 0)
                    lastGranule = packets[i].granulePos;
            }

            size_t totalFrames = reader->pcm.empty() ? 0 : reader->pcm[0].size();
            if (lastGranule > 0 && static_cast<size_t> (lastGranule) < totalFrames)
            {
                totalFrames = static_cast<size_t> (lastGranule);
                for (auto& ch : reader->pcm)
                    ch.resize (totalFrames);
            }
            reader->lengthInSamples = static_cast<int64_t> (totalFrames);
            return reader;
        }
    };
}

std::unique_ptr<AudioCodec> createOggVorbisCodec()
{
    return std::make_unique<OggVorbisCodec>();
}
}
