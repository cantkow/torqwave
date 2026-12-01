#include "tq/AudioFormats.h"
#include "tq/Math.h"

#import <AudioToolbox/AudioToolbox.h>
#import <CoreFoundation/CoreFoundation.h>

#include <cstring>
#include <mutex>
#include <vector>

namespace tq
{
namespace
{
    struct MemoryAudioCallbacksCtx
    {
        std::vector<uint8_t> bytes;
    };

    OSStatus memReadProc (void* inClientData, SInt64 inPosition, UInt32 requestCount,
                          void* buffer, UInt32* actualCount)
    {
        auto* ctx = static_cast<MemoryAudioCallbacksCtx*> (inClientData);
        if (! ctx || inPosition < 0 || static_cast<size_t> (inPosition) >= ctx->bytes.size())
        {
            if (actualCount) *actualCount = 0;
            return kAudioFileEndOfFileError;
        }
        const size_t avail = ctx->bytes.size() - static_cast<size_t> (inPosition);
        const UInt32 n = static_cast<UInt32> (min (static_cast<size_t> (requestCount), avail));
        if (n > 0 && buffer)
            std::memcpy (buffer, ctx->bytes.data() + inPosition, n);
        if (actualCount) *actualCount = n;
        return noErr;
    }

    SInt64 memGetSizeProc (void* inClientData)
    {
        auto* ctx = static_cast<MemoryAudioCallbacksCtx*> (inClientData);
        return ctx ? static_cast<SInt64> (ctx->bytes.size()) : 0;
    }

    class MacExtAudioReader final : public AudioFileReader
    {
    public:
        ExtAudioFileRef fileRef = nullptr;
        AudioFileID memAudioFile = nullptr;
        std::unique_ptr<MemoryAudioCallbacksCtx> memCtx;
        bool isMp3 = false;
        int64_t nextFrame = 0;
        std::mutex readMutex;

        static constexpr int64_t kMp3PrimingFrames = 32768;

        ~MacExtAudioReader() override
        {
            if (fileRef) ExtAudioFileDispose (fileRef);
            if (memAudioFile) AudioFileClose (memAudioFile);
        }

        bool readChunkRaw (float* const* destChannels, int numDestChannels, int destOff, int count)
        {
            std::vector<float> interleaved (static_cast<size_t> (count * numChannels), 0.0f);
            int remaining = count;
            int written = 0;

            while (remaining > 0)
            {
                AudioBufferList abl {};
                abl.mNumberBuffers = 1;
                abl.mBuffers[0].mNumberChannels = static_cast<UInt32> (numChannels);
                abl.mBuffers[0].mDataByteSize   = static_cast<UInt32> (remaining * numChannels) * sizeof (float);
                abl.mBuffers[0].mData           = interleaved.data();

                UInt32 frames = static_cast<UInt32> (remaining);
                if (ExtAudioFileRead (fileRef, &frames, &abl) != noErr)
                {
                    nextFrame = -1;
                    return false;
                }
                if (frames == 0)
                    break;

                if (destChannels)
                {
                    const int copyCh = min (numDestChannels, numChannels);
                    for (int ch = 0; ch < copyCh; ++ch)
                    {
                        if (! destChannels[ch]) continue;
                        float* dst = destChannels[ch] + destOff + written;
                        for (UInt32 i = 0; i < frames; ++i)
                            dst[i] = interleaved[i * static_cast<size_t> (numChannels) + static_cast<size_t> (ch)];
                    }
                    if (numChannels == 1 && numDestChannels >= 2 && destChannels[1] && destChannels[0])
                        std::memcpy (destChannels[1] + destOff + written,
                                     destChannels[0] + destOff + written,
                                     static_cast<size_t> (frames) * sizeof (float));
                }

                written   += static_cast<int> (frames);
                remaining -= static_cast<int> (frames);
            }
            return true;
        }

        bool readSamples (float* const* destChannels, int numDestChannels,
                          int destStartSample, int64_t startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0)
                return true;

            for (int ch = 0; ch < numDestChannels; ++ch)
                if (destChannels[ch])
                    std::memset (destChannels[ch] + destStartSample, 0, static_cast<size_t> (numSamples) * sizeof (float));

            if (! fileRef || numChannels <= 0 || startSampleInFile >= lengthInSamples)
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

            std::lock_guard<std::mutex> lock (readMutex);
            if (srcStart != nextFrame)
            {
                if (isMp3)
                {
                    const bool onward = (nextFrame >= 0 && srcStart >= nextFrame && (srcStart - nextFrame) <= kMp3PrimingFrames);
                    int64_t from = onward ? nextFrame : max (static_cast<int64_t> (0), srcStart - kMp3PrimingFrames);
                    if (! onward)
                    {
                        if (ExtAudioFileSeek (fileRef, from) != noErr)
                        {
                            nextFrame = -1;
                            return false;
                        }
                    }
                    while (from < srcStart)
                    {
                        const int drop = static_cast<int> (min (static_cast<int64_t> (4096), srcStart - from));
                        if (! readChunkRaw (nullptr, 0, 0, drop))
                            return false;
                        from += drop;
                    }
                }
                else
                {
                    if (ExtAudioFileSeek (fileRef, srcStart) != noErr)
                    {
                        nextFrame = -1;
                        return false;
                    }
                }
            }

            if (! readChunkRaw (destChannels, numDestChannels, dstOff, count))
                return false;

            nextFrame = srcStart + count;
            return true;
        }
    };

