#include "PluginImportHelper.h"

#include "BuiltInEffects.h"

#include <tq/WireFormat.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>

namespace PluginImportHelper
{
namespace
{
    uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return static_cast<uint32_t> (p[0])
             | (static_cast<uint32_t> (p[1]) << 8)
             | (static_cast<uint32_t> (p[2]) << 16)
             | (static_cast<uint32_t> (p[3]) << 24);
    }

    void appendLE32 (std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back (static_cast<uint8_t> (v & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 8) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 16) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 24) & 0xffu));
    }

    void appendLE64 (std::vector<uint8_t>& out, uint64_t v)
    {
        for (int i = 0; i < 8; ++i)
            out.push_back (static_cast<uint8_t> ((v >> (i * 8)) & 0xffu));
    }

    void appendBE32 (std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back (static_cast<uint8_t> ((v >> 24) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 16) & 0xffu));
        out.push_back (static_cast<uint8_t> ((v >> 8) & 0xffu));
        out.push_back (static_cast<uint8_t> (v & 0xffu));
    }

    int hexNibble (char c) noexcept
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    }

    torq::String cleanHexString (const torq::String& raw)
    {
        std::string s;
        const auto utf8 = raw.toStdString();
        s.reserve (utf8.size());
        for (char c : utf8)
        {
            if (hexNibble (c) >= 0)
                s.push_back (static_cast<char> (std::toupper (static_cast<unsigned char> (c))));
        }
        return torq::String (s);
    }

    torq::String normalizeAuTriplet (const torq::String& raw)
    {
        auto s = raw.trim();
        if (s.contains ("/"))
            s = s.fromLastOccurrenceOf ("/", false, false);
        s = s.replace (":", ",");
        s = s.replace ("-", ",");
        return s.trim();
    }

    bool parseVst2Id (const torq::String& uidStr, uint32_t& outId) noexcept
    {
        const auto trimmed = uidStr.trim();
        if (trimmed.isEmpty())
            return false;

        // 1) 8-char hex string (e.g. "56737432")
        if (trimmed.length() == 8)
        {
            bool allHex = true;
            uint32_t val = 0;
            for (int i = 0; i < 8; ++i)
            {
                const int n = hexNibble (static_cast<char> (trimmed[i]));
                if (n < 0) { allHex = false; break; }
                val = (val << 4) | static_cast<uint32_t> (n);
            }
            if (allHex)
            {
                outId = val;
                return true;
            }
        }

        // 2) Signed/unsigned decimal integer (common in DAWproject Vst2Plugin deviceID)
        bool allDigits = true;
        int start = 0;
        if (trimmed[0] == '-' || trimmed[0] == '+')
            start = 1;
        if (start < trimmed.length())
        {
            for (int i = start; i < trimmed.length(); ++i)
            {
                if (trimmed[i] < '0' || trimmed[i] > '9')
                {
                    allDigits = false;
                    break;
                }
            }
            if (allDigits)
            {
                outId = static_cast<uint32_t> (trimmed.getLargeIntValue());
                return true;
            }
        }

        // 3) 4-character FourCC
        if (trimmed.length() == 4)
        {
            const auto utf8 = trimmed.toStdString();
            if (utf8.size() == 4)
            {
                outId = (static_cast<uint32_t> (static_cast<uint8_t> (utf8[0])) << 24)
                      | (static_cast<uint32_t> (static_cast<uint8_t> (utf8[1])) << 16)
                      | (static_cast<uint32_t> (static_cast<uint8_t> (utf8[2])) << 8)
                      | static_cast<uint32_t> (static_cast<uint8_t> (utf8[3]));
                return true;
            }
        }

        return false;
    }

    bool matchesExactFormatId (const torq::PluginDescription& desc, const ExternalPluginRef& ref)
    {
        if (desc.pluginFormatName != torqFormatName (ref.format))
            return false;

        if (ref.uniqueId.isEmpty())
            return false;

        switch (ref.format)
        {
            case PluginFormat::vst3:
            {
                const auto cleanHex = cleanHexString (ref.uniqueId);
                std::array<uint8_t, 16> fuid {};
                if (parseHexFuid16 (cleanHex, fuid))
                {
                    const int hashed = fnv1a32 (fuid.data(), fuid.size());
                    if (desc.uniqueId == hashed || desc.deprecatedUid == hashed)
                        return true;
                }
                if (cleanHex.isNotEmpty() && desc.fileOrIdentifier.containsIgnoreCase (cleanHex))
                    return true;
                if (desc.fileOrIdentifier.containsIgnoreCase (ref.uniqueId))
                    return true;
                if (desc.uniqueId != 0 && torq::String::toHexString (desc.uniqueId).equalsIgnoreCase (cleanHex))
                    return true;
                return false;
            }
            case PluginFormat::clap:
            {
                const int sep = desc.fileOrIdentifier.lastIndexOfChar ('|');
                const auto clapId = sep >= 0 ? desc.fileOrIdentifier.substring (sep + 1) : desc.fileOrIdentifier;
                if (clapId.equalsIgnoreCase (ref.uniqueId) || desc.fileOrIdentifier.equalsIgnoreCase (ref.uniqueId))
                    return true;
                const int hashed = static_cast<int> (ref.uniqueId.hashCode());
                if (desc.uniqueId != 0 && (desc.uniqueId == hashed || desc.deprecatedUid == hashed))
                    return true;
                return false;
            }
            case PluginFormat::au:
            {
                const auto descTriplet = normalizeAuTriplet (desc.fileOrIdentifier);
                const auto refTriplet = normalizeAuTriplet (ref.uniqueId);
                return (refTriplet.isNotEmpty() && descTriplet.equalsIgnoreCase (refTriplet))
                    || desc.fileOrIdentifier.equalsIgnoreCase (ref.uniqueId);
            }
            case PluginFormat::vst2:
            {
                uint32_t be = 0;
                if (desc.uniqueId != 0 && parseVst2Id (ref.uniqueId, be))
                {
                    const uint32_t le = ((be & 0xffu) << 24)
                                      | ((be & 0xff00u) << 8)
                                      | ((be >> 8) & 0xff00u)
                                      | ((be >> 24) & 0xffu);
                    const uint32_t descUid = static_cast<uint32_t> (desc.uniqueId);
                    if (descUid == be || descUid == le)
                        return true;
                }
                return false;
            }
            case PluginFormat::unknown:
                return false;
        }
        return false;
    }

    bool matchesNormalizedName (const torq::PluginDescription& desc,
                                const torq::String& targetNorm,
                                const torq::String& vendorNorm,
                                const torq::String& fileStemNorm)
    {
        if (targetNorm.isEmpty() && fileStemNorm.isEmpty())
            return false;

        const auto dName = normalizePluginName (desc.name);
        const auto dDesc = normalizePluginName (desc.descriptiveName);
        const auto dVendorName = normalizePluginName (desc.manufacturerName + " " + desc.name);

        const auto check = [&] (const torq::String& cand) -> bool
        {
            if (cand.isEmpty())
                return false;
            if (cand == dName || cand == dDesc || cand == dVendorName)
                return true;
            if (vendorNorm.isNotEmpty() && (vendorNorm + dName) == cand)
                return true;
            return false;
        };

        return check (targetNorm) || check (fileStemNorm);
    }
} // namespace

