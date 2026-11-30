#pragma once

#include <JuceHeader.h>
#include "tq/AudioFormats.h"
#include "tq/Math.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

namespace TorqAudioBridge
{
    inline juce::AudioChannelSet channelSetFromMask (uint32_t mask, int numChannels)
    {
        if (mask == 0)
            return juce::AudioChannelSet::canonicalChannelSet (numChannels);

        juce::Array<juce::AudioChannelSet::ChannelType> types;
        auto addIf = [&] (uint32_t bit, juce::AudioChannelSet::ChannelType t) {
            if ((mask & bit) != 0) types.add (t);
        };
        addIf (0x0001u, juce::AudioChannelSet::left);
        addIf (0x0002u, juce::AudioChannelSet::right);
        addIf (0x0004u, juce::AudioChannelSet::centre);
        addIf (0x0008u, juce::AudioChannelSet::LFE);
        addIf (0x0010u, juce::AudioChannelSet::leftSurround);
        addIf (0x0020u, juce::AudioChannelSet::rightSurround);
        addIf (0x0040u, juce::AudioChannelSet::leftCentre);
        addIf (0x0080u, juce::AudioChannelSet::rightCentre);
        addIf (0x0100u, juce::AudioChannelSet::centreSurround);
        addIf (0x0200u, juce::AudioChannelSet::leftSurroundSide);
        addIf (0x0400u, juce::AudioChannelSet::rightSurroundSide);
        addIf (0x0800u, juce::AudioChannelSet::topMiddle);
        addIf (0x1000u, juce::AudioChannelSet::topFrontLeft);
        addIf (0x2000u, juce::AudioChannelSet::topFrontCentre);
        addIf (0x4000u, juce::AudioChannelSet::topFrontRight);
        addIf (0x8000u, juce::AudioChannelSet::topRearLeft);
        addIf (0x10000u, juce::AudioChannelSet::topRearCentre);
        addIf (0x20000u, juce::AudioChannelSet::topRearRight);

        if (types.size() == numChannels)
            return juce::AudioChannelSet::channelSetWithChannels (types);
        return juce::AudioChannelSet::canonicalChannelSet (numChannels);
    }

    inline uint32_t maskFromChannelSet (const juce::AudioChannelSet& set)
    {
        if (set.isDisabled())
            return 0;
        uint32_t mask = 0;
        for (const auto type : set.getChannelTypes())
        {
            if      (type == juce::AudioChannelSet::left)              mask |= 0x0001u;
            else if (type == juce::AudioChannelSet::right)             mask |= 0x0002u;
            else if (type == juce::AudioChannelSet::centre)            mask |= 0x0004u;
            else if (type == juce::AudioChannelSet::LFE)               mask |= 0x0008u;
            else if (type == juce::AudioChannelSet::leftSurround)      mask |= 0x0010u;
            else if (type == juce::AudioChannelSet::rightSurround)     mask |= 0x0020u;
            else if (type == juce::AudioChannelSet::leftCentre)        mask |= 0x0040u;
            else if (type == juce::AudioChannelSet::rightCentre)       mask |= 0x0080u;
            else if (type == juce::AudioChannelSet::centreSurround)    mask |= 0x0100u;
            else if (type == juce::AudioChannelSet::leftSurroundSide)  mask |= 0x0200u;
            else if (type == juce::AudioChannelSet::rightSurroundSide) mask |= 0x0400u;
            else if (type == juce::AudioChannelSet::topMiddle)         mask |= 0x0800u;
            else if (type == juce::AudioChannelSet::topFrontLeft)      mask |= 0x1000u;
            else if (type == juce::AudioChannelSet::topFrontCentre)    mask |= 0x2000u;
            else if (type == juce::AudioChannelSet::topFrontRight)     mask |= 0x4000u;
            else if (type == juce::AudioChannelSet::topRearLeft)       mask |= 0x8000u;
            else if (type == juce::AudioChannelSet::topRearCentre)     mask |= 0x10000u;
            else if (type == juce::AudioChannelSet::topRearRight)      mask |= 0x20000u;
        }
        return mask;
    }

