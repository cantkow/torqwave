#pragma once

#include "tq/AudioBuffer.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    using MetadataMap = std::map<std::string, std::string>;

    /** Clean-room audio file reader interface (returns normalized 32-bit float planar samples). */
    class AudioFileReader
    {
    public:
        virtual ~AudioFileReader() = default;

        double sampleRate = 0.0;
        int numChannels = 0;
        int bitsPerSample = 0;
        bool usesFloatingPointData = false;
        uint32_t channelMask = 0;
        int64_t lengthInSamples = 0;
        std::string formatName;
        MetadataMap metadata;

        /** Reads up to numSamples starting at startSampleInFile into destChannels[0..numDestChannels-1]
            at destStartSample. Fills any out-of-range frames with silence. */
        virtual bool readSamples (float* const* destChannels, int numDestChannels,
                                  int destStartSample, int64_t startSampleInFile, int numSamples) = 0;

        bool read (AudioBuffer<float>& dest, int destStartSample, int numSamples,
                   int64_t readerStartSample, bool useReaderLeftChan = true, bool useReaderRightChan = true);
    };

    /** Clean-room audio file writer interface. */
    class AudioFileWriter
    {
    public:
        virtual ~AudioFileWriter() = default;

        double sampleRate = 0.0;
        int numChannels = 0;
        int bitsPerSample = 0;
        bool usesFloatingPointData = false;

        /** Writes numSamples from planar float channels[0..numChannels-1]. */
        virtual bool write (const float* const* channels, int numSamples) = 0;

        /** Finalizes headers/checksums and flushes output. Called automatically on destruction if needed. */
        virtual bool finalize() = 0;
    };

    struct AudioWriteOptions
    {
        double sampleRate = 48000.0;
        int numChannels = 2;
        int bitsPerSample = 24;
        bool floatingPoint = false;
        uint32_t channelMask = 0;
        int qualityOptionIndex = 0;
        MetadataMap metadata;
        bool allowBw64 = false;
        bool reserveRf64Placeholder = false;
    };

    /** Clean-room audio format codec interface (WAV/BWF/RF64, AIFF/AIFC, FLAC, MP3, Ogg/Vorbis, OS codecs). */
    class AudioCodec
    {
    public:
        virtual ~AudioCodec() = default;

        [[nodiscard]] virtual std::string getFormatName() const = 0;
        [[nodiscard]] virtual std::vector<std::string> getFileExtensions() const = 0;
        [[nodiscard]] virtual std::vector<int> getPossibleBitDepths() const = 0;
        [[nodiscard]] virtual std::vector<int> getPossibleSampleRates() const = 0;
        [[nodiscard]] virtual bool canRead() const noexcept  { return true; }
        [[nodiscard]] virtual bool canWrite() const noexcept { return false; }

        [[nodiscard]] virtual std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes) const = 0;
        [[nodiscard]] virtual std::unique_ptr<AudioFileReader> openFile (const std::filesystem::path& path) const;

        [[nodiscard]] virtual std::unique_ptr<AudioFileWriter> createFileWriter (
            const std::filesystem::path& path, const AudioWriteOptions& options) const
        {
            (void) path; (void) options;
            return nullptr;
        }
    };

    /** Registry of clean-room audio codecs. */
    class AudioCodecRegistry
    {
    public:
        void registerCodec (std::unique_ptr<AudioCodec> codec);
        void registerBuiltInCodecs();

        [[nodiscard]] const AudioCodec* findForExtension (std::string_view ext) const noexcept;
        [[nodiscard]] std::unique_ptr<AudioFileReader> openFile (const std::filesystem::path& path) const;
        [[nodiscard]] std::unique_ptr<AudioFileReader> openMemory (std::span<const uint8_t> bytes,
                                                                   std::string_view hintExtension = {}) const;

        [[nodiscard]] const std::vector<std::unique_ptr<AudioCodec>>& codecs() const noexcept { return list; }

    private:
        std::vector<std::unique_ptr<AudioCodec>> list;
    };

    // Built-in clean-room codec factories (100% from scratch, zero third-party)
    [[nodiscard]] std::unique_ptr<AudioCodec> createWavCodec();
    [[nodiscard]] std::unique_ptr<AudioCodec> createAiffCodec();
    [[nodiscard]] std::unique_ptr<AudioCodec> createFlacCodec();
    [[nodiscard]] std::unique_ptr<AudioCodec> createMp3Codec();
    [[nodiscard]] std::unique_ptr<AudioCodec> createOggVorbisCodec();
   #if defined(__APPLE__)
    [[nodiscard]] std::unique_ptr<AudioCodec> createMacExtAudioCodec();
   #endif
}
