#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <cmath>
#include <cstring>
#include <fstream>

namespace tq
{
namespace
{
    // IEEE 754 80-bit extended float decode/encode (used by AIFF COMM chunk sample rate)
    double readExtended80 (const uint8_t b[10]) noexcept
    {
        const bool neg = (b[0] & 0x80u) != 0;
        const int exp = ((static_cast<int> (b[0] & 0x7fu) << 8) | b[1]) - 16383;
        uint64_t mant = 0;
        for (int i = 2; i < 10; ++i)
            mant = (mant << 8) | b[i];
        if (exp == -16383 && mant == 0)
            return 0.0;
        const double val = std::ldexp (static_cast<double> (mant), exp - 63);
        return neg ? -val : val;
    }

    void writeExtended80 (uint8_t out[10], double val) noexcept
    {
        std::memset (out, 0, 10);
        if (val == 0.0 || ! std::isfinite (val))
            return;
        const bool neg = val < 0.0;
        if (neg) val = -val;
        int exp = 0;
        const double frac = std::frexp (val, &exp);   // [0.5, 1.0)
        const uint16_t biasedExp = static_cast<uint16_t> ((exp - 1) + 16383);
        const uint64_t mant = static_cast<uint64_t> (std::ldexp (frac, 64));
        out[0] = static_cast<uint8_t> (((biasedExp >> 8) & 0x7fu) | (neg ? 0x80u : 0u));
        out[1] = static_cast<uint8_t> (biasedExp & 0xffu);
        for (int i = 0; i < 8; ++i)
            out[2 + i] = static_cast<uint8_t> ((mant >> (56 - i * 8)) & 0xffu);
    }

    class AiffReader final : public AudioFileReader
    {
    public:
        std::vector<uint8_t> fileData;
        size_t dataOffset = 0;
        bool littleEndian = false;

        bool readSamples (float* const* destChannels, int numDestChannels,
                          int destStartSample, int64_t startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0)
                return true;

            for (int ch = 0; ch < numDestChannels; ++ch)
                if (destChannels[ch])
                    std::memset (destChannels[ch] + destStartSample, 0, static_cast<size_t> (numSamples) * sizeof (float));

            if (numChannels <= 0 || bitsPerSample <= 0 || startSampleInFile >= lengthInSamples)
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
            const int bps = (bitsPerSample + 7) / 8;
            const size_t frameStride = static_cast<size_t> (numChannels * bps);
            const int copyCh = min (numDestChannels, numChannels);

            for (int i = 0; i < count; ++i)
            {
                const size_t frameOff = dataOffset + static_cast<size_t> (srcStart + i) * frameStride;
                if (frameOff + frameStride > fileData.size())
                    break;

                for (int ch = 0; ch < copyCh; ++ch)
                {
                    if (! destChannels[ch]) continue;
                    const uint8_t* p = fileData.data() + frameOff + static_cast<size_t> (ch * bps);
                    float s = 0.0f;

                    if (usesFloatingPointData && bitsPerSample == 32)
                    {
                        const uint32_t u = littleEndian ? ByteOrder::readLE32 (p) : ByteOrder::readBE32 (p);
                        std::memcpy (&s, &u, sizeof (float));
                    }
                    else if (bitsPerSample == 8)
                    {
                        s = static_cast<int8_t> (p[0]) / 128.0f;
                    }
                    else if (bitsPerSample == 16)
                    {
                        const int16_t v = static_cast<int16_t> (littleEndian ? ByteOrder::readLE16 (p) : ByteOrder::readBE16 (p));
                        s = static_cast<float> (v) / 32768.0f;
                    }
                    else if (bitsPerSample == 24)
                    {
                        int32_t v = littleEndian
                            ? (static_cast<int32_t> (p[0]) | (static_cast<int32_t> (p[1]) << 8) | (static_cast<int32_t> (p[2]) << 16))
                            : ((static_cast<int32_t> (p[0]) << 16) | (static_cast<int32_t> (p[1]) << 8) | static_cast<int32_t> (p[2]));
                        if (v & 0x800000) v |= ~0xffffff;
                        s = static_cast<float> (v) / 8388608.0f;
                    }
                    else if (bitsPerSample == 32)
                    {
                        const int32_t v = static_cast<int32_t> (littleEndian ? ByteOrder::readLE32 (p) : ByteOrder::readBE32 (p));
                        s = static_cast<float> (static_cast<double> (v) / 2147483648.0);
                    }

                    destChannels[ch][dstOff + i] = s;
                }

                if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                    destChannels[1][dstOff + i] = destChannels[0][dstOff + i];
            }
            return true;
        }
    };

