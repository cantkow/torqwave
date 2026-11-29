#include "tq/AudioFormats.h"
#include "tq/Math.h"

#import <AudioToolbox/AudioToolbox.h>
#import <CoreFoundation/CoreFoundation.h>

#include <cstring>
#include <vector>

namespace tq
{
namespace
{
    class MacExtAudioReader final : public AudioFileReader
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

    class MacExtAudioCodec final : public AudioCodec
    {
    public:
        std::string getFormatName() const override { return "CoreAudio file"; }
        std::vector<std::string> getFileExtensions() const override { return { ".caf", ".m4a", ".mp4", ".mp3", ".aac", ".aif", ".aiff", ".wav" }; }
        std::vector<int> getPossibleBitDepths() const override { return { 16, 24, 32 }; }
        std::vector<int> getPossibleSampleRates() const override { return {}; }
        bool canWrite() const noexcept override { return false; }

        std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t>) const override
        {
            return nullptr;
        }

        std::unique_ptr<AudioFileReader> openFile (const std::filesystem::path& path) const override
        {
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

            auto closeGuard = makeScopeGuard ([&] { ExtAudioFileDispose (fileRef); });

            AudioStreamBasicDescription fileFmt {};
            UInt32 propSize = sizeof (fileFmt);
            if (ExtAudioFileGetProperty (fileRef, kExtAudioFileProperty_FileDataFormat, &propSize, &fileFmt) != noErr)
                return nullptr;

            if (fileFmt.mChannelsPerFrame == 0 || fileFmt.mSampleRate <= 0.0)
                return nullptr;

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
                return nullptr;

            const int numCh = static_cast<int> (clientFmt.mChannelsPerFrame);
            std::vector<std::vector<float>> channels (static_cast<size_t> (numCh));

            constexpr UInt32 kChunkFrames = 16384;
            std::vector<float> interleaved (static_cast<size_t> (kChunkFrames * clientFmt.mChannelsPerFrame));

            while (true)
            {
                AudioBufferList abl {};
                abl.mNumberBuffers = 1;
                abl.mBuffers[0].mNumberChannels = clientFmt.mChannelsPerFrame;
                abl.mBuffers[0].mDataByteSize   = static_cast<UInt32> (interleaved.size() * sizeof (float));
                abl.mBuffers[0].mData           = interleaved.data();

                UInt32 frames = kChunkFrames;
                if (ExtAudioFileRead (fileRef, &frames, &abl) != noErr)
                    return nullptr;
                if (frames == 0)
                    break;

                for (int ch = 0; ch < numCh; ++ch)
                {
                    auto& dst = channels[static_cast<size_t> (ch)];
                    const size_t prev = dst.size();
                    dst.resize (prev + frames);
                    for (UInt32 i = 0; i < frames; ++i)
                        dst[prev + i] = interleaved[i * static_cast<size_t> (numCh) + static_cast<size_t> (ch)];
                }
            }

            auto reader = std::make_unique<MacExtAudioReader>();
            reader->formatName = "CoreAudio file";
            reader->sampleRate = fileFmt.mSampleRate;
            reader->numChannels = numCh;
            reader->bitsPerSample = fileFmt.mBitsPerChannel > 0 ? static_cast<int> (fileFmt.mBitsPerChannel) : 16;
            reader->usesFloatingPointData = (fileFmt.mFormatFlags & kAudioFormatFlagIsFloat) != 0;
            const int totalFrames = static_cast<int> (channels[0].size());
            reader->lengthInSamples = totalFrames;
            reader->decoded.setSize (numCh, totalFrames);
            for (int ch = 0; ch < numCh; ++ch)
                reader->decoded.copyFrom (ch, 0, channels[static_cast<size_t> (ch)].data(), totalFrames);

            return reader;
        }
    };
}

std::unique_ptr<AudioCodec> createMacExtAudioCodec()
{
    return std::make_unique<MacExtAudioCodec>();
}
}
