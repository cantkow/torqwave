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

    // 1. Fuzz full FLP Stage 1 + Stage 2 pipeline (default active arrangement + multi-arrangement -2 + slides)
    auto parsed = FlpImport::parseBuffer (span);
    if (parsed.ok())
    {
        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        opts.arrangementIndex = ((data[0] & 0x01u) != 0 || parsed.project.arrangements.size() > 1) ? -2 : -1;
        opts.convertMonophonicSlides = (data[0] & 0x02u) == 0;
        // Pass empty sourceDir / extraSampleFolder so fuzzing never touches host disk.
        auto built = FlpImport::buildSession (parsed.project, torq::File(), formats, opts);
        (void) built.report.summaryText();
    }

    // 2. Fuzz Fruity Wrapper and Phase 3.2 specialized generator decoders directly
    const auto wrapper = FlpEffectMap::decodeFruityWrapper (span);
    (void) wrapper.isWrapper;

    const auto osc3 = FlpEffectMap::decode3xOsc (span);
    if (osc3.valid)
        (void) FlpEffectMap::mapSlot ("3x Osc", "3x Osc", span, false, 1u, nullptr);

    const auto fpc = FlpEffectMap::decodeFpc (span);
    if (fpc.valid)
        (void) FlpEffectMap::mapSlot ("FPC", "FPC", span, false, 1u, nullptr);

    const auto slx = FlpEffectMap::decodeSlicex (span);
    if (slx.valid)
        (void) FlpEffectMap::mapSlot ("Slicex", "Slicex", span, false, 1u, nullptr);

    // 3. Fuzz stock FX + wrapper slot mapper directly across representative FL DLL names
    const std::span<const uint8_t> subState = (size > 1) ? span.subspan (1) : span;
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
    torq::uint32 nextSlotId = 1u;
    const auto mapped = FlpEffectMap::mapMixerFxSlot (dll, dll, subState, (data[0] & 0x80u) != 0,
                                                      nextSlotId, nullptr);
    (void) mapped.size();

    return 0;
}