    class AiffWriter final : public AudioFileWriter
    {
    public:
        std::ofstream out;
        uint64_t framesWritten = 0;
        uint64_t commFramesPos = 0;
        uint64_t ssndSizePos = 0;
        MetadataMap meta;
        bool finalized = false;

        ~AiffWriter() override { finalize(); }

        bool write (const float* const* channels, int numSamples) override
        {
            if (! out || numSamples <= 0)
                return static_cast<bool> (out);

            const int bps = bitsPerSample / 8;
            std::vector<uint8_t> buf (static_cast<size_t> (numSamples * numChannels * bps));
            uint8_t* dst = buf.data();

            for (int i = 0; i < numSamples; ++i)
            {
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float s = channels[ch] ? channels[ch][i] : 0.0f;
                    if (bitsPerSample == 8)
                    {
                        dst[0] = static_cast<uint8_t> (static_cast<int8_t> (clamp (-128, 127, roundToInt (s * 128.0f))));
                    }
                    else if (bitsPerSample == 16)
                    {
                        const int v = clamp (-32768, 32767, static_cast<int> (std::lround (static_cast<double> (s) * 32768.0)));
                        ByteOrder::writeBE16 (dst, static_cast<uint16_t> (static_cast<int16_t> (v)));
                    }
                    else if (bitsPerSample == 24)
                    {
                        const int32_t v = clamp (-8388608, 8388607, static_cast<int32_t> (std::llround (static_cast<double> (s) * 8388608.0)));
                        dst[0] = static_cast<uint8_t> ((v >> 16) & 0xff);
                        dst[1] = static_cast<uint8_t> ((v >> 8) & 0xff);
                        dst[2] = static_cast<uint8_t> (v & 0xff);
                    }
                    else if (bitsPerSample == 32)
                    {
                        if (usesFloatingPointData)
                        {
                            uint32_t u = 0;
                            std::memcpy (&u, &s, sizeof (float));
                            ByteOrder::writeBE32 (dst, u);
                        }
                        else
                        {
                            const double clamped = clamp (-1.0, 1.0 - (1.0 / 2147483648.0), static_cast<double> (s));
                            const int32_t v = static_cast<int32_t> (std::llround (clamped * 2147483648.0));
                            ByteOrder::writeBE32 (dst, static_cast<uint32_t> (v));
                        }
                    }
                    dst += bps;
                }
            }

            out.write (reinterpret_cast<const char*> (buf.data()), static_cast<std::streamsize> (buf.size()));
            if (! out)
                return false;

            framesWritten += static_cast<uint64_t> (numSamples);
            return true;
        }