    std::unique_ptr<AudioFileReader> buildReaderFromExtFile (ExtAudioFileRef fileRef,
                                                             AudioFileID memAudioFile,
                                                             std::unique_ptr<MemoryAudioCallbacksCtx> memCtx)
    {
        auto cleanup = [&] {
            if (fileRef) ExtAudioFileDispose (fileRef);
            if (memAudioFile) AudioFileClose (memAudioFile);
        };

        AudioStreamBasicDescription fileFmt {};
        UInt32 propSize = sizeof (fileFmt);
        if (ExtAudioFileGetProperty (fileRef, kExtAudioFileProperty_FileDataFormat, &propSize, &fileFmt) != noErr
            || fileFmt.mChannelsPerFrame == 0 || fileFmt.mSampleRate <= 0.0)
        {
            cleanup();
            return nullptr;
        }

        SInt64 lengthFrames = 0;
        propSize = sizeof (lengthFrames);
        if (ExtAudioFileGetProperty (fileRef, kExtAudioFileProperty_FileLengthFrames, &propSize, &lengthFrames) != noErr
            || lengthFrames < 0)
        {
            cleanup();
            return nullptr;
        }

        AudioStreamBasicDescription clientFmt {};
        clientFmt.mSampleRate       = fileFmt.mSampleRate;
        clientFmt.mFormatID         = kAudioFormatLinearPCM;
        clientFmt.mFormatFlags      = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        clientFmt.mBitsPerChannel   = 32;
        clientFmt.mChannelsPerFrame = fileFmt.mChannelsPerFrame;
        clientFmt.mBytesPerFrame    = 4 * fileFmt.mChannelsPerFrame;
        clientFmt.mFramesPerPacket  = 1;
        clientFmt.mBytesPerPacket   = clientFmt.mBytesPerFrame;

        if (ExtAudioFileSetProperty (fileRef, kExtAudioFileProperty_ClientDataFormat, sizeof (clientFmt), &clientFmt) != noErr)
        {
            cleanup();
            return nullptr;
        }

        auto reader = std::make_unique<MacExtAudioReader>();
        reader->fileRef = fileRef;
        reader->memAudioFile = memAudioFile;
        reader->memCtx = std::move (memCtx);
        reader->formatName = "CoreAudio supported file";
        reader->sampleRate = fileFmt.mSampleRate;
        reader->numChannels = static_cast<int> (fileFmt.mChannelsPerFrame);
        reader->bitsPerSample = fileFmt.mBitsPerChannel > 0 ? static_cast<int> (fileFmt.mBitsPerChannel) : 16;
        reader->usesFloatingPointData = (fileFmt.mFormatFlags & kAudioFormatFlagIsFloat) != 0;
        reader->lengthInSamples = static_cast<int64_t> (lengthFrames);
        reader->isMp3 = (fileFmt.mFormatID == kAudioFormatMPEGLayer3);
        return reader;
    }

    class MacExtAudioCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "CoreAudio supported file"; }
        std::vector<std::string> getFileExtensions() const override
        {
            return { ".caf", ".m4a", ".mp4", ".mp3", ".aac", ".aif", ".aiff", ".aifc", ".wav", ".mov" };
        }
        std::vector<int> getPossibleBitDepths() const override { return { 16, 24, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return false; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const override
        {
            if (bytes.size() < 12)
                return nullptr;
            // Let Ffmpeg handle AC-3 (0x0B 0x77 sync), Opus/Ogg ("OggS"), and WavPack ("wvpk")
            if ((bytes[0] == 0x0bu && bytes[1] == 0x77u)
                || std::memcmp (bytes.data(), "OggS", 4) == 0
                || std::memcmp (bytes.data(), "wvpk", 4) == 0)
                return nullptr;

            auto ctx = std::make_unique<MemoryAudioCallbacksCtx>();
            ctx->bytes.assign (bytes.begin(), bytes.end());

            AudioFileID afId = nullptr;
            if (AudioFileOpenWithCallbacks (ctx.get(), memReadProc, nullptr, memGetSizeProc, nullptr, 0, &afId) != noErr || ! afId)
                return nullptr;

            ExtAudioFileRef fileRef = nullptr;
            if (ExtAudioFileWrapAudioFileID (afId, false, &fileRef) != noErr || ! fileRef)
            {
                AudioFileClose (afId);
                return nullptr;
            }

            return buildReaderFromExtFile (fileRef, afId, std::move (ctx));
        }

        std::unique_ptr<AudioFileReader> openFile (const std::filesystem::path& path) const override
        {
            std::string ext = path.extension().string();
            for (char& c : ext) c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            if (ext == ".ac3" || ext == ".opus" || ext == ".wv" || ext == ".ogg")
                return nullptr;

            const std::string utf8 = path.string();
            CFURLRef url = CFURLCreateFromFileSystemRepresentation (
                kCFAllocatorDefault,
                reinterpret_cast<const UInt8*> (utf8.data()),
                static_cast<CFIndex> (utf8.size()),
                false);
            if (! url)
                return nullptr;

            ExtAudioFileRef fileRef = nullptr;
            const OSStatus openErr = ExtAudioFileOpenURL (url, &fileRef);
            CFRelease (url);
            if (openErr != noErr || ! fileRef)
                return nullptr;

            return buildReaderFromExtFile (fileRef, nullptr, nullptr);
        }
    };
}

std::unique_ptr<AudioCodec> createMacExtAudioCodec()
{
    return std::make_unique<MacExtAudioCodec>();
}
}
