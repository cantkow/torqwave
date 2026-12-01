#include "tq/AudioFormats.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace tq
{
bool AudioFileReader::read (AudioBuffer<float>& dest, int destStartSample, int numSamples,
                            int64_t readerStartSample, bool useReaderLeftChan, bool useReaderRightChan)
{
    if (numSamples <= 0)
        return true;

    const int destCh = dest.getNumChannels();
    if (destCh <= 0)
        return true;

    if (destCh == 1 && ! useReaderLeftChan && useReaderRightChan && numChannels >= 2)
    {
        AudioBuffer<float> tmp (2, numSamples);
        float* ptrs[2] = { tmp.getWritePointer (0), tmp.getWritePointer (1) };
        if (! readSamples (ptrs, 2, 0, readerStartSample, numSamples))
            return false;
        dest.copyFrom (0, destStartSample, tmp.getReadPointer (1), numSamples);
        return true;
    }

    return readSamples (dest.getArrayOfWritePointers(), destCh, destStartSample, readerStartSample, numSamples);
}

std::unique_ptr<AudioFileReader> AudioCodec::openFile (const std::filesystem::path& path) const
{
    std::ifstream in (path, std::ios::binary | std::ios::ate);
    if (! in)
        return nullptr;

    const auto sz = in.tellg();
    if (sz <= 0)
        return nullptr;

    std::vector<uint8_t> bytes (static_cast<size_t> (sz));
    in.seekg (0, std::ios::beg);
    if (! in.read (reinterpret_cast<char*> (bytes.data()), static_cast<std::streamsize> (bytes.size())))
        return nullptr;

    return openMemory (bytes);
}

void AudioCodecRegistry::registerCodec (std::unique_ptr<AudioCodec> codec)
{
    if (codec)
        list.push_back (std::move (codec));
}

void AudioCodecRegistry::registerBuiltInCodecs()
{
    registerCodec (createWavCodec());
    registerCodec (createAiffCodec());
    registerCodec (createFlacCodec());
    registerCodec (createOggVorbisCodec());
   #if defined(__APPLE__)
    registerCodec (createMacExtAudioCodec());
   #endif
}

namespace
{
    std::string normalizeExt (std::string_view ext)
    {
        std::string s (ext);
        if (! s.empty() && s[0] != '.')
            s.insert (s.begin(), '.');
        for (char& c : s)
            c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
        return s;
    }
}

const AudioCodec* AudioCodecRegistry::findForExtension (std::string_view ext) const noexcept
{
    const std::string target = normalizeExt (ext);
    for (const auto& c : list)
    {
        for (const auto& e : c->getFileExtensions())
            if (normalizeExt (e) == target)
                return c.get();
    }
    return nullptr;
}

std::unique_ptr<AudioFileReader> AudioCodecRegistry::openFile (const std::filesystem::path& path) const
{
    const std::string ext = path.extension().string();
    if (const auto* preferred = findForExtension (ext))
        if (auto r = preferred->openFile (path))
            return r;

    for (const auto& c : list)
        if (auto r = c->openFile (path))
            return r;

    return nullptr;
}

std::unique_ptr<AudioFileReader> AudioCodecRegistry::openMemory (std::span<const uint8_t> bytes,
                                                                 std::string_view hintExtension) const
{
    if (! hintExtension.empty())
        if (const auto* preferred = findForExtension (hintExtension))
            if (auto r = preferred->openMemory (bytes))
                return r;

    for (const auto& c : list)
        if (auto r = c->openMemory (bytes))
            return r;

    return nullptr;
}
}
