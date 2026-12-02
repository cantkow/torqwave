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

    /** Decode a Fruity Wrapper event 213 binary blob cleanly (bounds-checked, fuzz-safe). */
    WrapperInfo decodeFruityWrapper (std::span<const uint8_t> stateBytes);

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