    /** Wraps a clean-room tq::AudioFileReader behind juce::AudioFormatReader during strangler-fig migration. */
    class BridgedReader final : public juce::AudioFormatReader
    {
    public:
        explicit BridgedReader (std::unique_ptr<tq::AudioFileReader> r)
            : juce::AudioFormatReader (nullptr, juce::String (r->formatName)), inner (std::move (r))
        {
            sampleRate = inner->sampleRate;
            bitsPerSample = static_cast<unsigned int> (inner->bitsPerSample);
            lengthInSamples = static_cast<juce::int64> (inner->lengthInSamples);
            numChannels = static_cast<unsigned int> (inner->numChannels);
            usesFloatingPointData = inner->usesFloatingPointData;
            for (const auto& [k, v] : inner->metadata)
                metadataValues.set (juce::String::fromUTF8 (k.c_str()), juce::String::fromUTF8 (v.c_str()));
        }

        juce::AudioChannelSet getChannelLayout() override
        {
            return channelSetFromMask (inner->channelMask, static_cast<int> (numChannels));
        }

        bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
                          juce::int64 startSampleInFile, int numSamples) override
        {
            if (numSamples <= 0 || numDestChannels <= 0)
                return true;

            if (usesFloatingPointData)
            {
                return inner->readSamples (reinterpret_cast<float* const*> (destChannels),
                                           numDestChannels, startOffsetInDestBuffer,
                                           static_cast<int64_t> (startSampleInFile), numSamples);
            }

            tq::AudioBuffer<float> tmp (numDestChannels, numSamples);
            if (! inner->readSamples (tmp.getArrayOfWritePointers(), numDestChannels, 0,
                                      static_cast<int64_t> (startSampleInFile), numSamples))
                return false;

            for (int ch = 0; ch < numDestChannels; ++ch)
            {
                if (! destChannels[ch])
                    continue;
                const float* src = tmp.getReadPointer (ch);
                int* dst = destChannels[ch] + startOffsetInDestBuffer;
                for (int i = 0; i < numSamples; ++i)
                {
                    const double scaled = tq::clamp (-2147483648.0, 2147483647.0,
                                                     static_cast<double> (src[i]) * 2147483648.0);
                    dst[i] = static_cast<int> (std::llround (scaled));
                }
            }
            return true;
        }