const char* formatDisplayName (PluginFormat fmt) noexcept
{
    switch (fmt)
    {
        case PluginFormat::vst2: return "VST2";
        case PluginFormat::vst3: return "VST3";
        case PluginFormat::clap: return "CLAP";
        case PluginFormat::au:   return "AudioUnit";
        case PluginFormat::unknown: break;
    }
    return "Unknown";
}

const char* torqFormatName (PluginFormat fmt) noexcept
{
    switch (fmt)
    {
        case PluginFormat::vst3: return "VST3";
        case PluginFormat::clap: return "CLAP";
        case PluginFormat::au:   return "AudioUnit";
        case PluginFormat::vst2: return "VST2";
        case PluginFormat::unknown: break;
    }
    return "";
}

PluginFormat formatFromTorqName (const torq::String& formatName) noexcept
{
    if (formatName == "VST3")      return PluginFormat::vst3;
    if (formatName == "CLAP")      return PluginFormat::clap;
    if (formatName == "AudioUnit") return PluginFormat::au;
    if (formatName == "VST2")      return PluginFormat::vst2;
    return PluginFormat::unknown;
}

bool isSupportedThirdPartyFormat (const torq::String& formatName)
{
    return formatName == "VST3" || formatName == "CLAP" || formatName == "AudioUnit" || formatName == "VST2";
}

