#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>

namespace tq
{
namespace
{
    constexpr uint16_t kFmtPcm        = 1;
    constexpr uint16_t kFmtFloat      = 3;
    constexpr uint16_t kFmtExtensible = 0xfffeu;

    // Vorbis ACM format tags used by Ogg-in-WAV containers (e.g. FL Studio factory pack .wav files)
    constexpr bool isOggVorbisFmtTag (uint16_t tag) noexcept
    {
        return tag == 0x674fu || tag == 0x6750u || tag == 0x6751u
            || tag == 0x6770u || tag == 0x6771u;
    }

    bool isOggVorbisFmtChunk (const uint8_t* p, size_t chunkLen) noexcept
    {
        return chunkLen >= 16 && isOggVorbisFmtTag (ByteOrder::readLE16 (p));
    }

    std::unique_ptr<AudioFileReader> openEmbeddedOggVorbis (std::span<const uint8_t> dataSlice,
                                                            const MetadataMap& wavMetadata)
    {
        if (dataSlice.size() < 4 || std::memcmp (dataSlice.data(), "OggS", 4) != 0)
            return nullptr;

        auto oggCodec = createOggVorbisCodec();
        if (! oggCodec)
            return nullptr;

        auto oggReader = oggCodec->openMemory (dataSlice);
        if (! oggReader)
            return nullptr;

        // Preserve WAV container metadata (smpl, cue, LIST/INFO, bext) alongside Vorbis comments
        for (const auto& [k, v] : wavMetadata)
            oggReader->metadata.emplace (k, v);

        return oggReader;
    }

    // Trailing 14 bytes shared by KSDATAFORMAT_SUBTYPE_PCM and KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
    constexpr uint8_t kSubFormatGuidTail[14] = {
        0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71
    };

    bool validateExtensibleSubFormat (const uint8_t* guid16, uint16_t& outSubFmt) noexcept
    {
        if (std::memcmp (guid16 + 2, kSubFormatGuidTail, 14) != 0)
            return false;
        const uint16_t tag = ByteOrder::readLE16 (guid16);
        if (tag != kFmtPcm && tag != kFmtFloat)
            return false;
        outSubFmt = tag;
        return true;
    }

    std::string trimNulls (const uint8_t* p, size_t n)
    {
        while (n > 0 && (p[n - 1] == 0 || p[n - 1] == ' '))
            --n;
        return std::string (reinterpret_cast<const char*> (p), n);
    }

    std::string formatHundredths (int16_t v)
    {
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%.2f", static_cast<double> (v) / 100.0);
        return std::string (buf);
    }

    bool parseFmtChunk (const uint8_t* p, size_t chunkLen,
                        int& numChannels, double& sampleRate, uint16_t& blockAlign,
                        int& bitsPerSample, uint32_t& channelMask, uint16_t& audioFormat,
                        bool& usesFloat) noexcept
    {
        if (chunkLen < 16)
            return false;

        uint16_t fmtTag = ByteOrder::readLE16 (p + 0);
        numChannels   = ByteOrder::readLE16 (p + 2);
        sampleRate    = static_cast<double> (ByteOrder::readLE32 (p + 4));
        blockAlign    = ByteOrder::readLE16 (p + 12);
        bitsPerSample = ByteOrder::readLE16 (p + 14);

        if (fmtTag == kFmtExtensible)
        {
            if (chunkLen < 40)
                return false;
            channelMask = ByteOrder::readLE32 (p + 20);
            if (! validateExtensibleSubFormat (p + 24, fmtTag))
                return false;
        }
        else if (fmtTag != kFmtPcm && fmtTag != kFmtFloat)
        {
            return false;
        }

        const int bytesPerSample = (bitsPerSample + 7) / 8;
        if (numChannels <= 0 || sampleRate <= 0.0 || bitsPerSample <= 0 || bytesPerSample <= 0
            || blockAlign == 0
            || static_cast<uint32_t> (blockAlign) < static_cast<uint32_t> (numChannels) * static_cast<uint32_t> (bytesPerSample))
            return false;

        audioFormat = fmtTag;
        usesFloat = (fmtTag == kFmtFloat);
        return true;
    }

    void parseBextChunk (const uint8_t* p, size_t chunkLen, MetadataMap& metadata)
    {
        // EBU Tech 3285 fixed bext header is 602 bytes
        if (chunkLen < 602)
            return;

        metadata["bwav description"]      = trimNulls (p + 0, 256);
        metadata["bwav originator"]       = trimNulls (p + 256, 32);
        metadata["bwav originator ref"]   = trimNulls (p + 288, 32);
        metadata["bwav origination date"] = trimNulls (p + 320, 10);
        metadata["bwav origination time"] = trimNulls (p + 330, 8);
        const uint64_t timeRef = ByteOrder::readLE64 (p + 338);
        metadata["bwav time reference"]   = std::to_string (timeRef);

        const uint16_t version = ByteOrder::readLE16 (p + 346);
        if (version >= 2)
        {
            auto readLoud = [&] (size_t off, int minVal, int maxVal, const char* key)
            {
                const int16_t raw = static_cast<int16_t> (ByteOrder::readLE16 (p + off));
                if (raw != 0x7fff && raw >= minVal && raw <= maxVal)
                    metadata[key] = formatHundredths (raw);
            };
            readLoud (412, -9999, 9999, "bwav loudness value");
            readLoud (414,     0, 9999, "bwav loudness range");
            readLoud (416, -9999, 9999, "bwav max true peak");
            readLoud (418, -9999, 9999, "bwav max momentary");
            readLoud (420, -9999, 9999, "bwav max short term");
        }

        if (chunkLen > 602)
            metadata["bwav coding history"] = trimNulls (p + 602, chunkLen - 602);
    }

