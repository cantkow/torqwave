#include "FlpEffectMap.h"
#include "FlpImport.h"

#include <array>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > (512u * 1024u))
        return 0;

    static torq::AudioFormatManager formats;
    const std::span<const uint8_t> span (data, size);

    // 1. Fuzz full FLP Stage 1 + Stage 2 pipeline
    auto parsed = FlpImport::parseBuffer (span);
    if (parsed.ok())
    {
        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        // Pass empty sourceDir / extraSampleFolder so fuzzing never touches host disk.
        auto built = FlpImport::buildSession (parsed.project, torq::File(), formats, opts);
        (void) built.report.summaryText();
    }

    // 2. Fuzz Fruity Wrapper TLV decoder directly
    const auto wrapper = FlpEffectMap::decodeFruityWrapper (span);
    (void) wrapper.isWrapper;

    // 3. Fuzz stock FX + wrapper slot mapper directly across representative FL DLL names
    static constexpr std::array<const char*, 15> kFxDlls {
        "Fruity wrapper",
        "Fruity parametric EQ 2",
        "Fruity Reeverb 2",
        "Fruity Convolver",
        "Fruity delay 3",
        "Fruity Compressor",
        "Fruity Limiter",
        "Fruity multiband compressor",
        "Fruity Chorus",
        "Fruity Flanger",
        "Fruity Phaser",
        "Fruity Fast Dist",
        "Gross Beat",
        "Fruity Stereo Shaper",
        "Patcher"
    };

    const char* dll = kFxDlls[static_cast<size_t> (data[0]) % kFxDlls.size()];
    const std::span<const uint8_t> fxState = (size > 1) ? span.subspan (1) : span;
    torq::uint32 nextSlotId = 1u;
    const auto mapped = FlpEffectMap::mapMixerFxSlot (dll, dll, fxState, (data[0] & 0x80u) != 0,
                                                      nextSlotId, nullptr);
    (void) mapped.size();

    return 0;
}