int thirdPartyFormatPriority (const torq::String& formatName) noexcept
{
    if (formatName == "VST3")      return 4;
    if (formatName == "CLAP")      return 3;
    if (formatName == "AudioUnit") return 2;
    if (formatName == "VST2")      return 1;
    return 0;
}

torq::String normalizePluginName (const torq::String& name)
{
    std::string out;
    const auto utf8 = name.toStdString();
    out.reserve (utf8.size());
    for (unsigned char c : utf8)
    {
        if (std::isalnum (c))
            out.push_back (static_cast<char> (std::tolower (c)));
    }
    return torq::String (out);
}

torq::String stemOfPath (const torq::String& path)
{
    auto s = path.replaceCharacter ('\\', '/');
    const int slash = s.lastIndexOfChar ('/');
    if (slash >= 0)
        s = s.substring (slash + 1);
    const int dot = s.lastIndexOfChar ('.');
    if (dot > 0)
        s = s.substring (0, dot);
    return s.trim();
}

bool parseHexFuid16 (const torq::String& hex, std::array<uint8_t, 16>& out) noexcept
{
    const auto clean = cleanHexString (hex);
    if (clean.length() != 32)
        return false;
    const auto utf8 = clean.toStdString();
    if (utf8.size() != 32)
        return false;
    for (size_t i = 0; i < 16; ++i)
    {
        const int hi = hexNibble (utf8[i * 2]);
        const int lo = hexNibble (utf8[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<uint8_t> ((hi << 4) | lo);
    }
    return true;
}

int fnv1a32 (const uint8_t* data, size_t len) noexcept
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i)
    {
        h ^= data[i];
        h *= 16777619u;
    }
    return static_cast<int> (h);
}

PluginFormat inferFormatFromStateBytes (std::span<const uint8_t> state) noexcept
{
    if (state.size() >= 48 && std::memcmp (state.data(), "VST3", 4) == 0)
        return PluginFormat::vst3;
    if (state.size() >= 4 && std::memcmp (state.data(), "CcnK", 4) == 0)
        return PluginFormat::vst2;
    if (state.size() >= 8 && std::memcmp (state.data(), "bplist00", 8) == 0)
        return PluginFormat::au;
    if (state.size() >= 16)
    {
        const std::string_view sv (reinterpret_cast<const char*> (state.data()),
                                    std::min<size_t> (state.size(), 256u));
        if (sv.find ("<plist") != std::string_view::npos)
            return PluginFormat::au;
        if (sv.find ("<VST3PluginState") != std::string_view::npos)
            return PluginFormat::vst3;
    }
    return PluginFormat::unknown;
}

std::optional<torq::PluginDescription> findBuiltInDescription (const char* builtInId)
{
    static const torq::Array<torq::PluginDescription> kBuiltIns = BuiltInEffects::getDescriptions();
    for (const auto& d : kBuiltIns)
        if (d.fileOrIdentifier == builtInId)
            return d;
    return std::nullopt;
}

std::unique_ptr<torq::XmlElement> buildSlotXmlWithRawState (const torq::PluginDescription& desc,
                                                            bool bypassed,
                                                            torq::uint32 slotId,
                                                            std::span<const uint8_t> rawState)
{
    auto slot = std::make_unique<torq::XmlElement> ("SLOT");
    slot->setAttribute ("bypassed", bypassed);
    slot->setAttribute ("id", static_cast<int> (slotId));

    if (auto descXml = desc.createXml())
        slot->addChildElement (descXml.release());

    if (! rawState.empty())
    {
        torq::MemoryBlock block (rawState.data(), rawState.size());
        slot->createNewChildElement ("STATE")->addTextElement (block.toBase64Encoding());
    }

    return slot;
}