        bool finalize() override
        {
            if (finalized || ! out)
                return true;
            finalized = true;

            const uint64_t sampleBytes = framesWritten * static_cast<uint64_t> (numChannels * (bitsPerSample / 8));
            if ((sampleBytes & 1u) != 0)
                out.put ('\0');

            // Optional AIFF MARK chunk
            auto getMeta = [this] (const std::string& k) -> std::string {
                auto it = meta.find (k);
                return it != meta.end() ? it->second : std::string();
            };
            int numCues = 0;
            try { if (auto s = getMeta ("NumCuePoints"); ! s.empty()) numCues = std::stoi (s); } catch (...) {}
            if (numCues > 0)
            {
                std::map<uint32_t, std::string> labels;
                int numLbls = 0;
                try { if (auto s = getMeta ("NumCueLabels"); ! s.empty()) numLbls = std::stoi (s); } catch (...) {}
                for (int i = 0; i < numLbls; ++i)
                {
                    uint32_t cid = static_cast<uint32_t> (i + 1);
                    try { if (auto s = getMeta ("CueLabel" + std::to_string (i) + "Identifier"); ! s.empty()) cid = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    labels[cid] = getMeta ("CueLabel" + std::to_string (i) + "Text");
                }
                std::vector<uint8_t> markBody;
                uint8_t cnt[2];
                ByteOrder::writeBE16 (cnt, static_cast<uint16_t> (min (numCues, 65535)));
                markBody.insert (markBody.end(), cnt, cnt + 2);
                for (int i = 0; i < min (numCues, 65535); ++i)
                {
                    uint32_t cid = static_cast<uint32_t> (i + 1);
                    uint32_t offset = 0;
                    try { if (auto s = getMeta ("Cue" + std::to_string (i) + "Identifier"); ! s.empty()) cid = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta ("Cue" + std::to_string (i) + "Offset"); ! s.empty()) offset = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    const std::string name = labels.count (cid) ? labels[cid].substr (0, 255) : std::string();
                    uint8_t entry[7];
                    ByteOrder::writeBE16 (entry, static_cast<uint16_t> (cid));
                    ByteOrder::writeBE32 (entry + 2, offset);
                    entry[6] = static_cast<uint8_t> (name.size());
                    markBody.insert (markBody.end(), entry, entry + 7);
                    markBody.insert (markBody.end(), name.begin(), name.end());
                    if ((name.size() & 1u) == 0)
                        markBody.push_back (0); // Pascal string padded to even total length
                }
                uint8_t mhdr[8] = { 'M','A','R','K', 0,0,0,0 };
                ByteOrder::writeBE32 (mhdr + 4, static_cast<uint32_t> (markBody.size()));
                out.write (reinterpret_cast<const char*> (mhdr), 8);
                out.write (reinterpret_cast<const char*> (markBody.data()), static_cast<std::streamsize> (markBody.size()));
                if ((markBody.size() & 1u) != 0)
                    out.put ('\0');
            }

            const uint64_t endPos = static_cast<uint64_t> (out.tellp());
            uint8_t b[4] {};

            ByteOrder::writeBE32 (b, static_cast<uint32_t> (endPos - 8));
            out.seekp (4, std::ios::beg);
            out.write (reinterpret_cast<const char*> (b), 4);

            ByteOrder::writeBE32 (b, static_cast<uint32_t> (framesWritten));
            out.seekp (static_cast<std::streamoff> (commFramesPos), std::ios::beg);
            out.write (reinterpret_cast<const char*> (b), 4);

            ByteOrder::writeBE32 (b, static_cast<uint32_t> (sampleBytes + 8));
            out.seekp (static_cast<std::streamoff> (ssndSizePos), std::ios::beg);
            out.write (reinterpret_cast<const char*> (b), 4);
            out.flush();
            return static_cast<bool> (out);
        }
    };

    class AiffCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "AIFF file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".aif", ".aiff", ".aifc" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 8, 16, 24, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return true; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            if (bytes.size() < 12 || std::memcmp (bytes.data(), "FORM", 4) != 0)
                return nullptr;

            const bool isAiff = std::memcmp (bytes.data() + 8, "AIFF", 4) == 0;
            const bool isAifc = std::memcmp (bytes.data() + 8, "AIFC", 4) == 0;
            if (! isAiff && ! isAifc)
                return nullptr;

            auto reader = std::make_unique<AiffReader>();
            reader->formatName = "AIFF file";
            reader->fileData.assign (bytes.begin(), bytes.end());

            bool hasComm = false, hasSsnd = false;
            size_t pos = 12;

            while (pos + 8 <= bytes.size())
            {
                const char* id = reinterpret_cast<const char*> (bytes.data() + pos);
                const uint32_t chunkSize = ByteOrder::readBE32 (bytes.data() + pos + 4);
                pos += 8;
                const size_t chunkLen = min (static_cast<size_t> (chunkSize), bytes.size() - pos);

                if (std::memcmp (id, "COMM", 4) == 0 && chunkLen >= 18)
                {
                    const uint8_t* p = bytes.data() + pos;
                    reader->numChannels     = static_cast<int> (ByteOrder::readBE16 (p));
                    reader->lengthInSamples = static_cast<int64_t> (ByteOrder::readBE32 (p + 2));
                    reader->bitsPerSample   = static_cast<int> (ByteOrder::readBE16 (p + 6));
                    reader->sampleRate      = readExtended80 (p + 8);

                    if (isAifc && chunkLen >= 22)
                    {
                        const char* comp = reinterpret_cast<const char*> (p + 18);
                        if (std::memcmp (comp, "NONE", 4) == 0 || std::memcmp (comp, "twos", 4) == 0)
                            reader->littleEndian = false;
                        else if (std::memcmp (comp, "sowt", 4) == 0)
                            reader->littleEndian = true;
                        else if (std::memcmp (comp, "fl32", 4) == 0 || std::memcmp (comp, "FL32", 4) == 0)
                            reader->usesFloatingPointData = true;
                        else
                            return nullptr;   // unsupported AIFC compression
                    }
                    hasComm = true;
                }
                else if (std::memcmp (id, "SSND", 4) == 0 && chunkLen >= 8)
                {
                    const uint32_t offset = ByteOrder::readBE32 (bytes.data() + pos);
                    reader->dataOffset = pos + 8 + offset;
                    hasSsnd = true;
                }
                else if (std::memcmp (id, "MARK", 4) == 0 && chunkLen >= 2)
                {
                    const uint8_t* p = bytes.data() + pos;
                    const uint16_t count = ByteOrder::readBE16 (p);
                    size_t mp = 2;
                    uint16_t parsed = 0;
                    for (uint16_t i = 0; i < count && mp + 7 <= chunkLen; ++i)
                    {
                        const uint16_t mid = ByteOrder::readBE16 (p + mp);
                        const uint32_t mpos = ByteOrder::readBE32 (p + mp + 2);
                        const uint8_t nameLen = p[mp + 6];
                        mp += 7;
                        if (mp + nameLen > chunkLen) break;
                        reader->metadata["Cue" + std::to_string (parsed) + "Identifier"] = std::to_string (mid);
                        reader->metadata["Cue" + std::to_string (parsed) + "Offset"]     = std::to_string (mpos);
                        reader->metadata["CueLabel" + std::to_string (parsed) + "Identifier"] = std::to_string (mid);
                        reader->metadata["CueLabel" + std::to_string (parsed) + "Text"] = std::string (reinterpret_cast<const char*> (p + mp), nameLen);
                        mp += nameLen + ((nameLen & 1u) == 0 ? 1u : 0u);   // Pascal string total length padded to even
                        ++parsed;
                    }
                    if (parsed > 0)
                    {
                        reader->metadata["NumCuePoints"] = std::to_string (parsed);
                        reader->metadata["NumCueLabels"] = std::to_string (parsed);
                    }
                }

                pos += chunkLen + (chunkLen & 1u);
            }

