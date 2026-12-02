#pragma once

#include <torq/TorqHeader.h>
#include "BuiltInEffects.h"
#include "CreativeEffects.h"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace FlpEffectMap
{
    enum class WrapperFormat { unknown, vst2, vst3, clap, au };

    struct WrapperInfo
    {
        bool isWrapper = false;
        WrapperFormat format = WrapperFormat::unknown;
        torq::String pluginName;
        torq::String vendor;
        torq::String filePath;
        torq::String uniqueId;          // VST3 32-hex FUID, CLAP string ID, or AU 4CC triplet
        std::vector<uint8_t> rawState;  // inner component/controller/clap/au state bytes
    };

    struct MappedPlugin
    {
        bool mapped = false;
        bool isVst2Skipped = false;
        torq::String displayName;
        torq::String note;              // warning/skip reason when !mapped (or mapping details)
        std::unique_ptr<torq::XmlElement> pluginXml; // <SLOT> child ready for <EFFECTS>
        torq::uint32 slotId = 0;
        bool takesSidechain = false;    // true when matched built-in/plugin accepts sidechain
    };

    struct ThreeXOscParams
    {
        int shapes[3] = { 0, 0, 0 };                  // 0=sine, 1=triangle, 2=square, 3=saw, 4=rounded saw, 5=noise
        int coarseSemi[3] = { 0, -12, -24 };          // semitones (-24..+24)
        int fineCents[3] = { 0, 0, 0 };               // cents (-100..+100)
        float stereoDetune[3] = { 0.0f, 0.0f, 0.0f }; // cents (-100..+100)
        float mixLevel[3] = { 1.0f, 0.5f, 0.25f };    // normalized 0..1
        float pan[3] = { 0.0f, 0.0f, 0.0f };          // -1..+1
        bool valid = false;
    };

    struct FpcLayer
    {
        torq::String samplePath;
        int lowVel = 1;
        int highVel = 127;
        float gainDb = 0.0f;
        float pan = 0.0f;
    };

    struct FpcPad
    {
        torq::String name;
        int midiNote = 36;
        float gainDb = 0.0f;
        float pan = 0.0f;
        int cutGroup = 0;
        int mixerOffset = 0;
        std::vector<FpcLayer> layers;
    };

    struct FpcParams
    {
        std::vector<FpcPad> pads;
        bool valid = false;
    };

    struct SliceRegion
    {
        torq::String name;
        torq::int64 startFrame = 0;
        torq::int64 endFrame = -1;
        int midiKey = -1;
    };

    struct SlicexParams
    {
        torq::String samplePath;
        std::vector<SliceRegion> slices;
        int rootKey = 60;
        bool valid = false;
    };

    /** Decode a Fruity Wrapper event 213 binary blob cleanly (bounds-checked, fuzz-safe). */
    WrapperInfo decodeFruityWrapper (std::span<const uint8_t> stateBytes);

    /** Decode an FL 3xOsc state blob cleanly (bounds-checked, fuzz-safe). */
    ThreeXOscParams decode3xOsc (std::span<const uint8_t> stateBytes);

    /** Decode an FL FPC state blob cleanly (bounds-checked, fuzz-safe). */
    FpcParams decodeFpc (std::span<const uint8_t> stateBytes);

    /** Decode an FL Slicex / Fruity Slicer state blob cleanly (bounds-checked, fuzz-safe). */
    SlicexParams decodeSlicex (std::span<const uint8_t> stateBytes);

    /** Translate a single FL generator or instrument slot (or single FX slot) into a Torqwave <SLOT> XML element. */
    MappedPlugin mapSlot (const torq::String& pluginDll,
                          const torq::String& displayName,
                          std::span<const uint8_t> stateBytes,
                          bool bypassed,
                          torq::uint32 slotId,
                          const torq::KnownPluginList* knownPlugins,
                          const std::function<torq::File (const torq::String&)>& resolveSample = {});

    /** Translate an FL mixer FX slot into 0, 1, or 2 Torqwave <SLOT> XML elements (e.g. Parametric EQ 2 with 6-7 active bands splits cleanly across 2 Torqwave ParametricEq instances). */
    std::vector<MappedPlugin> mapMixerFxSlot (const torq::String& pluginDll,
                                              const torq::String& displayName,
                                              std::span<const uint8_t> stateBytes,
                                              bool bypassed,
                                              torq::uint32& nextSlotId,
                                              const torq::KnownPluginList* knownPlugins,
                                              const std::function<torq::File (const torq::String&)>& resolveSample = {});
}