std::unique_ptr<torq::XmlElement> buildBuiltInSlotXml (const torq::PluginDescription& desc,
                                                       const torq::XmlElement& stateXml,
                                                       bool bypassed,
                                                       torq::uint32 slotId)
{
    torq::MemoryBlock binary;
    torq::AudioProcessor::copyXmlToBinary (stateXml, binary);
    std::span<const uint8_t> bytes (static_cast<const uint8_t*> (binary.getData()), binary.getSize());
    return buildSlotXmlWithRawState (desc, bypassed, slotId, bytes);
}

std::optional<torq::PluginDescription> findBestInstalledMatch (const torq::KnownPluginList& knownPlugins,
                                                               const ExternalPluginRef& ref,
                                                               const torq::String& fallbackDisplayName,
                                                               bool& exactFormatMatchOut)
{
    exactFormatMatchOut = false;
    const auto types = knownPlugins.getTypes();
    const torq::String wantedFmt = torqFormatName (ref.format);

    // Pass 1: exact format + uniqueId / fileOrIdentifier
    if (wantedFmt.isNotEmpty() && ref.uniqueId.isNotEmpty())
    {
        for (const auto& d : types)
        {
            if (d.pluginFormatName == BuiltInEffects::formatName)
                continue;
            if (matchesExactFormatId (d, ref))
            {
                exactFormatMatchOut = true;
                return d;
            }
        }
    }

    const auto nameSource = ref.name.isNotEmpty() ? ref.name : fallbackDisplayName;
    const auto targetNorm = normalizePluginName (nameSource);
    const auto vendorNorm = normalizePluginName (ref.vendor);
    const auto stemNorm   = normalizePluginName (stemOfPath (ref.filePath));

    // Pass 2: same format + normalized name (preferring matching vendor)
    if (wantedFmt.isNotEmpty())
    {
        std::optional<torq::PluginDescription> best;
        bool bestVendorMatched = false;
        for (const auto& d : types)
        {
            if (d.pluginFormatName != wantedFmt)
                continue;
            if (! matchesNormalizedName (d, targetNorm, vendorNorm, stemNorm))
                continue;

            const bool vMatch = vendorNorm.isNotEmpty()
                             && normalizePluginName (d.manufacturerName) == vendorNorm;
            if (! best.has_value() || (vMatch && ! bestVendorMatched))
            {
                best = d;
                bestVendorMatched = vMatch;
            }
        }
        if (best.has_value())
        {
            exactFormatMatchOut = true;
            return best;
        }
    }

    // Pass 3: cross-format (VST3 > CLAP > AudioUnit > VST2) + normalized name
    std::optional<torq::PluginDescription> bestCross;
    int bestScore = -1;
    for (const auto& d : types)
    {
        if (! isSupportedThirdPartyFormat (d.pluginFormatName))
            continue;
        if (! matchesNormalizedName (d, targetNorm, vendorNorm, stemNorm))
            continue;

        int score = thirdPartyFormatPriority (d.pluginFormatName) * 10;
        if (vendorNorm.isNotEmpty() && normalizePluginName (d.manufacturerName) == vendorNorm)
            score += 5;

        if (score > bestScore)
        {
            bestScore = score;
            bestCross = d;
        }
    }

    return bestCross;
}

torq::String extractVst3ClassId32 (const torq::PluginDescription& desc,
                                   std::span<const uint8_t> stateBytes)
{
    // 1) If state is already a Steinberg .vstpreset, read its 32-char classID directly.
    if (stateBytes.size() >= 40 && std::memcmp (stateBytes.data(), "VST3", 4) == 0)
    {
        std::string id (reinterpret_cast<const char*> (stateBytes.data() + 8), 32);
        const auto clean = cleanHexString (torq::String (id));
        if (clean.length() == 32)
            return clean;
    }

    // 2) Check if fileOrIdentifier embeds a 32-hex FUID (e.g. "path|AABBCC...").
    const int pipe = desc.fileOrIdentifier.lastIndexOfChar ('|');
    if (pipe >= 0)
    {
        const auto suffix = cleanHexString (desc.fileOrIdentifier.substring (pipe + 1));
        if (suffix.length() == 32)
            return suffix;
    }

    // 3) Fallback: 8-char uppercase hex of uniqueId zero-padded to 32 chars.
    const auto hex = torq::String::toHexString (static_cast<uint32_t> (desc.uniqueId)).toUpperCase();
    return hex.paddedLeft ('0', 32);
}