    void parseListChunk (const uint8_t* list, size_t chunkLen, MetadataMap& metadata)
    {
        if (chunkLen < 4)
            return;

        if (std::memcmp (list, "INFO", 4) == 0)
        {
            size_t lp = 4;
            while (lp + 8 <= chunkLen)
            {
                const std::string subId (reinterpret_cast<const char*> (list + lp), 4);
                const uint32_t subLen = ByteOrder::readLE32 (list + lp + 4);
                lp += 8;
                if (subLen > chunkLen - lp) break;
                metadata[subId] = trimNulls (list + lp, subLen);
                const size_t adv = static_cast<size_t> (subLen) + (subLen & 1u);
                if (adv > chunkLen - lp) break;
                lp += adv;
            }
        }
        else if (std::memcmp (list, "adtl", 4) == 0)
        {
            size_t lp = 4;
            int lblIdx = 0;
            int rgnIdx = 0;
            while (lp + 8 <= chunkLen)
            {
                const char* subId = reinterpret_cast<const char*> (list + lp);
                const uint32_t subLen = ByteOrder::readLE32 (list + lp + 4);
                lp += 8;
                if (subLen > chunkLen - lp) break;
                if (std::memcmp (subId, "labl", 4) == 0 && subLen >= 4)
                {
                    const uint32_t cueId = ByteOrder::readLE32 (list + lp);
                    metadata["CueLabel" + std::to_string (lblIdx) + "Identifier"] = std::to_string (cueId);
                    metadata["CueLabel" + std::to_string (lblIdx) + "Text"] = trimNulls (list + lp + 4, subLen - 4);
                    ++lblIdx;
                }
                else if (std::memcmp (subId, "ltxt", 4) == 0 && subLen >= 20)
                {
                    const uint32_t cueId = ByteOrder::readLE32 (list + lp);
                    const uint32_t sampleLen = ByteOrder::readLE32 (list + lp + 4);
                    metadata["CueRegion" + std::to_string (rgnIdx) + "Identifier"] = std::to_string (cueId);
                    metadata["CueRegion" + std::to_string (rgnIdx) + "SampleLength"] = std::to_string (sampleLen);
                    metadata["CueRegion" + std::to_string (rgnIdx) + "Text"] = trimNulls (list + lp + 20, subLen - 20);
                    ++rgnIdx;
                }
                const size_t adv = static_cast<size_t> (subLen) + (subLen & 1u);
                if (adv > chunkLen - lp) break;
                lp += adv;
            }
            if (lblIdx > 0)
                metadata["NumCueLabels"] = std::to_string (lblIdx);
            if (rgnIdx > 0)
                metadata["NumCueRegions"] = std::to_string (rgnIdx);
        }
    }

    void parseSmplChunk (const uint8_t* p, size_t chunkLen, MetadataMap& metadata)
    {
        if (chunkLen < 36)
            return;

        metadata["MidiUnityNote"]     = std::to_string (ByteOrder::readLE32 (p + 12));
        metadata["MidiPitchFraction"] = std::to_string (ByteOrder::readLE32 (p + 16));
        const uint32_t numLoops = ByteOrder::readLE32 (p + 28);
        const uint32_t availLoops = static_cast<uint32_t> ((chunkLen - 36) / 24);
        const uint32_t count = min (numLoops, availLoops);
        metadata["NumSampleLoops"] = std::to_string (count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t* le = p + 36 + static_cast<size_t> (i) * 24u;
            const std::string pfx = "Loop" + std::to_string (i);
            metadata[pfx + "Type"]      = std::to_string (ByteOrder::readLE32 (le + 4));
            metadata[pfx + "Start"]     = std::to_string (ByteOrder::readLE32 (le + 8));
            metadata[pfx + "End"]       = std::to_string (ByteOrder::readLE32 (le + 12));
            metadata[pfx + "Fraction"]  = std::to_string (ByteOrder::readLE32 (le + 16));
            metadata[pfx + "PlayCount"] = std::to_string (ByteOrder::readLE32 (le + 20));
        }
    }

    void parseCueChunk (const uint8_t* p, size_t chunkLen, MetadataMap& metadata)
    {
        if (chunkLen < 4)
            return;

        const uint32_t numCues = ByteOrder::readLE32 (p);
        const uint32_t availCues = static_cast<uint32_t> ((chunkLen - 4) / 24);
        const uint32_t count = min (numCues, availCues);
        metadata["NumCuePoints"] = std::to_string (count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t* entry = p + 4 + static_cast<size_t> (i) * 24u;
            metadata["Cue" + std::to_string (i) + "Identifier"] = std::to_string (ByteOrder::readLE32 (entry));
            metadata["Cue" + std::to_string (i) + "Offset"]     = std::to_string (ByteOrder::readLE32 (entry + 20));
        }
    }

    void parseDs64Payload (const uint8_t* p, size_t chunkLen,
                           uint64_t& outRiffSize, uint64_t& outDataSize,
                           uint64_t& outSampleCount, std::map<std::string, uint64_t>& outTable)
    {
        if (chunkLen < 28)
            return;

        outRiffSize    = ByteOrder::readLE64 (p + 0);
        outDataSize    = ByteOrder::readLE64 (p + 8);
        outSampleCount = ByteOrder::readLE64 (p + 16);
        const uint32_t tableLen = ByteOrder::readLE32 (p + 24);
        const size_t maxEntries = min (static_cast<size_t> (tableLen), (chunkLen - 28) / 12);
        for (size_t i = 0; i < maxEntries; ++i)
        {
            const uint8_t* te = p + 28 + i * 12;
            outTable[std::string (reinterpret_cast<const char*> (te), 4)] = ByteOrder::readLE64 (te + 4);
        }
    }