    private:
        std::unique_ptr<tq::AudioFileReader> inner;
    };

    /** Wraps a clean-room tq::AudioFileWriter behind juce::AudioFormatWriter. */
    class BridgedWriter final : public juce::AudioFormatWriter
    {
    public:
        BridgedWriter (std::unique_ptr<tq::AudioFileWriter> w,
                       const juce::String& fmtName,
                       const juce::AudioFormatWriterOptions& opt,
                       std::unique_ptr<juce::OutputStream> passthroughStream = {},
                       std::unique_ptr<juce::TemporaryFile> backingTemp = {})
            : juce::AudioFormatWriter (nullptr, fmtName, opt.getSampleRate(),
                                       opt.getChannelLayout().has_value()
                                           ? *opt.getChannelLayout()
                                           : juce::AudioChannelSet::canonicalChannelSet (opt.getNumChannels()),
                                       static_cast<unsigned int> (opt.getBitsPerSample())),
              inner (std::move (w)),
              targetStream (std::move (passthroughStream)),
              tempFile (std::move (backingTemp))
        {
            usesFloatingPointData = true;
        }

        ~BridgedWriter() override
        {
            if (inner)
                inner->finalize();
            inner.reset();

            if (targetStream != nullptr && tempFile != nullptr)
            {
                juce::MemoryBlock bytes;
                if (tempFile->getFile().loadFileAsData (bytes) && bytes.getSize() > 0)
                {
                    targetStream->write (bytes.getData(), bytes.getSize());
                    targetStream->flush();
                }
            }
        }

        bool write (const int** samplesToWrite, int numSamples) override
        {
            if (! inner || numSamples <= 0)
                return inner != nullptr;
            return inner->write (reinterpret_cast<const float* const*> (samplesToWrite), numSamples);
        }

        bool flush() override
        {
            return inner != nullptr;
        }

    private:
        std::unique_ptr<tq::AudioFileWriter> inner;
        std::unique_ptr<juce::OutputStream> targetStream;
        std::unique_ptr<juce::TemporaryFile> tempFile;
    };

    /** Wraps any clean-room tq::AudioCodec behind juce::AudioFormat. */
    class BridgedFormat final : public juce::AudioFormat
    {
    public:
        explicit BridgedFormat (std::unique_ptr<tq::AudioCodec> c)
            : juce::AudioFormat (juce::String (c->getFormatName()), toStringArray (c->getFileExtensions())),
              codec (std::move (c))
        {
        }

        juce::Array<int> getPossibleSampleRates() override
        {
            juce::Array<int> out;
            for (int r : codec->getPossibleSampleRates())
                out.add (r);
            return out;
        }

        juce::Array<int> getPossibleBitDepths() override
        {
            juce::Array<int> out;
            for (int b : codec->getPossibleBitDepths())
                out.add (b);
            return out;
        }

        bool canDoStereo() override { return true; }
        bool canDoMono() override   { return true; }
        bool isCompressed() override
        {
            const auto name = getFormatName();
            return ! name.containsIgnoreCase ("WAV") && ! name.containsIgnoreCase ("AIFF");
        }

        juce::AudioFormatReader* createReaderFor (juce::InputStream* in, bool deleteStreamIfOpeningFails) override
        {
            if (in == nullptr)
                return nullptr;

            std::unique_ptr<juce::InputStream> owned (in);
            const auto startPos = in->getPosition();
            std::unique_ptr<tq::AudioFileReader> reader;

            if (auto* fis = dynamic_cast<juce::FileInputStream*> (in))
            {
                const std::filesystem::path p (fis->getFile().getFullPathName().toStdString());
                reader = codec->openFile (p);
            }

            if (! reader)
            {
                in->setPosition (startPos);
                juce::MemoryBlock mb;
                in->readIntoMemoryBlock (mb);
                if (mb.getSize() > 0)
                {
                    const auto span = std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize());
                    reader = codec->openMemory (span);
                }
            }

            if (reader)
                return new BridgedReader (std::move (reader));

            in->setPosition (startPos);
            if (! deleteStreamIfOpeningFails)
                owned.release();
            return nullptr;
        }

        std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>& streamToWriteTo,
                                                                  const juce::AudioFormatWriterOptions& options) override
        {
            if (! codec->canWrite() || streamToWriteTo == nullptr)
                return nullptr;

            tq::AudioWriteOptions opt;
            opt.sampleRate = options.getSampleRate();
            opt.numChannels = options.getChannelLayout().has_value()
                                  ? options.getChannelLayout()->size()
                                  : options.getNumChannels();
            opt.bitsPerSample = options.getBitsPerSample();
            opt.floatingPoint = (options.getSampleFormat() == juce::AudioFormatWriterOptions::SampleFormat::floatingPoint)
                                || (opt.bitsPerSample == 32 && getFormatName().containsIgnoreCase ("WAV"));
            opt.channelMask = options.getChannelLayout().has_value()
                                  ? maskFromChannelSet (*options.getChannelLayout())
                                  : 0u;
            opt.qualityOptionIndex = options.getQualityOptionIndex();
            for (const auto& [k, v] : options.getMetadataValues())
                opt.metadata[k.toStdString()] = v.toStdString();

            if (auto* fos = dynamic_cast<juce::FileOutputStream*> (streamToWriteTo.get()))
            {
                const juce::File target = fos->getFile();
                streamToWriteTo.reset(); // close OS handle before std::ofstream opens it
                auto w = codec->createFileWriter (std::filesystem::path (target.getFullPathName().toStdString()), opt);
                if (! w)
                    return nullptr;
                return std::make_unique<BridgedWriter> (std::move (w), getFormatName(), options);
            }

            auto temp = std::make_unique<juce::TemporaryFile> ();
            auto w = codec->createFileWriter (std::filesystem::path (temp->getFile().getFullPathName().toStdString()), opt);
            if (! w)
                return nullptr;
            return std::make_unique<BridgedWriter> (std::move (w), getFormatName(), options,
                                                    std::move (streamToWriteTo), std::move (temp));
        }

    private:
        static juce::StringArray toStringArray (const std::vector<std::string>& exts)
        {
            juce::StringArray a;
            for (const auto& e : exts)
                a.add (juce::String (e));
            return a;
        }

        std::unique_ptr<tq::AudioCodec> codec;
    };

    inline std::unique_ptr<juce::AudioFormat> createWavFormat()  { return std::make_unique<BridgedFormat> (tq::createWavCodec()); }
    inline std::unique_ptr<juce::AudioFormat> createAiffFormat() { return std::make_unique<BridgedFormat> (tq::createAiffCodec()); }
    inline std::unique_ptr<juce::AudioFormat> createFlacFormat() { return std::make_unique<BridgedFormat> (tq::createFlacCodec()); }
    inline std::unique_ptr<juce::AudioFormat> createOggFormat()  { return std::make_unique<BridgedFormat> (tq::createOggVorbisCodec()); }
   #if JUCE_MAC
    inline std::unique_ptr<juce::AudioFormat> createMacCoreAudioFormat() { return std::make_unique<BridgedFormat> (tq::createMacExtAudioCodec()); }
   #endif
}