std::vector<uint8_t> packVst3Preset (const torq::String& classId32Hex,
                                     std::span<const uint8_t> torqStateBlob)
{
    if (torqStateBlob.empty())
        return {};

    // Already a valid .vstpreset container? Pass through.
    if (torqStateBlob.size() >= 48 && std::memcmp (torqStateBlob.data(), "VST3", 4) == 0)
        return std::vector<uint8_t> (torqStateBlob.begin(), torqStateBlob.end());

    const auto parts = tq::WireFormat::unpackVst3State (torqStateBlob);
    if (parts.component.empty() && ! parts.hasController)
        return {};

    const auto cleanId = cleanHexString (classId32Hex).paddedLeft ('0', 32).substring (0, 32).toStdString();

    const uint64_t compOffset = 48u;
    const uint64_t compSize = parts.component.size();
    const uint64_t ctrlOffset = compOffset + compSize;
    const uint64_t ctrlSize = parts.hasController ? parts.controller.size() : 0u;
    const uint64_t listOffset = ctrlOffset + ctrlSize;
    const uint32_t chunkCount = parts.hasController ? 2u : 1u;

    std::vector<uint8_t> out;
    out.reserve (static_cast<size_t> (listOffset) + 8u + static_cast<size_t> (chunkCount) * 20u);

    // Header (48 bytes): "VST3" + int32 version(1) + 32-char classID + int64 listOffset
    out.insert (out.end(), { 'V', 'S', 'T', '3' });
    appendLE32 (out, 1u);
    out.insert (out.end(), cleanId.begin(), cleanId.end());
    appendLE64 (out, listOffset);

    // Payloads
    out.insert (out.end(), parts.component.begin(), parts.component.end());
    if (parts.hasController)
        out.insert (out.end(), parts.controller.begin(), parts.controller.end());

    // Chunk list
    out.insert (out.end(), { 'L', 'i', 's', 't' });
    appendLE32 (out, chunkCount);

    out.insert (out.end(), { 'C', 'o', 'm', 'p' });
    appendLE64 (out, compOffset);
    appendLE64 (out, compSize);

    if (parts.hasController)
    {
        out.insert (out.end(), { 'C', 'o', 'n', 't' });
        appendLE64 (out, ctrlOffset);
        appendLE64 (out, ctrlSize);
    }

    return out;
}