    inline float decodeSample (const uint8_t* p, uint16_t audioFormat, int bitsPerSample) noexcept
    {
        if (audioFormat == kFmtFloat && bitsPerSample == 32)
        {
            float sample = 0.0f;
            const uint32_t u = ByteOrder::readLE32 (p);
            std::memcpy (&sample, &u, sizeof (float));
            return sample;
        }
        if (audioFormat == kFmtFloat && bitsPerSample == 64)
        {
            const uint64_t u = ByteOrder::readLE64 (p);
            double d = 0.0;
            std::memcpy (&d, &u, sizeof (double));
            return static_cast<float> (d);
        }
        if (bitsPerSample <= 8)
            return static_cast<float> (static_cast<int> (p[0]) - 128) / 128.0f;
        if (bitsPerSample <= 16)
        {
            const int16_t s = static_cast<int16_t> (ByteOrder::readLE16 (p));
            return static_cast<float> (s) / 32768.0f;
        }
        if (bitsPerSample <= 24)
        {
            int32_t s = static_cast<int32_t> (p[0])
                      | (static_cast<int32_t> (p[1]) << 8)
                      | (static_cast<int32_t> (p[2]) << 16);
            if (s & 0x800000) s |= ~0xffffff;
            return static_cast<float> (s) / 8388608.0f;
        }
        if (bitsPerSample <= 32)
        {
            const int32_t s = static_cast<int32_t> (ByteOrder::readLE32 (p));
            return static_cast<float> (static_cast<double> (s) / 2147483648.0);
        }
        return 0.0f;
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
            const int bytesPerSample = (bitsPerSample + 7) / 8;
            const int copyCh = min (numDestChannels, numChannels);
            if (bytesPerSample <= 0 || copyCh <= 0)
                return true;

            const size_t minFrameBytes = max (static_cast<size_t> (blockAlign),
                                              static_cast<size_t> (copyCh) * static_cast<size_t> (bytesPerSample));

            for (int i = 0; i < count; ++i)
            {
                const size_t frameIndex = static_cast<size_t> (srcStart + i);
                if (frameIndex > (fileData.size() - dataOffset) / blockAlign)
                    break;
                const size_t frameOff = dataOffset + frameIndex * blockAlign;
                if (frameOff > fileData.size() || minFrameBytes > fileData.size() - frameOff)
                    break;

                for (int ch = 0; ch < copyCh; ++ch)
                {
                    if (! destChannels[ch])
                        continue;

                    const uint8_t* p = fileData.data() + frameOff + static_cast<size_t> (ch * bytesPerSample);
                    destChannels[ch][dstOff + i] = decodeSample (p, audioFormat, bitsPerSample);
                }

                // Mono -> stereo duplication when destination has 2 channels and file has 1
                if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                    destChannels[1][dstOff + i] = destChannels[0][dstOff + i];
            }

            return true;
        }
    };

    /** Streaming file-backed WAV/RF64/BW64 reader that never loads multi-GB PCM into RAM. */
    class WavFileReader final : public AudioFileReader
    {
    public:
        std::filesystem::path filePath;
        mutable std::ifstream stream;
        mutable std::mutex ioMutex;
        uint64_t dataOffset = 0;
        uint64_t dataBytes = 0;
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
            const int bytesPerSample = (bitsPerSample + 7) / 8;
            const int copyCh = min (numDestChannels, numChannels);
            if (bytesPerSample <= 0 || copyCh <= 0)
                return true;

            const uint64_t byteOff = static_cast<uint64_t> (srcStart) * static_cast<uint64_t> (blockAlign);
            if (byteOff >= dataBytes)
                return true;
            const uint64_t maxAvailFrames = (dataBytes - byteOff) / static_cast<uint64_t> (blockAlign);
            const int framesToRead = static_cast<int> (min (static_cast<uint64_t> (count), maxAvailFrames));
            if (framesToRead <= 0)
                return true;

            std::lock_guard<std::mutex> lock (ioMutex);
            if (! stream.is_open())
                stream.open (filePath, std::ios::binary);
            if (! stream)
                return false;

            stream.clear();
            stream.seekg (static_cast<std::streamoff> (dataOffset + byteOff), std::ios::beg);
            if (! stream)
                return false;

            constexpr int kChunkFrames = 4096;
            std::vector<uint8_t> raw (static_cast<size_t> (min (framesToRead, kChunkFrames)) * static_cast<size_t> (blockAlign));

