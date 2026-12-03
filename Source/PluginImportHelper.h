#pragma once

#include <torq/TorqHeader.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

/** Shared third-party plug-in matching, built-in <SLOT> XML helpers, and standard
    preset container packing (.vstpreset, .fxb/.fxp) used by DAW project importers and exporters. */
namespace PluginImportHelper
{
    enum class PluginFormat { unknown, vst2, vst3, clap, au };

    struct ExternalPluginRef
    {
        PluginFormat format = PluginFormat::unknown;
        torq::String name;
        torq::String vendor;
        torq::String filePath;
        torq::String uniqueId;          // VST3 32-hex FUID, CLAP string ID, AU triplet, or VST2 ID
        std::vector<uint8_t> rawState;  // format-native state bytes (.vstpreset, .fxb/.fxp, CLAP, AU plist)
    };

    const char* formatDisplayName (PluginFormat fmt) noexcept;
    const char* torqFormatName (PluginFormat fmt) noexcept;
    PluginFormat formatFromTorqName (const torq::String& formatName) noexcept;

    bool isSupportedThirdPartyFormat (const torq::String& formatName);
    int thirdPartyFormatPriority (const torq::String& formatName) noexcept;

    torq::String normalizePluginName (const torq::String& name);
    torq::String stemOfPath (const torq::String& path);

    bool parseHexFuid16 (const torq::String& hex, std::array<uint8_t, 16>& out) noexcept;
    int fnv1a32 (const uint8_t* data, size_t len) noexcept;

    PluginFormat inferFormatFromStateBytes (std::span<const uint8_t> state) noexcept;

    std::optional<torq::PluginDescription> findBuiltInDescription (const char* builtInId);

    std::unique_ptr<torq::XmlElement> buildSlotXmlWithRawState (const torq::PluginDescription& desc,
                                                                bool bypassed,
                                                                torq::uint32 slotId,
                                                                std::span<const uint8_t> rawState);

    std::unique_ptr<torq::XmlElement> buildBuiltInSlotXml (const torq::PluginDescription& desc,
                                                           const torq::XmlElement& stateXml,
                                                           bool bypassed,
                                                           torq::uint32 slotId);

    std::optional<torq::PluginDescription> findBestInstalledMatch (const torq::KnownPluginList& knownPlugins,
                                                                   const ExternalPluginRef& ref,
                                                                   const torq::String& fallbackDisplayName,
                                                                   bool& exactFormatMatchOut);

    /** Extract a 32-character uppercase hex VST3 class ID from a .vstpreset state or PluginDescription. */
    torq::String extractVst3ClassId32 (const torq::PluginDescription& desc,
                                       std::span<const uint8_t> stateBytes);

    /** Pack Torqwave VST3 state (<VST3PluginState>, raw IComponent, or existing .vstpreset)
        into a standard Steinberg .vstpreset container. */
    std::vector<uint8_t> packVst3Preset (const torq::String& classId32Hex,
                                         std::span<const uint8_t> torqStateBlob);

    /** Pack Torqwave VST2 state (TQ2C, TQ2P, or existing CcnK .fxb/.fxp) into a standard
        CcnK .fxb/.fxp container. */
    std::vector<uint8_t> packVst2FxbOrFxp (const torq::PluginDescription& desc,
                                           std::span<const uint8_t> torqStateBlob);

    /** Extract the DAWproject deviceID string for an installed third-party plug-in description. */
    torq::String deviceIdForExport (const torq::PluginDescription& desc,
                                    std::span<const uint8_t> stateBytes);
}
