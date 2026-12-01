#include "tq/AudioFormats.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace
{
    void exerciseReader (tq::AudioFileReader* reader)
    {
        if (reader == nullptr)
            return;

        // Bound channels and read sizes so malformed headers claiming huge counts
        // are exercised safely without triggering intentional OOM in the harness itself.
        const int ch = std::clamp (reader->numChannels, 1, 8);
        constexpr int kBlock = 512;

        std::vector<std::vector<float>> storage (static_cast<size_t> (ch), std::vector<float> (kBlock, 0.0f));
        std::array<float*, 8> ptrs {};
        for (int i = 0; i < ch; ++i)
            ptrs[static_cast<size_t> (i)] = storage[static_cast<size_t> (i)].data();

        (void) reader->readSamples (ptrs.data(), ch, 0, 0, kBlock);

        if (reader->lengthInSamples > kBlock)
        {
            const int64_t mid = std::min<int64_t> (reader->lengthInSamples / 2, 1 << 20);
            (void) reader->readSamples (ptrs.data(), ch, 0, mid, kBlock);
        }

        // Exercise negative and past-EOF positions.
        (void) reader->readSamples (ptrs.data(), ch, 0, -16, 64);
        if (reader->lengthInSamples >= 0 && reader->lengthInSamples < (1LL << 30))
            (void) reader->readSamples (ptrs.data(), ch, 0, reader->lengthInSamples + 16, 64);
    }
}

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 2 || size > (4u << 20))
        return 0;

    static const auto wav  = tq::createWavCodec();
    static const auto aiff = tq::createAiffCodec();
    static const auto flac = tq::createFlacCodec();
    static const auto ogg  = tq::createOggVorbisCodec();

    const uint8_t selector = data[0] % 5u;
    const std::span<const uint8_t> payload (data + 1, size - 1);

    switch (selector)
    {
        case 0: exerciseReader (wav->openMemory (payload).get());  break;
        case 1: exerciseReader (aiff->openMemory (payload).get()); break;
        case 2: exerciseReader (flac->openMemory (payload).get()); break;
        case 3: exerciseReader (ogg->openMemory (payload).get());  break;
        default:
        {
            // Also allow raw header-first corpus files without selector byte (RIFF, RF64, BW64).
            const std::span<const uint8_t> raw (data, size);
            if (size >= 4 && ((data[0] == 'R' && (data[1] == 'I' || data[1] == 'F'))
                              || (data[0] == 'B' && data[1] == 'W')))
                exerciseReader (wav->openMemory (raw).get());
            else if (size >= 4 && data[0] == 'F' && data[1] == 'O')
                exerciseReader (aiff->openMemory (raw).get());
            else if (size >= 4 && data[0] == 'f' && data[1] == 'L')
                exerciseReader (flac->openMemory (raw).get());
            else
                exerciseReader (ogg->openMemory (raw).get());
            break;
        }
    }

    return 0;
}