std::vector<uint8_t> packVst2FxbOrFxp (const torq::PluginDescription& desc,
                                       std::span<const uint8_t> torqStateBlob)
{
    if (torqStateBlob.empty())
        return {};

    // Already a standard .fxb/.fxp ("CcnK") container? Pass through.
    if (torqStateBlob.size() >= 28 && std::memcmp (torqStateBlob.data(), "CcnK", 4) == 0)
        return std::vector<uint8_t> (torqStateBlob.begin(), torqStateBlob.end());

    // 1) Torqwave chunk state ("TQ2C") -> standard .fxb ("FBCh") or .fxp ("FPCh")
    if (torqStateBlob.size() >= 24 && std::memcmp (torqStateBlob.data(), "TQ2C", 4) == 0)
    {
        const uint32_t fxId = readLE32 (torqStateBlob.data() + 8);
        const uint32_t curProg = readLE32 (torqStateBlob.data() + 12);
        const uint32_t isPreset = readLE32 (torqStateBlob.data() + 16);
        const uint32_t payloadLen = readLE32 (torqStateBlob.data() + 20);
        if (static_cast<size_t> (payloadLen) <= torqStateBlob.size() - 24u && payloadLen <= 0xffffff00u)
        {
            const uint32_t uid = fxId != 0 ? fxId : static_cast<uint32_t> (desc.uniqueId);
            std::vector<uint8_t> out;
            if (isPreset != 0)
            {
                // .fxp FPCh: 60-byte header + chunk
                out.reserve (60u + static_cast<size_t> (payloadLen));
                out.insert (out.end(), { 'C', 'c', 'n', 'K' });
                appendBE32 (out, 52u + payloadLen);
                out.insert (out.end(), { 'F', 'P', 'C', 'h' });
                appendBE32 (out, 1u); // version
                appendBE32 (out, uid);
                appendBE32 (out, 1u); // fxVersion
                appendBE32 (out, 0u); // numParams
                for (int i = 0; i < 28; ++i) out.push_back (0); // prgName
                appendBE32 (out, payloadLen);
            }
            else
            {
                // .fxb FBCh: 160-byte header + chunk
                out.reserve (160u + static_cast<size_t> (payloadLen));
                out.insert (out.end(), { 'C', 'c', 'n', 'K' });
                appendBE32 (out, 152u + payloadLen);
                out.insert (out.end(), { 'F', 'B', 'C', 'h' });
                appendBE32 (out, 2u); // version
                appendBE32 (out, uid);
                appendBE32 (out, 1u); // fxVersion
                appendBE32 (out, 1u); // numPrograms
                appendBE32 (out, curProg);
                for (int i = 0; i < 124; ++i) out.push_back (0); // future[124]
                appendBE32 (out, payloadLen);
            }
            out.insert (out.end(),
                        torqStateBlob.begin() + 24,
                        torqStateBlob.begin() + 24 + static_cast<std::ptrdiff_t> (payloadLen));
            return out;
        }
    }

    // 2) Torqwave parameter state ("TQ2P") -> standard .fxp ("FxCk")
    if (torqStateBlob.size() >= 20 && std::memcmp (torqStateBlob.data(), "TQ2P", 4) == 0)
    {
        const uint32_t fxId = readLE32 (torqStateBlob.data() + 8);
        const uint32_t count = readLE32 (torqStateBlob.data() + 16);
        if (count <= 65536u && 20u + static_cast<size_t> (count) * 4u <= torqStateBlob.size())
        {
            const uint32_t uid = fxId != 0 ? fxId : static_cast<uint32_t> (desc.uniqueId);
            std::vector<uint8_t> out;
            out.reserve (56u + static_cast<size_t> (count) * 4u);
            out.insert (out.end(), { 'C', 'c', 'n', 'K' });
            appendBE32 (out, 48u + count * 4u);
            out.insert (out.end(), { 'F', 'x', 'C', 'k' });
            appendBE32 (out, 1u);
            appendBE32 (out, uid);
            appendBE32 (out, 1u);
            appendBE32 (out, count);
            for (int i = 0; i < 28; ++i) out.push_back (0);
            for (uint32_t i = 0; i < count; ++i)
            {
                const uint32_t leBits = readLE32 (torqStateBlob.data() + 20u + i * 4u);
                appendBE32 (out, leBits);
            }
            return out;
        }
    }

    return std::vector<uint8_t> (torqStateBlob.begin(), torqStateBlob.end());
}

torq::String deviceIdForExport (const torq::PluginDescription& desc,
                                std::span<const uint8_t> stateBytes)
{
    const auto fmt = formatFromTorqName (desc.pluginFormatName);
    switch (fmt)
    {
        case PluginFormat::vst3:
            return extractVst3ClassId32 (desc, stateBytes);
        case PluginFormat::clap:
        {
            const int sep = desc.fileOrIdentifier.lastIndexOfChar ('|');
            return sep >= 0 ? desc.fileOrIdentifier.substring (sep + 1) : desc.fileOrIdentifier;
        }
        case PluginFormat::au:
            return normalizeAuTriplet (desc.fileOrIdentifier);
        case PluginFormat::vst2:
            return desc.uniqueId != 0 ? torq::String (desc.uniqueId) : torq::String();
        case PluginFormat::unknown:
            return desc.fileOrIdentifier;
    }
    return {};
}
} // namespace PluginImportHelper