            if (! hasComm || ! hasSsnd || reader->numChannels <= 0 || reader->sampleRate <= 0.0)
                return nullptr;

            return reader;
        }

        std::unique_ptr<AudioFileWriter> createFileWriter (const std::filesystem::path& path,
                                                           const AudioWriteOptions& opt) const override
        {
            if (opt.numChannels <= 0 || opt.sampleRate <= 0.0
                || (opt.bitsPerSample != 8 && opt.bitsPerSample != 16 && opt.bitsPerSample != 24 && opt.bitsPerSample != 32))
                return nullptr;

            auto w = std::make_unique<AiffWriter>();
            w->out.open (path, std::ios::binary | std::ios::trunc);
            if (! w->out)
                return nullptr;

            w->sampleRate = opt.sampleRate;
            w->numChannels = opt.numChannels;
            w->bitsPerSample = opt.bitsPerSample;
            w->usesFloatingPointData = (opt.bitsPerSample == 32 && opt.floatingPoint);
            w->meta = opt.metadata;

            const bool useAifc = w->usesFloatingPointData;
            std::vector<uint8_t> hdr;
            auto push4 = [&hdr] (const char s[4]) { hdr.insert (hdr.end(), s, s + 4); };
            auto pushBE16 = [&hdr] (uint16_t v) { uint8_t b[2]; ByteOrder::writeBE16 (b, v); hdr.insert (hdr.end(), b, b + 2); };
            auto pushBE32 = [&hdr] (uint32_t v) { uint8_t b[4]; ByteOrder::writeBE32 (b, v); hdr.insert (hdr.end(), b, b + 4); };

            push4 ("FORM");
            pushBE32 (0);
            push4 (useAifc ? "AIFC" : "AIFF");

            push4 ("COMM");
            pushBE32 (useAifc ? 24u : 18u);
            pushBE16 (static_cast<uint16_t> (opt.numChannels));
            w->commFramesPos = hdr.size();
            pushBE32 (0);
            pushBE16 (static_cast<uint16_t> (opt.bitsPerSample));
            uint8_t extRate[10] {};
            writeExtended80 (extRate, opt.sampleRate);
            hdr.insert (hdr.end(), extRate, extRate + 10);
            if (useAifc)
            {
                push4 ("fl32");
                hdr.push_back (0);
                hdr.push_back (0);
            }

            push4 ("SSND");
            w->ssndSizePos = hdr.size();
            pushBE32 (8);
            pushBE32 (0);   // offset
            pushBE32 (0);   // blockSize

            w->out.write (reinterpret_cast<const char*> (hdr.data()), static_cast<std::streamsize> (hdr.size()));
            return w;
        }
    };
}

std::unique_ptr<AudioCodec> createAiffCodec()
{
    return std::make_unique<AiffCodec>();
}
}