            int done = 0;
            while (done < framesToRead)
            {
                const int chunk = min (framesToRead - done, kChunkFrames);
                const size_t bytesNeeded = static_cast<size_t> (chunk) * static_cast<size_t> (blockAlign);
                stream.read (reinterpret_cast<char*> (raw.data()), static_cast<std::streamsize> (bytesNeeded));
                const auto gotBytes = static_cast<size_t> (stream.gcount());
                const int gotFrames = static_cast<int> (gotBytes / static_cast<size_t> (blockAlign));
                if (gotFrames <= 0)
                    break;

                for (int i = 0; i < gotFrames; ++i)
                {
                    const uint8_t* framePtr = raw.data() + static_cast<size_t> (i) * static_cast<size_t> (blockAlign);
                    for (int ch = 0; ch < copyCh; ++ch)
                    {
                        if (! destChannels[ch])
                            continue;
                        const uint8_t* p = framePtr + static_cast<size_t> (ch * bytesPerSample);
                        destChannels[ch][dstOff + done + i] = decodeSample (p, audioFormat, bitsPerSample);
                    }
                    if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                        destChannels[1][dstOff + done + i] = destChannels[0][dstOff + done + i];
                }

                done += gotFrames;
                if (gotFrames < chunk)
                    break;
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
        bool hasJunkPlaceholder = false;
        uint32_t junkPayloadSize = 0;
        bool useBw64 = false;
        MetadataMap meta;
        bool finalized = false;

        ~WavWriter() override { finalize(); }

        bool write (const float* const* channels, int numSamples) override
        {
            if (! out || numSamples <= 0)
                return static_cast<bool> (out);

            const int bps = (bitsPerSample + 7) / 8;
            std::vector<uint8_t> buf (static_cast<size_t> (numSamples) * static_cast<size_t> (numChannels) * static_cast<size_t> (bps));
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

            auto writeChunk = [this] (const char id[4], const std::vector<uint8_t>& body) {
                if (body.empty()) return;
                uint8_t hdr[8] = { static_cast<uint8_t> (id[0]), static_cast<uint8_t> (id[1]),
                                   static_cast<uint8_t> (id[2]), static_cast<uint8_t> (id[3]), 0, 0, 0, 0 };
                ByteOrder::writeLE32 (hdr + 4, static_cast<uint32_t> (body.size()));
                out.write (reinterpret_cast<const char*> (hdr), 8);
                out.write (reinterpret_cast<const char*> (body.data()), static_cast<std::streamsize> (body.size()));
                if ((body.size() & 1u) != 0)
                    out.put ('\0');
            };

            auto getMeta = [this] (const std::string& k) -> std::string {
                auto it = meta.find (k);
                return it != meta.end() ? it->second : std::string();
            };

            // 1. Optional Broadcast Wave (bext) chunk (602 bytes, EBU Tech 3285 v1)
            const std::string bDesc = getMeta ("bwav description");
            const std::string bOrig = getMeta ("bwav originator");
            const std::string bRef  = getMeta ("bwav originator ref");
            const std::string bDate = getMeta ("bwav origination date");
            const std::string bTime = getMeta ("bwav origination time");
            const std::string bTref = getMeta ("bwav time reference");
            if (! bDesc.empty() || ! bOrig.empty() || ! bRef.empty() || ! bDate.empty() || ! bTime.empty() || ! bTref.empty())
            {
                std::vector<uint8_t> bext (602, 0);
                auto putStr = [&bext] (size_t off, size_t maxLen, const std::string& s) {
                    const size_t n = min (maxLen, s.size());
                    if (n > 0) std::memcpy (bext.data() + off, s.data(), n);
                };
                putStr (0, 256, bDesc);
                putStr (256, 32, bOrig);
                putStr (288, 32, bRef);
                putStr (320, 10, bDate);
                putStr (330, 8, bTime);
                uint64_t trefVal = 0;
                if (! bTref.empty())
                {
                    try { trefVal = static_cast<uint64_t> (std::stoull (bTref)); } catch (...) { trefVal = 0; }
                }
                ByteOrder::writeLE64 (bext.data() + 338, trefVal);
                ByteOrder::writeLE16 (bext.data() + 346, 1); // BWF version 1
                writeChunk ("bext", bext);
            }

            // 2. Optional cue + LIST/adtl (labl + ltxt) chunks for markers & regions
            const std::string numCuesStr = getMeta ("NumCuePoints");
            int numCues = 0;
            if (! numCuesStr.empty())
            {
                try { numCues = std::stoi (numCuesStr); } catch (...) { numCues = 0; }
            }
            if (numCues > 0)
            {
                std::vector<uint8_t> cueBody (4u + static_cast<size_t> (numCues) * 24u, 0);
                ByteOrder::writeLE32 (cueBody.data(), static_cast<uint32_t> (numCues));
                for (int i = 0; i < numCues; ++i)
                {
                    const std::string pfx = "Cue" + std::to_string (i);
                    uint32_t cid = static_cast<uint32_t> (i + 1);
                    uint32_t offset = 0;
                    try { if (auto s = getMeta (pfx + "Identifier"); ! s.empty()) cid = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "Offset"); ! s.empty()) offset = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    uint8_t* e = cueBody.data() + 4 + static_cast<size_t> (i) * 24u;
                    ByteOrder::writeLE32 (e + 0, cid);
                    ByteOrder::writeLE32 (e + 4, offset);
                    std::memcpy (e + 8, "data", 4);
                    ByteOrder::writeLE32 (e + 12, 0);
                    ByteOrder::writeLE32 (e + 16, 0);
                    ByteOrder::writeLE32 (e + 20, offset);
                }
                writeChunk ("cue ", cueBody);

                std::vector<uint8_t> adtl;
                adtl.insert (adtl.end(), { 'a','d','t','l' });
                int numLabels = 0;
                try { if (auto s = getMeta ("NumCueLabels"); ! s.empty()) numLabels = std::stoi (s); } catch (...) {}
                for (int i = 0; i < numLabels; ++i)
                {
                    const std::string pfx = "CueLabel" + std::to_string (i);
                    uint32_t cid = static_cast<uint32_t> (i + 1);
                    try { if (auto s = getMeta (pfx + "Identifier"); ! s.empty()) cid = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    const std::string txt = getMeta (pfx + "Text");
                    const uint32_t subSz = static_cast<uint32_t> (4u + txt.size() + 1u);
                    uint8_t h[12] = { 'l','a','b','l', 0,0,0,0, 0,0,0,0 };
                    ByteOrder::writeLE32 (h + 4, subSz);
                    ByteOrder::writeLE32 (h + 8, cid);
                    adtl.insert (adtl.end(), h, h + 12);
                    adtl.insert (adtl.end(), txt.begin(), txt.end());
                    adtl.push_back (0);
                    if ((subSz & 1u) != 0) adtl.push_back (0);
                }
                int numRegions = 0;
                try { if (auto s = getMeta ("NumCueRegions"); ! s.empty()) numRegions = std::stoi (s); } catch (...) {}
                for (int i = 0; i < numRegions; ++i)
                {
                    const std::string pfx = "CueRegion" + std::to_string (i);
                    uint32_t cid = static_cast<uint32_t> (i + 1);
                    uint32_t slen = 0;
                    try { if (auto s = getMeta (pfx + "Identifier"); ! s.empty()) cid = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "SampleLength"); ! s.empty()) slen = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    const std::string txt = getMeta (pfx + "Text");
                    const uint32_t subSz = static_cast<uint32_t> (20u + txt.size() + 1u);
                    uint8_t h[28] = {};
                    std::memcpy (h, "ltxt", 4);
                    ByteOrder::writeLE32 (h + 4, subSz);
                    ByteOrder::writeLE32 (h + 8, cid);
                    ByteOrder::writeLE32 (h + 12, slen);
                    std::memcpy (h + 16, "rgn ", 4);
                    adtl.insert (adtl.end(), h, h + 28);
                    adtl.insert (adtl.end(), txt.begin(), txt.end());
                    adtl.push_back (0);
                    if ((subSz & 1u) != 0) adtl.push_back (0);
                }
                if (adtl.size() > 4)
                    writeChunk ("LIST", adtl);
            }

            // 3. Optional ASWG iXML metadata chunk (when any "aswg *" metadata key is supplied)
            std::string aswgFields;
            for (const auto& [k, v] : meta)
            {
                if (k.size() > 5 && k.compare (0, 5, "aswg ") == 0 && ! v.empty())
                {
                    const std::string tag = k.substr (5);
                    aswgFields += "<" + tag + ">" + v + "</" + tag + ">";
                }
            }
            if (! aswgFields.empty())
            {
                const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><BWFXML><ASWG>" + aswgFields + "</ASWG></BWFXML>";
                std::vector<uint8_t> ixml (xml.begin(), xml.end());
                ixml.push_back (0);
                writeChunk ("iXML", ixml);
            }

            // 4. Optional sampler (smpl) chunk (MIDI unity note + sample loops)
            const std::string unityStr = getMeta ("MidiUnityNote");
            const std::string numLoopsStr = getMeta ("NumSampleLoops");
            if (! unityStr.empty() || ! numLoopsStr.empty())
            {
                uint32_t unityNote = 60, pitchFrac = 0, numLoops = 0;
                try { if (! unityStr.empty()) unityNote = static_cast<uint32_t> (std::stoul (unityStr)); } catch (...) {}
                try { if (auto s = getMeta ("MidiPitchFraction"); ! s.empty()) pitchFrac = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                try { if (! numLoopsStr.empty()) numLoops = static_cast<uint32_t> (std::stoul (numLoopsStr)); } catch (...) {}
                std::vector<uint8_t> smpl (36u + static_cast<size_t> (numLoops) * 24u, 0);
                ByteOrder::writeLE32 (smpl.data() + 8, static_cast<uint32_t> (std::llround (1e9 / max (1.0, sampleRate))));
                ByteOrder::writeLE32 (smpl.data() + 12, unityNote);
                ByteOrder::writeLE32 (smpl.data() + 16, pitchFrac);
                ByteOrder::writeLE32 (smpl.data() + 28, numLoops);
                for (uint32_t i = 0; i < numLoops; ++i)
                {
                    const std::string pfx = "Loop" + std::to_string (i);
                    uint32_t lType = 0, lStart = 0, lEnd = 0, lFrac = 0, lCount = 0;
                    try { if (auto s = getMeta (pfx + "Type"); ! s.empty()) lType = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "Start"); ! s.empty()) lStart = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "End"); ! s.empty()) lEnd = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "Fraction"); ! s.empty()) lFrac = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    try { if (auto s = getMeta (pfx + "PlayCount"); ! s.empty()) lCount = static_cast<uint32_t> (std::stoul (s)); } catch (...) {}
                    uint8_t* le = smpl.data() + 36u + static_cast<size_t> (i) * 24u;
                    ByteOrder::writeLE32 (le + 0, i);
                    ByteOrder::writeLE32 (le + 4, lType);
                    ByteOrder::writeLE32 (le + 8, lStart);
                    ByteOrder::writeLE32 (le + 12, lEnd);
                    ByteOrder::writeLE32 (le + 16, lFrac);
                    ByteOrder::writeLE32 (le + 20, lCount);
                }
                writeChunk ("smpl", smpl);
            }

            // 5. Write optional LIST/INFO metadata chunk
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
            const uint64_t riffSize64 = endPos >= 8 ? (endPos - 8ull) : 0ull;
            const bool need64 = (riffSize64 >= 0xffffffffull || dataBytesWritten >= 0xffffffffull);

            if (need64 && hasJunkPlaceholder && junkPayloadSize >= 28u)
            {
                // Promote RIFF -> RF64 / BW64 in-place by replacing JUNK placeholder at offset 12 with ds64
                uint8_t top[12] {};
                std::memcpy (top, useBw64 ? "BW64" : "RF64", 4);
                ByteOrder::writeLE32 (top + 4, 0xffffffffu);
                std::memcpy (top + 8, "WAVE", 4);
                out.seekp (0, std::ios::beg);
                out.write (reinterpret_cast<const char*> (top), 12);

                uint8_t ds64[36] {};
                std::memcpy (ds64, "ds64", 4);
                ByteOrder::writeLE32 (ds64 + 4, 28u);
                ByteOrder::writeLE64 (ds64 + 8, riffSize64);
                ByteOrder::writeLE64 (ds64 + 16, dataBytesWritten);
                ByteOrder::writeLE64 (ds64 + 24, 0ull); // dummyLow/High = 0 for BW64 and PCM RF64 without fact
                ByteOrder::writeLE32 (ds64 + 32, 0u);
                out.write (reinterpret_cast<const char*> (ds64), 36);

                // If JUNK placeholder was larger than 28-byte payload (e.g., 52-byte payload = 60 bytes total),
                // fill the remaining (junkTotal - 36) bytes with a smaller JUNK chunk so fmt stays aligned.
                const uint32_t junkTotal = junkPayloadSize + 8u;
                if (junkTotal > 36u && junkTotal - 36u >= 8u)
                {
                    const uint32_t remPayload = junkTotal - 36u - 8u;
                    std::vector<uint8_t> remJunk (8u + remPayload, 0);
                    std::memcpy (remJunk.data(), "JUNK", 4);
                    ByteOrder::writeLE32 (remJunk.data() + 4, remPayload);
                    out.write (reinterpret_cast<const char*> (remJunk.data()), static_cast<std::streamsize> (remJunk.size()));
                }

                uint8_t ffff[4] {};
                ByteOrder::writeLE32 (ffff, 0xffffffffu);
                out.seekp (static_cast<std::streamoff> (dataChunkSizePos), std::ios::beg);
                out.write (reinterpret_cast<const char*> (ffff), 4);
            }
            else
            {
                const uint32_t riffSize = static_cast<uint32_t> (min (riffSize64, static_cast<uint64_t> (0xffffffffu)));
                const uint32_t dataSize = static_cast<uint32_t> (min (dataBytesWritten, static_cast<uint64_t> (0xffffffffu)));

                uint8_t szBuf[4] {};
                ByteOrder::writeLE32 (szBuf, riffSize);
                out.seekp (4, std::ios::beg);
                out.write (reinterpret_cast<const char*> (szBuf), 4);

                ByteOrder::writeLE32 (szBuf, dataSize);
                out.seekp (static_cast<std::streamoff> (dataChunkSizePos), std::ios::beg);
                out.write (reinterpret_cast<const char*> (szBuf), 4);
            }

            out.flush();
            return static_cast<bool> (out);
        }
    };

    class WavCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "WAV file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".wav", ".bwf", ".wave", ".bw64" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 8, 16, 24, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return true; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            if (bytes.size() < 12)
                return nullptr;

            const bool isRiff = std::memcmp (bytes.data(), "RIFF", 4) == 0;
            const bool isRf64 = std::memcmp (bytes.data(), "RF64", 4) == 0;
            const bool isBw64 = std::memcmp (bytes.data(), "BW64", 4) == 0;
            if ((! isRiff && ! isRf64 && ! isBw64) || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
                return nullptr;

            const bool is64 = isRf64 || isBw64;
            auto reader = std::make_unique<WavReader>();
            reader->formatName = "WAV file";

            uint64_t ds64RiffSize = 0, ds64DataSize = 0, ds64SampleCount = 0;
            std::map<std::string, uint64_t> ds64Table;
            bool hasDs64 = false, hasFmt = false, hasData = false, isOggInWav = false;

            size_t pos = 12;
            bool firstChunk = true;
            while (pos + 8 <= bytes.size())
            {
                const char* id = reinterpret_cast<const char*> (bytes.data() + pos);
                const uint32_t chunkSize32 = ByteOrder::readLE32 (bytes.data() + pos + 4);
                pos += 8;
                const size_t avail = bytes.size() - pos;

                uint64_t chunkLen64 = chunkSize32;
                if (is64 && chunkSize32 == 0xffffffffu)
                {
                    if (std::memcmp (id, "data", 4) == 0)
                        chunkLen64 = ds64DataSize;
                    else if (auto it = ds64Table.find (std::string (id, 4)); it != ds64Table.end())
                        chunkLen64 = it->second;
                }
                const size_t chunkLen = static_cast<size_t> (min (chunkLen64, static_cast<uint64_t> (avail)));

                if (firstChunk)
                {
                    firstChunk = false;
                    if (is64 && std::memcmp (id, "ds64", 4) != 0)
                        return nullptr;
                }

                if (std::memcmp (id, "ds64", 4) == 0)
                {
                    if (chunkLen < 28)
                        return nullptr;
                    parseDs64Payload (bytes.data() + pos, chunkLen, ds64RiffSize, ds64DataSize, ds64SampleCount, ds64Table);
                    hasDs64 = true;
                }
                else if (std::memcmp (id, "fmt ", 4) == 0)
                {
                    if (parseFmtChunk (bytes.data() + pos, chunkLen,
                                       reader->numChannels, reader->sampleRate, reader->blockAlign,
                                       reader->bitsPerSample, reader->channelMask, reader->audioFormat,
                                       reader->usesFloatingPointData))
                    {
                        isOggInWav = false;
                    }
                    else if (isOggVorbisFmtChunk (bytes.data() + pos, chunkLen))
                    {
                        isOggInWav = true;
                    }
                    else
                    {
                        return nullptr;
                    }
                    hasFmt = true;
                }
                else if (std::memcmp (id, "data", 4) == 0)
                {
                    if (! hasFmt)
                        return nullptr; // BW64-006: fmt must precede data
                    reader->dataOffset = pos;
                    reader->dataBytes = chunkLen;
                    hasData = true;
                }
                else if (std::memcmp (id, "bext", 4) == 0)
                {
                    parseBextChunk (bytes.data() + pos, chunkLen, reader->metadata);
                }
                else if (std::memcmp (id, "LIST", 4) == 0)
                {
                    parseListChunk (bytes.data() + pos, chunkLen, reader->metadata);
                }
                else if (std::memcmp (id, "smpl", 4) == 0)
                {
                    parseSmplChunk (bytes.data() + pos, chunkLen, reader->metadata);
                }
                else if (std::memcmp (id, "cue ", 4) == 0)
                {
                    parseCueChunk (bytes.data() + pos, chunkLen, reader->metadata);
                }

                const uint64_t adv = static_cast<uint64_t> (chunkLen) + (chunkLen & 1u);
                if (adv > avail)
                    break;
                pos += static_cast<size_t> (adv);
            }

            (void) ds64RiffSize;
            (void) ds64SampleCount;
            if ((is64 && ! hasDs64) || ! hasFmt || ! hasData)
                return nullptr;

            if (isOggInWav)
            {
                if (reader->dataOffset > bytes.size() || reader->dataBytes > bytes.size() - reader->dataOffset)
                    return nullptr;
                return openEmbeddedOggVorbis (bytes.subspan (reader->dataOffset, reader->dataBytes), reader->metadata);
            }

            if (reader->numChannels <= 0 || reader->blockAlign == 0 || reader->sampleRate <= 0.0)
                return nullptr;

            reader->fileData.assign (bytes.begin(), bytes.end());
            reader->lengthInSamples = static_cast<int64_t> (reader->dataBytes / reader->blockAlign);
            return reader;
        }

        std::unique_ptr<AudioFileReader> openFile (const std::filesystem::path& path) const override
        {
            std::ifstream in (path, std::ios::binary | std::ios::ate);
            if (! in)
                return nullptr;

            const auto endPos = in.tellg();
            if (endPos < 12)
                return nullptr;
            const uint64_t fileSize = static_cast<uint64_t> (endPos);

            // For modest files (< 64 MiB), keep memory-backed reader for fastest random access;
            // for larger / >= 4 GiB files, stream directly from disk without allocating multi-GB RAM.
            if (fileSize < (64ull << 20))
                return AudioCodec::openFile (path);

            in.seekg (0, std::ios::beg);
            uint8_t hdr[12] {};
            if (! in.read (reinterpret_cast<char*> (hdr), 12))
                return nullptr;

            const bool isRiff = std::memcmp (hdr, "RIFF", 4) == 0;
            const bool isRf64 = std::memcmp (hdr, "RF64", 4) == 0;
            const bool isBw64 = std::memcmp (hdr, "BW64", 4) == 0;
            if ((! isRiff && ! isRf64 && ! isBw64) || std::memcmp (hdr + 8, "WAVE", 4) != 0)
                return nullptr;

            const bool is64 = isRf64 || isBw64;
            auto reader = std::make_unique<WavFileReader>();
            reader->filePath = path;
            reader->formatName = "WAV file";

            uint64_t ds64RiffSize = 0, ds64DataSize = 0, ds64SampleCount = 0;
            std::map<std::string, uint64_t> ds64Table;
            bool hasDs64 = false, hasFmt = false, hasData = false, isOggInWav = false;

            uint64_t pos = 12;
            bool firstChunk = true;
            while (pos + 8 <= fileSize)
            {
                in.seekg (static_cast<std::streamoff> (pos), std::ios::beg);
                uint8_t ckHdr[8] {};
                if (! in.read (reinterpret_cast<char*> (ckHdr), 8))
                    break;
                pos += 8;

                const char* id = reinterpret_cast<const char*> (ckHdr);
                const uint32_t chunkSize32 = ByteOrder::readLE32 (ckHdr + 4);
                const uint64_t avail = fileSize - pos;

                uint64_t chunkLen64 = chunkSize32;
                if (is64 && chunkSize32 == 0xffffffffu)
                {
                    if (std::memcmp (id, "data", 4) == 0)
                        chunkLen64 = ds64DataSize;
                    else if (auto it = ds64Table.find (std::string (id, 4)); it != ds64Table.end())
                        chunkLen64 = it->second;
                }
                if (chunkLen64 > avail)
                    chunkLen64 = avail;

                if (firstChunk)
                {
                    firstChunk = false;
                    if (is64 && std::memcmp (id, "ds64", 4) != 0)
                        return nullptr;
                }

                auto readSmall = [&] (uint64_t cap, std::vector<uint8_t>& outBuf) -> bool
                {
                    if (chunkLen64 > cap)
                        return false;
                    outBuf.resize (static_cast<size_t> (chunkLen64));
                    return chunkLen64 == 0 || static_cast<bool> (in.read (reinterpret_cast<char*> (outBuf.data()), static_cast<std::streamsize> (chunkLen64)));
                };

                if (std::memcmp (id, "ds64", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (chunkLen64 < 28 || ! readSmall (1024u * 1024u, buf))
                        return nullptr;
                    parseDs64Payload (buf.data(), buf.size(), ds64RiffSize, ds64DataSize, ds64SampleCount, ds64Table);
                    hasDs64 = true;
                }
                else if (std::memcmp (id, "fmt ", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (! readSmall (4096u, buf))
                        return nullptr;
                    if (parseFmtChunk (buf.data(), buf.size(),
                                       reader->numChannels, reader->sampleRate, reader->blockAlign,
                                       reader->bitsPerSample, reader->channelMask, reader->audioFormat,
                                       reader->usesFloatingPointData))
                    {
                        isOggInWav = false;
                    }
                    else if (isOggVorbisFmtChunk (buf.data(), buf.size()))
                    {
                        isOggInWav = true;
                    }
                    else
                    {
                        return nullptr;
                    }
                    hasFmt = true;
                }
                else if (std::memcmp (id, "data", 4) == 0)
                {
                    if (! hasFmt)
                        return nullptr;
                    reader->dataOffset = pos;
                    reader->dataBytes = chunkLen64;
                    hasData = true;
                }
                else if (std::memcmp (id, "bext", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (readSmall (1024u * 1024u, buf))
                        parseBextChunk (buf.data(), buf.size(), reader->metadata);
                }
                else if (std::memcmp (id, "LIST", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (readSmall (4u * 1024u * 1024u, buf))
                        parseListChunk (buf.data(), buf.size(), reader->metadata);
                }
                else if (std::memcmp (id, "smpl", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (readSmall (1024u * 1024u, buf))
                        parseSmplChunk (buf.data(), buf.size(), reader->metadata);
                }
                else if (std::memcmp (id, "cue ", 4) == 0)
                {
                    std::vector<uint8_t> buf;
                    if (readSmall (4u * 1024u * 1024u, buf))
                        parseCueChunk (buf.data(), buf.size(), reader->metadata);
                }

                const uint64_t adv = chunkLen64 + (chunkLen64 & 1ull);
                if (adv > avail)
                    break;
                pos += adv;
            }

            (void) ds64RiffSize;
            (void) ds64SampleCount;
            if ((is64 && ! hasDs64) || ! hasFmt || ! hasData)
                return nullptr;

            if (isOggInWav)
            {
                constexpr uint64_t kMaxEmbeddedOggBytes = 256ull << 20;
                if (reader->dataBytes < 4 || reader->dataBytes > kMaxEmbeddedOggBytes
                    || reader->dataOffset > fileSize || reader->dataBytes > fileSize - reader->dataOffset)
                    return nullptr;
                std::vector<uint8_t> oggBytes (static_cast<size_t> (reader->dataBytes));
                in.clear();
                in.seekg (static_cast<std::streamoff> (reader->dataOffset), std::ios::beg);
                if (! in.read (reinterpret_cast<char*> (oggBytes.data()), static_cast<std::streamsize> (oggBytes.size())))
                    return nullptr;
                return openEmbeddedOggVorbis (oggBytes, reader->metadata);
            }

            if (reader->numChannels <= 0 || reader->blockAlign == 0 || reader->sampleRate <= 0.0)
                return nullptr;

            reader->lengthInSamples = static_cast<int64_t> (reader->dataBytes / static_cast<uint64_t> (reader->blockAlign));
            reader->stream = std::move (in);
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

            std::string ext = path.extension().string();
            for (char& c : ext)
                c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            const bool isBw64Ext = (ext == ".bw64");

            w->sampleRate = opt.sampleRate;
            w->numChannels = opt.numChannels;
            w->bitsPerSample = opt.bitsPerSample;
            w->usesFloatingPointData = (opt.bitsPerSample == 32 && (opt.floatingPoint || true));
            if (opt.bitsPerSample == 32 && ! opt.floatingPoint)
                w->usesFloatingPointData = true;   // 32-bit WAV defaults to IEEE float in Torqwave
            w->useBw64 = isBw64Ext || opt.allowBw64;
            w->meta = opt.metadata;

            const uint16_t subFmt = w->usesFloatingPointData ? kFmtFloat : kFmtPcm;
            const uint16_t blockAlign = static_cast<uint16_t> (opt.numChannels * ((opt.bitsPerSample + 7) / 8));
            const uint32_t byteRate = static_cast<uint32_t> (std::lround (opt.sampleRate)) * blockAlign;
            const bool extensible = (opt.channelMask != 0 || opt.numChannels > 2);

            if (extensible)
            {
                // Keep standard < 4 GiB non-bw64 multichannel WAV headers byte-identical;
                // reserve a 28-byte JUNK placeholder when BW64 or RF64 promotion is requested.
                const bool reserveJunk = isBw64Ext || opt.reserveRf64Placeholder;
                uint8_t riffHdr[12] = {};
                std::memcpy (riffHdr + 0, "RIFF", 4);
                std::memcpy (riffHdr + 8, "WAVE", 4);
                w->out.write (reinterpret_cast<const char*> (riffHdr), 12);

                uint64_t offset = 12;
                if (reserveJunk)
                {
                    uint8_t junk[36] = {};
                    std::memcpy (junk, "JUNK", 4);
                    ByteOrder::writeLE32 (junk + 4, 28u);
                    w->out.write (reinterpret_cast<const char*> (junk), 36);
                    w->hasJunkPlaceholder = true;
                    w->junkPayloadSize = 28u;
                    offset += 36;
                }

                // WAVEFORMATEXTENSIBLE (40-byte fmt chunk) + 8-byte data header = 56 bytes
                uint8_t fmtData[56] = {};
                std::memcpy (fmtData + 0, "fmt ", 4);
                ByteOrder::writeLE32 (fmtData + 4, 40);
                ByteOrder::writeLE16 (fmtData + 8, kFmtExtensible);
                ByteOrder::writeLE16 (fmtData + 10, static_cast<uint16_t> (opt.numChannels));
                ByteOrder::writeLE32 (fmtData + 12, static_cast<uint32_t> (std::lround (opt.sampleRate)));
                ByteOrder::writeLE32 (fmtData + 16, byteRate);
                ByteOrder::writeLE16 (fmtData + 20, blockAlign);
                ByteOrder::writeLE16 (fmtData + 22, static_cast<uint16_t> (opt.bitsPerSample));
                ByteOrder::writeLE16 (fmtData + 24, 22);
                ByteOrder::writeLE16 (fmtData + 26, static_cast<uint16_t> (opt.bitsPerSample));
                uint32_t mask = opt.channelMask;
                if (mask == 0)
                {
                    switch (opt.numChannels)
                    {
                        case 1: mask = 0x0004u; break; // FC
                        case 2: mask = 0x0003u; break; // FL | FR
                        case 3: mask = 0x0007u; break; // FL | FR | FC
                        case 4: mask = 0x0033u; break; // FL | FR | BL | BR
                        case 5: mask = 0x0037u; break; // FL | FR | FC | BL | BR
                        case 6: mask = 0x003fu; break; // 5.1: FL | FR | FC | LFE | BL | BR
                        case 7: mask = 0x013fu; break; // 6.1
                        case 8: mask = 0x063fu; break; // 7.1: FL | FR | FC | LFE | BL | BR | SL | SR
                        default: mask = 0; break;
                    }
                }
                ByteOrder::writeLE32 (fmtData + 28, mask);
                // KSDATAFORMAT_SUBTYPE_PCM or IEEE_FLOAT GUID
                ByteOrder::writeLE16 (fmtData + 32, subFmt);
                std::memcpy (fmtData + 34, kSubFormatGuidTail, 14);
                std::memcpy (fmtData + 48, "data", 4);
                w->out.write (reinterpret_cast<const char*> (fmtData), 56);
                w->dataChunkSizePos = offset + 52;
            }
            else
            {
                // Standard RIFF/WAVE with 52-byte RF64/BW64 JUNK placeholder before fmt chunk
                uint8_t header[104] = {};
                std::memcpy (header + 0,  "RIFF", 4);
                std::memcpy (header + 8,  "WAVE", 4);
                std::memcpy (header + 12, "JUNK", 4);
                ByteOrder::writeLE32 (header + 16, 52);
                std::memcpy (header + 72, "fmt ", 4);
                ByteOrder::writeLE32 (header + 76, 16);
                ByteOrder::writeLE16 (header + 80, subFmt);
                ByteOrder::writeLE16 (header + 82, static_cast<uint16_t> (opt.numChannels));
                ByteOrder::writeLE32 (header + 84, static_cast<uint32_t> (std::lround (opt.sampleRate)));
                ByteOrder::writeLE32 (header + 88, byteRate);
                ByteOrder::writeLE16 (header + 92, blockAlign);
                ByteOrder::writeLE16 (header + 94, static_cast<uint16_t> (opt.bitsPerSample));
                std::memcpy (header + 96, "data", 4);

                w->out.write (reinterpret_cast<const char*> (header), 104);
                w->hasJunkPlaceholder = true;
                w->junkPayloadSize = 52u;
                w->dataChunkSizePos = 100;
            }
            return w;
        }
    };
}

std::unique_ptr<AudioCodec> createWavCodec()
{
    return std::make_unique<WavCodec>();
}
}
