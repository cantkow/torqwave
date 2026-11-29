#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace tq
{
namespace
{
    constexpr uint16_t kFmtPcm        = 1;
    constexpr uint16_t kFmtFloat      = 3;
    constexpr uint16_t kFmtExtensible = 0xfffeu;

    // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT first 2 bytes == 3; PCM == 1
    std::string trimNulls (const uint8_t* p, size_t n)
    {
        while (n > 0 && (p[n - 1] == 0 || p[n - 1] == ' '))
            --n;
        return std::string (reinterpret_cast<const char*> (p), n);
    }

    class WavReader final : public AudioFileReader
    {
    public:
        std::vector<uint8_t> fileData;
        size_t dataOffset = 0;
        size_t dataBytes = 0;
        uint16_t audioFormat = 1;
        uint16_t blockAlign = 0;

        bool readSamples (float* const* destChannels, int numDestChannels,
                          int destStartSample, int64_t startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0)
                return true;

            for (int ch = 0; ch < numDestChannels; ++ch)
                if (destChannels[ch])
                    std::memset (destChannels[ch] + destStartSample, 0, static_cast<size_t> (numSamples) * sizeof (float));

            if (numChannels <= 0 || blockAlign == 0 || startSampleInFile >= lengthInSamples)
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
            const int bytesPerSample = bitsPerSample / 8;
            const int copyCh = min (numDestChannels, numChannels);

            for (int i = 0; i < count; ++i)
            {
                const size_t frameOff = dataOffset + static_cast<size_t> (srcStart + i) * blockAlign;
                if (frameOff + blockAlign > fileData.size())
                    break;

                for (int ch = 0; ch < copyCh; ++ch)
                {
                    if (! destChannels[ch])
                        continue;

                    const uint8_t* p = fileData.data() + frameOff + static_cast<size_t> (ch * bytesPerSample);
                    float sample = 0.0f;

                    if (audioFormat == kFmtFloat && bitsPerSample == 32)
                    {
                        const uint32_t u = ByteOrder::readLE32 (p);
                        std::memcpy (&sample, &u, sizeof (float));
                    }
                    else if (audioFormat == kFmtFloat && bitsPerSample == 64)
                    {
                        const uint64_t u = ByteOrder::readLE64 (p);
                        double d = 0.0;
                        std::memcpy (&d, &u, sizeof (double));
                        sample = static_cast<float> (d);
                    }
                    else if (bitsPerSample == 8)
                    {
                        sample = static_cast<float> (static_cast<int> (p[0]) - 128) / 128.0f;
                    }
                    else if (bitsPerSample == 16)
                    {
                        const int16_t s = static_cast<int16_t> (ByteOrder::readLE16 (p));
                        sample = static_cast<float> (s) / 32768.0f;
                    }
                    else if (bitsPerSample == 24)
                    {
                        int32_t s = static_cast<int32_t> (p[0])
                                  | (static_cast<int32_t> (p[1]) << 8)
                                  | (static_cast<int32_t> (p[2]) << 16);
                        if (s & 0x800000) s |= ~0xffffff;
                        sample = static_cast<float> (s) / 8388608.0f;
                    }
                    else if (bitsPerSample == 32)
                    {
                        const int32_t s = static_cast<int32_t> (ByteOrder::readLE32 (p));
                        sample = static_cast<float> (static_cast<double> (s) / 2147483648.0);
                    }

                    destChannels[ch][dstOff + i] = sample;
                }

                // Mono -> stereo duplication when destination has 2 channels and file has 1
                if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                    destChannels[1][dstOff + i] = destChannels[0][dstOff + i];
            }

            return true;
        }
    };

    class WavWriter final : public AudioFileWriter
    {
    public:
        std::ofstream out;
        uint64_t dataBytesWritten = 0;
        uint64_t dataChunkSizePos = 0;
        MetadataMap meta;
        bool finalized = false;

        ~WavWriter() override { finalize(); }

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
                    if (usesFloatingPointData && bitsPerSample == 32)
                    {
                        uint32_t u = 0;
                        std::memcpy (&u, &s, sizeof (float));
                        ByteOrder::writeLE32 (dst, u);
                    }
                    else if (bitsPerSample == 8)
                    {
                        const int v = clamp (-128, 127, roundToInt (s * 128.0f)) + 128;
                        dst[0] = static_cast<uint8_t> (v);
                    }
                    else if (bitsPerSample == 16)
                    {
                        const int v = clamp (-32768, 32767, static_cast<int> (std::lround (static_cast<double> (s) * 32768.0)));
                        ByteOrder::writeLE16 (dst, static_cast<uint16_t> (static_cast<int16_t> (v)));
                    }
                    else if (bitsPerSample == 24)
                    {
                        const int32_t v = clamp (-8388608, 8388607, static_cast<int32_t> (std::llround (static_cast<double> (s) * 8388608.0)));
                        dst[0] = static_cast<uint8_t> (v & 0xff);
                        dst[1] = static_cast<uint8_t> ((v >> 8) & 0xff);
                        dst[2] = static_cast<uint8_t> ((v >> 16) & 0xff);
                    }
                    else if (bitsPerSample == 32)
                    {
                        const double clamped = clamp (-1.0, 1.0 - (1.0 / 2147483648.0), static_cast<double> (s));
                        const int32_t v = static_cast<int32_t> (std::llround (clamped * 2147483648.0));
                        ByteOrder::writeLE32 (dst, static_cast<uint32_t> (v));
                    }
                    dst += bps;
                }
            }

            out.write (reinterpret_cast<const char*> (buf.data()), static_cast<std::streamsize> (buf.size()));
            if (! out)
                return false;

            dataBytesWritten += buf.size();
            return true;
        }

        bool finalize() override
        {
            if (finalized || ! out)
                return true;
            finalized = true;

            // Pad odd data chunk length
            if ((dataBytesWritten & 1u) != 0)
                out.put ('\0');

            // Write optional LIST/INFO metadata chunk
            std::vector<uint8_t> infoChunk;
            auto appendInfo = [&infoChunk] (const char id[4], const std::string& val) {
                if (val.empty()) return;
                infoChunk.insert (infoChunk.end(), id, id + 4);
                const uint32_t sz = static_cast<uint32_t> (val.size() + 1);
                uint8_t b[4] {};
                ByteOrder::writeLE32 (b, sz);
                infoChunk.insert (infoChunk.end(), b, b + 4);
                infoChunk.insert (infoChunk.end(), val.begin(), val.end());
                infoChunk.push_back (0);
                if ((sz & 1u) != 0) infoChunk.push_back (0);
            };

            for (const auto& [k, v] : meta)
            {
                if (k.size() == 4 && k[0] == 'I')
                    appendInfo (k.c_str(), v);
            }

            if (! infoChunk.empty())
            {
                uint8_t listHdr[12] = { 'L','I','S','T', 0,0,0,0, 'I','N','F','O' };
                ByteOrder::writeLE32 (listHdr + 4, static_cast<uint32_t> (4 + infoChunk.size()));
                out.write (reinterpret_cast<const char*> (listHdr), 12);
                out.write (reinterpret_cast<const char*> (infoChunk.data()), static_cast<std::streamsize> (infoChunk.size()));
            }

            const auto endPos = static_cast<uint64_t> (out.tellp());
            const uint32_t riffSize = static_cast<uint32_t> (min (endPos - 8, static_cast<uint64_t> (0xffffffffu)));
            const uint32_t dataSize = static_cast<uint32_t> (min (dataBytesWritten, static_cast<uint64_t> (0xffffffffu)));

            uint8_t szBuf[4] {};
            ByteOrder::writeLE32 (szBuf, riffSize);
            out.seekp (4, std::ios::beg);
            out.write (reinterpret_cast<const char*> (szBuf), 4);

            ByteOrder::writeLE32 (szBuf, dataSize);
            out.seekp (static_cast<std::streamoff> (dataChunkSizePos), std::ios::beg);
            out.write (reinterpret_cast<const char*> (szBuf), 4);
            out.flush();
            return static_cast<bool> (out);
        }
    };

    class WavCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "WAV file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".wav", ".bwf", ".wave" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 8, 16, 24, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return true; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            if (bytes.size() < 12)
                return nullptr;

            const bool isRiff = std::memcmp (bytes.data(), "RIFF", 4) == 0;
            const bool isRf64 = std::memcmp (bytes.data(), "RF64", 4) == 0;
            if ((! isRiff && ! isRf64) || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
                return nullptr;

            auto reader = std::make_unique<WavReader>();
            reader->formatName = "WAV file";
            reader->fileData.assign (bytes.begin(), bytes.end());

            uint64_t rf64DataSize = 0;
            bool hasFmt = false, hasData = false;

            size_t pos = 12;
            while (pos + 8 <= bytes.size())
            {
                const char* id = reinterpret_cast<const char*> (bytes.data() + pos);
                uint32_t chunkSize = ByteOrder::readLE32 (bytes.data() + pos + 4);
                pos += 8;
                const size_t avail = bytes.size() - pos;
                const size_t chunkLen = min (static_cast<size_t> (chunkSize), avail);

                if (std::memcmp (id, "ds64", 4) == 0 && chunkLen >= 24)
                {
                    rf64DataSize = ByteOrder::readLE64 (bytes.data() + pos + 8);
                }
                else if (std::memcmp (id, "fmt ", 4) == 0 && chunkLen >= 16)
                {
                    uint16_t fmtTag = ByteOrder::readLE16 (bytes.data() + pos);
                    reader->numChannels   = ByteOrder::readLE16 (bytes.data() + pos + 2);
                    reader->sampleRate    = static_cast<double> (ByteOrder::readLE32 (bytes.data() + pos + 4));
                    reader->blockAlign    = ByteOrder::readLE16 (bytes.data() + pos + 12);
                    reader->bitsPerSample = ByteOrder::readLE16 (bytes.data() + pos + 14);

                    if (fmtTag == kFmtExtensible && chunkLen >= 40)
                        fmtTag = ByteOrder::readLE16 (bytes.data() + pos + 24);

                    if (fmtTag != kFmtPcm && fmtTag != kFmtFloat)
                        return nullptr;

                    reader->audioFormat = fmtTag;
                    reader->usesFloatingPointData = (fmtTag == kFmtFloat);
                    hasFmt = true;
                }
                else if (std::memcmp (id, "data", 4) == 0)
                {
                    reader->dataOffset = pos;
                    const uint64_t sz = (isRf64 && chunkSize == 0xffffffffu) ? rf64DataSize : chunkLen;
                    reader->dataBytes = static_cast<size_t> (min (sz, static_cast<uint64_t> (avail)));
                    hasData = true;
                }
                else if (std::memcmp (id, "bext", 4) == 0 && chunkLen >= 348)
                {
                    const uint8_t* p = bytes.data() + pos;
                    reader->metadata["bwav description"]       = trimNulls (p + 0, 256);
                    reader->metadata["bwav originator"]        = trimNulls (p + 256, 32);
                    reader->metadata["bwav originator ref"]    = trimNulls (p + 288, 32);
                    reader->metadata["bwav origination date"]  = trimNulls (p + 320, 10);
                    reader->metadata["bwav origination time"]  = trimNulls (p + 330, 8);
                    const uint64_t timeRef = ByteOrder::readLE64 (p + 338);
                    reader->metadata["bwav time reference"]    = std::to_string (timeRef);
                }
                else if (std::memcmp (id, "LIST", 4) == 0 && chunkLen >= 4)
                {
                    const uint8_t* list = bytes.data() + pos;
                    if (std::memcmp (list, "INFO", 4) == 0)
                    {
                        size_t lp = 4;
                        while (lp + 8 <= chunkLen)
                        {
                            const std::string subId (reinterpret_cast<const char*> (list + lp), 4);
                            const uint32_t subLen = ByteOrder::readLE32 (list + lp + 4);
                            lp += 8;
                            if (lp + subLen > chunkLen) break;
                            reader->metadata[subId] = trimNulls (list + lp, subLen);
                            lp += subLen + (subLen & 1u);
                        }
                    }
                    else if (std::memcmp (list, "adtl", 4) == 0)
                    {
                        size_t lp = 4;
                        int idx = 0;
                        while (lp + 8 <= chunkLen)
                        {
                            const char* subId = reinterpret_cast<const char*> (list + lp);
                            const uint32_t subLen = ByteOrder::readLE32 (list + lp + 4);
                            lp += 8;
                            if (lp + subLen > chunkLen) break;
                            if (std::memcmp (subId, "labl", 4) == 0 && subLen >= 4)
                            {
                                const uint32_t cueId = ByteOrder::readLE32 (list + lp);
                                reader->metadata["CueLabel" + std::to_string (idx) + "Identifier"] = std::to_string (cueId);
                                reader->metadata["CueLabel" + std::to_string (idx) + "Text"] = trimNulls (list + lp + 4, subLen - 4);
                                ++idx;
                            }
                            lp += subLen + (subLen & 1u);
                        }
                        if (idx > 0)
                            reader->metadata["NumCueLabels"] = std::to_string (idx);
                    }
                }
                else if (std::memcmp (id, "cue ", 4) == 0 && chunkLen >= 4)
                {
                    const uint8_t* p = bytes.data() + pos;
                    const uint32_t numCues = ByteOrder::readLE32 (p);
                    const uint32_t availCues = static_cast<uint32_t> ((chunkLen - 4) / 24);
                    const uint32_t count = min (numCues, availCues);
                    reader->metadata["NumCuePoints"] = std::to_string (count);
                    for (uint32_t i = 0; i < count; ++i)
                    {
                        const uint8_t* entry = p + 4 + i * 24;
                        reader->metadata["Cue" + std::to_string (i) + "Identifier"] = std::to_string (ByteOrder::readLE32 (entry));
                        reader->metadata["Cue" + std::to_string (i) + "Offset"]     = std::to_string (ByteOrder::readLE32 (entry + 20));
                    }
                }

                pos += chunkLen + (chunkLen & 1u);
            }

            if (! hasFmt || ! hasData || reader->numChannels <= 0 || reader->blockAlign == 0 || reader->sampleRate <= 0.0)
                return nullptr;

            reader->lengthInSamples = static_cast<int64_t> (reader->dataBytes / reader->blockAlign);
            return reader;
        }

        std::unique_ptr<AudioFileWriter> createFileWriter (const std::filesystem::path& path,
                                                           const AudioWriteOptions& opt) const override
        {
            if (opt.numChannels <= 0 || opt.sampleRate <= 0.0
                || (opt.bitsPerSample != 8 && opt.bitsPerSample != 16 && opt.bitsPerSample != 24 && opt.bitsPerSample != 32))
                return nullptr;

            auto w = std::make_unique<WavWriter>();
            w->out.open (path, std::ios::binary | std::ios::trunc);
            if (! w->out)
                return nullptr;

            w->sampleRate = opt.sampleRate;
            w->numChannels = opt.numChannels;
            w->bitsPerSample = opt.bitsPerSample;
            w->usesFloatingPointData = (opt.bitsPerSample == 32 && (opt.floatingPoint || true));
            if (opt.bitsPerSample == 32 && ! opt.floatingPoint)
                w->usesFloatingPointData = true;   // 32-bit WAV defaults to IEEE float in Torqwave
            w->meta = opt.metadata;

            const uint16_t fmtTag = w->usesFloatingPointData ? kFmtFloat : kFmtPcm;
            const uint16_t blockAlign = static_cast<uint16_t> (opt.numChannels * (opt.bitsPerSample / 8));
            const uint32_t byteRate = static_cast<uint32_t> (std::lround (opt.sampleRate)) * blockAlign;

            uint8_t header[44] = {
                'R','I','F','F', 0,0,0,0, 'W','A','V','E',
                'f','m','t',' ', 16,0,0,0,
                0,0, 0,0, 0,0,0,0, 0,0,0,0, 0,0, 0,0,
                'd','a','t','a', 0,0,0,0
            };
            ByteOrder::writeLE16 (header + 20, fmtTag);
            ByteOrder::writeLE16 (header + 22, static_cast<uint16_t> (opt.numChannels));
            ByteOrder::writeLE32 (header + 24, static_cast<uint32_t> (std::lround (opt.sampleRate)));
            ByteOrder::writeLE32 (header + 28, byteRate);
            ByteOrder::writeLE16 (header + 32, blockAlign);
            ByteOrder::writeLE16 (header + 34, static_cast<uint16_t> (opt.bitsPerSample));

            w->out.write (reinterpret_cast<const char*> (header), 44);
            w->dataChunkSizePos = 40;
            return w;
        }
    };
}

std::unique_ptr<AudioCodec> createWavCodec()
{
    return std::make_unique<WavCodec>();
}
}
