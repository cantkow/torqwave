#include "FlpEffectMap.h"

#include "AudioFileIO.h"
#include "Convolver.h"
#include "DrumMachine.h"
#include "Sampler.h"
#include "WaveSynth.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace FlpEffectMap
{
namespace
{
    constexpr size_t maxWrapperChunkBytes = 32u * 1024u * 1024u;
    constexpr size_t maxWrapperChunks     = 512u;
    constexpr size_t maxStringBytes       = 4096u;
    constexpr size_t maxIrPathChars       = 512u;
    constexpr double defaultShelfQ        = 0.7071067811865476;

    //==========================================================================
    // Bounds-checked little-endian reader and numeric safety helpers

    class ByteReader
    {
    public:
        explicit ByteReader (std::span<const uint8_t> s) noexcept : data (s) {}

        size_t size() const noexcept      { return data.size(); }
        size_t position() const noexcept  { return pos; }
        size_t remaining() const noexcept { return pos <= data.size() ? (data.size() - pos) : 0; }

        bool seek (size_t offset) noexcept
        {
            if (offset > data.size())
                return false;
            pos = offset;
            return true;
        }

        bool skip (size_t n) noexcept
        {
            if (n > remaining())
                return false;
            pos += n;
            return true;
        }

        bool readU8 (uint8_t& out) noexcept
        {
            if (remaining() < 1)
                return false;
            out = data[pos++];
            return true;
        }

        bool readU16 (uint16_t& out) noexcept
        {
            if (remaining() < 2)
                return false;
            out = static_cast<uint16_t> (static_cast<uint16_t> (data[pos])
                                         | (static_cast<uint16_t> (data[pos + 1]) << 8));
            pos += 2;
            return true;
        }

        bool readU32 (uint32_t& out) noexcept
        {
            if (remaining() < 4)
                return false;
            out = static_cast<uint32_t> (data[pos])
                | (static_cast<uint32_t> (data[pos + 1]) << 8)
                | (static_cast<uint32_t> (data[pos + 2]) << 16)
                | (static_cast<uint32_t> (data[pos + 3]) << 24);
            pos += 4;
            return true;
        }

        bool readI32 (int32_t& out) noexcept
        {
            uint32_t u = 0;
            if (! readU32 (u))
                return false;
            out = static_cast<int32_t> (u);
            return true;
        }

        bool readU64 (uint64_t& out) noexcept
        {
            uint32_t lo = 0, hi = 0;
            if (! readU32 (lo) || ! readU32 (hi))
                return false;
            out = static_cast<uint64_t> (lo) | (static_cast<uint64_t> (hi) << 32);
            return true;
        }

        bool readI64 (int64_t& out) noexcept
        {
            uint64_t u = 0;
            if (! readU64 (u))
                return false;
            out = static_cast<int64_t> (u);
            return true;
        }

        bool readF32 (float& out) noexcept
        {
            uint32_t u = 0;
            if (! readU32 (u))
                return false;
            std::memcpy (&out, &u, sizeof (float));
            return true;
        }

        bool readSpan (size_t n, std::span<const uint8_t>& out) noexcept
        {
            if (n > remaining())
                return false;
            out = data.subspan (pos, n);
            pos += n;
            return true;
        }

    private:
        std::span<const uint8_t> data;
        size_t pos = 0;
    };

    double safeClamp (double v, double lo, double hi, double fallback) noexcept
    {
        if (! std::isfinite (v))
            return fallback;
        return std::clamp (v, lo, hi);
    }

    float safeClampFloat (float v, float lo, float hi, float fallback) noexcept
    {
        if (! std::isfinite (v))
            return fallback;
        return std::clamp (v, lo, hi);
    }

    int safeClampInt (int v, int lo, int hi) noexcept
    {
        return std::clamp (v, lo, hi);
    }

    int fnv1a32 (const uint8_t* bytes, size_t count) noexcept
    {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < count; ++i)
        {
            h ^= bytes[i];
            h *= 16777619u;
        }
        return static_cast<int> (h);
    }

    torq::String bytesToUpperHex (std::span<const uint8_t> bytes)
    {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve (bytes.size() * 2);
        for (uint8_t b : bytes)
        {
            out.push_back (kHex[(b >> 4) & 0x0Fu]);
            out.push_back (kHex[b & 0x0Fu]);
        }
        return torq::String (out);
    }

    bool parseHexFuid16 (const torq::String& hexStr, std::array<uint8_t, 16>& out)
    {
        const auto s = hexStr.trim().toStdString();
        std::string clean;
        clean.reserve (32);
        for (char c : s)
        {
            if (std::isxdigit (static_cast<unsigned char> (c)))
                clean.push_back (c);
            else if (c == '-' || c == '{' || c == '}' || c == ' ')
                continue;
            else
                return false;
        }

        if (clean.size() != 32)
            return false;

        auto nibble = [] (char c) noexcept -> uint8_t
        {
            if (c >= '0' && c <= '9') return static_cast<uint8_t> (c - '0');
            if (c >= 'a' && c <= 'f') return static_cast<uint8_t> (10 + (c - 'a'));
            return static_cast<uint8_t> (10 + (c - 'A'));
        };

        for (size_t i = 0; i < 16; ++i)
            out[i] = static_cast<uint8_t> ((nibble (clean[i * 2]) << 4) | nibble (clean[i * 2 + 1]));

        return true;
    }

    void appendUtf8 (std::string& dst, uint32_t cp)
    {
        if (cp < 0x20u || cp > 0x10FFFFu)
            return;

        if (cp <= 0x7Fu)
        {
            dst.push_back (static_cast<char> (cp));
        }
        else if (cp <= 0x7FFu)
        {
            dst.push_back (static_cast<char> (0xC0u | (cp >> 6)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
        else if (cp <= 0xFFFFu)
        {
            dst.push_back (static_cast<char> (0xE0u | (cp >> 12)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
        else
        {
            dst.push_back (static_cast<char> (0xF0u | (cp >> 18)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
        }
    }

    bool looksLikeUtf16Le (std::span<const uint8_t> bytes) noexcept
    {
        if (bytes.size() < 4 || (bytes.size() % 2u) != 0)
            return false;

        if (bytes[0] == 0xFFu && bytes[1] == 0xFEu)
            return true;

        const size_t checkPairs = std::min<size_t> (bytes.size() / 2u, 16u);
        size_t asciiUtf16Count = 0;
        size_t nonZeroPairs = 0;
        for (size_t i = 0; i < checkPairs; ++i)
        {
            const uint8_t lo = bytes[i * 2u];
            const uint8_t hi = bytes[i * 2u + 1u];
            if (lo == 0 && hi == 0)
                break;
            ++nonZeroPairs;
            if (hi == 0 && lo >= 0x20u && lo <= 0x7Eu)
                ++asciiUtf16Count;
        }
        return nonZeroPairs >= 2 && asciiUtf16Count == nonZeroPairs;
    }

    torq::String decodeCleanString (std::span<const uint8_t> bytes)
    {
        const size_t capped = std::min (bytes.size(), maxStringBytes);
        bytes = bytes.subspan (0, capped);

        if (bytes.empty())
            return {};

        if (looksLikeUtf16Le (bytes))
        {
            size_t start = 0;
            if (bytes.size() >= 2 && bytes[0] == 0xFFu && bytes[1] == 0xFEu)
                start = 2;

            std::string out;
            out.reserve ((bytes.size() - start) / 2u);
            const size_t units = (bytes.size() - start) / 2u;
            for (size_t i = 0; i < units; ++i)
            {
                const uint16_t u = static_cast<uint16_t> (static_cast<uint16_t> (bytes[start + i * 2u])
                                                          | (static_cast<uint16_t> (bytes[start + i * 2u + 1u]) << 8));
                if (u == 0)
                    break;
                if (u >= 0xD800u && u <= 0xDBFFu && i + 1 < units)
                {
                    const uint16_t low = static_cast<uint16_t> (static_cast<uint16_t> (bytes[start + (i + 1) * 2u])
                                                                | (static_cast<uint16_t> (bytes[start + (i + 1) * 2u + 1u]) << 8));
                    if (low >= 0xDC00u && low <= 0xDFFFu)
                    {
                        const uint32_t cp = 0x10000u + ((static_cast<uint32_t> (u - 0xD800u) << 10)
                                                        | static_cast<uint32_t> (low - 0xDC00u));
                        appendUtf8 (out, cp);
                        ++i;
                        continue;
                    }
                }
                if (u >= 0x20u && (u < 0xD800u || u > 0xDFFFu))
                    appendUtf8 (out, u);
            }
            return torq::String (out).trim();
        }

        std::string out;
        out.reserve (bytes.size());
        for (uint8_t b : bytes)
        {
            if (b == 0)
                break;
            if (b >= 0x20u && b != 0x7Fu)
                out.push_back (static_cast<char> (b));
        }
        return torq::String (out).trim();
    }

    torq::String stemOfPath (const torq::String& path)
    {
        if (path.isEmpty())
            return {};

        auto norm = path.replaceCharacter ('\\', '/');
        while (norm.endsWithChar ('/'))
            norm = norm.dropLastCharacters (1);

        const auto lastSlash = norm.lastIndexOfChar ('/');
        auto file = lastSlash >= 0 ? norm.substring (lastSlash + 1) : norm;
        const auto dot = file.lastIndexOfChar ('.');
        if (dot > 0)
            file = file.substring (0, dot);
        return file.trim();
    }

    torq::String normalizePluginName (const torq::String& name)
    {
        auto lower = name.trim().toLowerCase();

        // Strip common architecture and format suffixes before alnum folding.
        static const char* const kSuffixes[] = {
            ".vst3", ".clap", ".component", ".dll", ".vst", ".so",
            "(x64)", "(x86)", "(64-bit)", "(32-bit)", "(64bit)", "(32bit)",
            "_x64", "_x86", "_64", " x64", " x86",
            " vst3", " vst2", " vst", " clap", " au"
        };

        bool stripped = true;
        while (stripped)
        {
            stripped = false;
            lower = lower.trim();
            for (const char* suf : kSuffixes)
            {
                if (lower.endsWith (suf))
                {
                    lower = lower.dropLastCharacters (static_cast<int> (std::strlen (suf))).trim();
                    stripped = true;
                }
            }
        }

        std::string out;
        const auto s = lower.toStdString();
        out.reserve (s.size());
        for (unsigned char c : s)
        {
            if (std::isalnum (c))
                out.push_back (static_cast<char> (c));
        }
        return torq::String (out);
    }

    bool isFruityWrapperName (const torq::String& pluginDll)
    {
        const auto norm = normalizePluginName (pluginDll);
        return norm == "fruitywrapper" || norm == "wrapper";
    }

    const char* formatDisplayName (WrapperFormat fmt) noexcept
    {
        switch (fmt)
        {
            case WrapperFormat::vst2: return "VST2";
            case WrapperFormat::vst3: return "VST3";
            case WrapperFormat::clap: return "CLAP";
            case WrapperFormat::au:   return "AudioUnit";
            case WrapperFormat::unknown: break;
        }
        return "Unknown";
    }

    const char* torqFormatName (WrapperFormat fmt) noexcept
    {
        switch (fmt)
        {
            case WrapperFormat::vst3: return "VST3";
            case WrapperFormat::clap: return "CLAP";
            case WrapperFormat::au:   return "AudioUnit";
            case WrapperFormat::vst2: return "VST2";
            case WrapperFormat::unknown: break;
        }
        return "";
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

    //==========================================================================
    // Fruity Wrapper TLV decoding helpers

    enum class ChunkHeaderKind { u32TagU64Size, u32TagU64SizeU32Flags, u32TagU32Size };

    bool isKnownWrapperTag (uint32_t tag) noexcept
    {
        switch (tag)
        {
            case 1u:  // Raw state (IComponent / .vstpreset / CLAP / AU plist / VST2 state)
            case 2u:  // MIDI settings
            case 3u:  // Wrapper flags
            case 4u:  // Processing / IO settings
            case 30u: // Format selector
            case 32u: // Legacy plugin name
            case 33u: // Legacy file path
            case 34u: // Legacy vendor
            case 50u: // VST2 4-byte unique ID
            case 51u: // VST3 16-byte FUID
            case 52u: // VST3 IEditController state
            case 53u: // Plugin name
            case 54u: // Plugin file path / DLL
            case 55u: // Plugin vendor
            case 56u: // CLAP string ID
            case 57u: // AU 4CC triplet
                return true;
            default:
                return false;
        }
    }

    bool readChunkHeader (ByteReader& r, ChunkHeaderKind kind, uint32_t& tagOut, uint64_t& sizeOut) noexcept
    {
        tagOut = 0;
        sizeOut = 0;
        switch (kind)
        {
            case ChunkHeaderKind::u32TagU64Size:
                return r.readU32 (tagOut) && r.readU64 (sizeOut);
            case ChunkHeaderKind::u32TagU64SizeU32Flags:
            {
                uint32_t flags = 0;
                return r.readU32 (tagOut) && r.readU64 (sizeOut) && r.readU32 (flags);
            }
            case ChunkHeaderKind::u32TagU32Size:
            {
                uint32_t sz32 = 0;
                if (! r.readU32 (tagOut) || ! r.readU32 (sz32))
                    return false;
                sizeOut = sz32;
                return true;
            }
        }
        return false;
    }

    struct WrapperChunk
    {
        uint32_t tag = 0;
        std::span<const uint8_t> payload;
    };

    bool parseChunksWithFraming (std::span<const uint8_t> bytes,
                                 size_t startOffset,
                                 ChunkHeaderKind kind,
                                 std::vector<WrapperChunk>& outChunks)
    {
        outChunks.clear();
        ByteReader r (bytes);
        if (! r.seek (startOffset))
            return false;

        size_t knownCount = 0;
        while (r.remaining() > 0 && outChunks.size() < maxWrapperChunks)
        {
            // Allow up to 4 trailing zero padding bytes at end of stream once chunks are parsed.
            if (r.remaining() <= 4 && knownCount > 0)
            {
                bool allZero = true;
                for (size_t i = r.position(); i < bytes.size(); ++i)
                    if (bytes[i] != 0)
                        allZero = false;
                if (allZero)
                    return true;
            }

            uint32_t tag = 0;
            uint64_t sz = 0;
            if (! readChunkHeader (r, kind, tag, sz))
                return false;

            if (sz > maxWrapperChunkBytes || sz > r.remaining())
                return false;

            // Reject wildly implausible tags when validating framing.
            if (tag == 0 || tag > 10000u)
                return false;

            std::span<const uint8_t> payload;
            if (! r.readSpan (static_cast<size_t> (sz), payload))
                return false;

            if (isKnownWrapperTag (tag))
                ++knownCount;

            outChunks.push_back ({ tag, payload });
        }

        return r.remaining() == 0 && knownCount > 0;
    }

    bool parseFourCCAscii (std::span<const uint8_t> b, std::string& out)
    {
        if (b.size() != 4)
            return false;
        out.clear();
        out.reserve (4);
        for (uint8_t c : b)
        {
            if (c < 0x20u || c > 0x7Eu)
                return false;
            out.push_back (static_cast<char> (c));
        }
        return true;
    }

    torq::String parseAuTriplet (std::span<const uint8_t> payload)
    {
        if (payload.size() == 12)
        {
            std::string t, s, m;
            if (parseFourCCAscii (payload.subspan (0, 4), t)
                && parseFourCCAscii (payload.subspan (4, 4), s)
                && parseFourCCAscii (payload.subspan (8, 4), m))
            {
                return torq::String (t + "," + s + "," + m);
            }

            // Little-endian uint32 4CC fallback: reverse each 4-byte word.
            auto leToAscii = [] (std::span<const uint8_t> w, std::string& dst) -> bool
            {
                dst.clear();
                for (int i = 3; i >= 0; --i)
                {
                    const uint8_t c = w[static_cast<size_t> (i)];
                    if (c < 0x20u || c > 0x7Eu)
                        return false;
                    dst.push_back (static_cast<char> (c));
                }
                return true;
            };

            if (leToAscii (payload.subspan (0, 4), t)
                && leToAscii (payload.subspan (4, 4), s)
                && leToAscii (payload.subspan (8, 4), m))
            {
                return torq::String (t + "," + s + "," + m);
            }
        }

        auto str = decodeCleanString (payload);
        if (str.contains ("/"))
            str = str.fromLastOccurrenceOf ("/", false, false);

        const auto parts = torq::StringArray::fromTokens (str, ",", "");
        if (parts.size() == 3 && parts[0].length() == 4 && parts[1].length() == 4 && parts[2].length() == 4)
            return parts[0] + "," + parts[1] + "," + parts[2];

        return {};
    }

    WrapperFormat inferFormatFromPath (const torq::String& filePath)
    {
        const auto lower = filePath.trim().toLowerCase();
        if (lower.endsWith (".vst3"))
            return WrapperFormat::vst3;
        if (lower.endsWith (".clap"))
            return WrapperFormat::clap;
        if (lower.endsWith (".component") || lower.endsWith (".au"))
            return WrapperFormat::au;
        if (lower.endsWith (".dll") || lower.endsWith (".vst") || lower.endsWith (".so"))
            return WrapperFormat::vst2;
        return WrapperFormat::unknown;
    }

    WrapperFormat inferFormatFromStateBytes (std::span<const uint8_t> state) noexcept
    {
        if (state.size() >= 48 && std::memcmp (state.data(), "VST3", 4) == 0)
            return WrapperFormat::vst3;
        if (state.size() >= 4 && std::memcmp (state.data(), "CcnK", 4) == 0)
            return WrapperFormat::vst2;
        if (state.size() >= 8 && std::memcmp (state.data(), "bplist00", 8) == 0)
            return WrapperFormat::au;
        if (state.size() >= 16)
        {
            const std::string_view sv (reinterpret_cast<const char*> (state.data()),
                                        std::min<size_t> (state.size(), 256u));
            if (sv.find ("<plist") != std::string_view::npos)
                return WrapperFormat::au;
            if (sv.find ("<VST3PluginState") != std::string_view::npos)
                return WrapperFormat::vst3;
        }
        return WrapperFormat::unknown;
    }

    std::string standardBase64Encode (std::span<const uint8_t> in)
    {
        static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve (((in.size() + 2u) / 3u) * 4u);
        size_t i = 0;
        while (i < in.size())
        {
            const uint32_t a = in[i++];
            const bool hasB = (i < in.size());
            const uint32_t b = hasB ? in[i++] : 0u;
            const bool hasC = (i < in.size());
            const uint32_t c = hasC ? in[i++] : 0u;
            const uint32_t v = (a << 16) | (b << 8) | c;
            out.push_back (kTbl[(v >> 18) & 63u]);
            out.push_back (kTbl[(v >> 12) & 63u]);
            out.push_back (hasB ? kTbl[(v >> 6) & 63u] : '=');
            out.push_back (hasC ? kTbl[v & 63u] : '=');
        }
        return out;
    }

    std::vector<uint8_t> buildCombinedVst3StateXml (std::span<const uint8_t> compBytes,
                                                    std::span<const uint8_t> ctrlBytes)
    {
        std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<VST3PluginState><IComponent>";
        xml += standardBase64Encode (compBytes);
        xml += "</IComponent><IEditController>";
        xml += standardBase64Encode (ctrlBytes);
        xml += "</IEditController></VST3PluginState>";
        return std::vector<uint8_t> (xml.begin(), xml.end());
    }

    //==========================================================================
    // Built-in description lookup and <SLOT> XML builders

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

    //==========================================================================
    // KnownPluginList matching for Fruity Wrapper

    bool matchesExactFormatId (const torq::PluginDescription& desc, const WrapperInfo& info)
    {
        if (desc.pluginFormatName != torqFormatName (info.format))
            return false;

        if (info.uniqueId.isEmpty())
            return false;

        switch (info.format)
        {
            case WrapperFormat::vst3:
            {
                std::array<uint8_t, 16> fuid {};
                if (parseHexFuid16 (info.uniqueId, fuid))
                {
                    const int hashed = fnv1a32 (fuid.data(), fuid.size());
                    if (desc.uniqueId == hashed || desc.deprecatedUid == hashed)
                        return true;
                }
                if (desc.fileOrIdentifier.containsIgnoreCase (info.uniqueId))
                    return true;
                if (desc.uniqueId != 0 && torq::String::toHexString (desc.uniqueId).equalsIgnoreCase (info.uniqueId))
                    return true;
                return false;
            }
            case WrapperFormat::clap:
            {
                const int sep = desc.fileOrIdentifier.lastIndexOfChar ('|');
                const auto clapId = sep >= 0 ? desc.fileOrIdentifier.substring (sep + 1) : desc.fileOrIdentifier;
                if (clapId.equalsIgnoreCase (info.uniqueId) || desc.fileOrIdentifier.equalsIgnoreCase (info.uniqueId))
                    return true;
                const int hashed = static_cast<int> (info.uniqueId.hashCode());
                if (desc.uniqueId != 0 && (desc.uniqueId == hashed || desc.deprecatedUid == hashed))
                    return true;
                return false;
            }
            case WrapperFormat::au:
            {
                const auto triplet = desc.fileOrIdentifier.contains ("/")
                                       ? desc.fileOrIdentifier.fromLastOccurrenceOf ("/", false, false)
                                       : desc.fileOrIdentifier;
                return triplet.equalsIgnoreCase (info.uniqueId)
                    || desc.fileOrIdentifier.equalsIgnoreCase (info.uniqueId);
            }
            case WrapperFormat::vst2:
            {
                if (info.uniqueId.length() == 8 && desc.uniqueId != 0)
                {
                    const uint32_t be = static_cast<uint32_t> (info.uniqueId.getHexValue32());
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
            case WrapperFormat::unknown:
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

    std::optional<torq::PluginDescription> findBestInstalledMatch (const torq::KnownPluginList& knownPlugins,
                                                                   const WrapperInfo& info,
                                                                   const torq::String& fallbackDisplayName,
                                                                   bool& exactFormatMatchOut)
    {
        exactFormatMatchOut = false;
        const auto types = knownPlugins.getTypes();
        const torq::String wantedFmt = torqFormatName (info.format);

        // Pass 1: exact format + uniqueId / fileOrIdentifier
        if (wantedFmt.isNotEmpty() && info.uniqueId.isNotEmpty())
        {
            for (const auto& d : types)
            {
                if (d.pluginFormatName == BuiltInEffects::formatName)
                    continue;
                if (matchesExactFormatId (d, info))
                {
                    exactFormatMatchOut = true;
                    return d;
                }
            }
        }

        const auto nameSource = info.pluginName.isNotEmpty() ? info.pluginName : fallbackDisplayName;
        const auto targetNorm = normalizePluginName (nameSource);
        const auto vendorNorm = normalizePluginName (info.vendor);
        const auto stemNorm   = normalizePluginName (stemOfPath (info.filePath));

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

        // Pass 3: cross-format (VST3 > CLAP > AudioUnit) + normalized name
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

    MappedPlugin mapFruityWrapperSlot (const WrapperInfo& info,
                                       const torq::String& displayName,
                                       bool bypassed,
                                       torq::uint32 slotId,
                                       const torq::KnownPluginList* knownPlugins)
    {
        MappedPlugin out;
        out.displayName = info.pluginName.isNotEmpty()
                            ? info.pluginName
                            : (displayName.isNotEmpty() ? displayName : stemOfPath (info.filePath));
        if (out.displayName.isEmpty())
            out.displayName = "Fruity Wrapper";

        if (knownPlugins == nullptr)
        {
            out.mapped = false;
            if (info.format == WrapperFormat::vst2)
                out.isVst2Skipped = true;
            out.note = "Third-party " + torq::String (formatDisplayName (info.format))
                     + " plug-in '" + out.displayName + "' skipped (no scanned plug-in list available)";
            return out;
        }

        bool sameFormat = false;
        const auto match = findBestInstalledMatch (*knownPlugins, info, out.displayName, sameFormat);
        if (! match.has_value())
        {
            out.mapped = false;
            if (info.format == WrapperFormat::vst2)
                out.isVst2Skipped = true;
            if (info.format == WrapperFormat::unknown)
                out.note = "Fruity Wrapper plug-in '" + out.displayName + "' could not be matched to an installed VST3/CLAP/AU/VST2 plug-in";
            else
                out.note = "Third-party " + torq::String (formatDisplayName (info.format))
                         + " plug-in '" + out.displayName + "' is not installed";
            return out;
        }

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = match->name;
        out.takesSidechain = (! match->isInstrument)
                          && (match->numInputChannels > 2
                              || match->category.containsIgnoreCase ("Dynamics")
                              || match->category.containsIgnoreCase ("Compressor"));

        const bool transferState = sameFormat && ! info.rawState.empty();
        std::span<const uint8_t> stateToWrite = transferState
                                                  ? std::span<const uint8_t> (info.rawState)
                                                  : std::span<const uint8_t> {};
        out.pluginXml = buildSlotXmlWithRawState (*match, bypassed, slotId, stateToWrite);

        if (sameFormat)
        {
            out.note = "Matched " + match->pluginFormatName + " plug-in '" + match->name
                     + (transferState ? "' with saved state" : "' (default state)");
        }
        else
        {
            out.note = "Cross-format match: FL " + torq::String (formatDisplayName (info.format))
                     + " '" + (info.pluginName.isNotEmpty() ? info.pluginName : displayName)
                     + "' matched to installed " + match->pluginFormatName + " '" + match->name
                     + "' (preset state not transferred across formats)";
        }

        return out;
    }

    //==========================================================================
    // FL Stock Effect state decoders & Torqwave Built-In builders

    struct EqBandData
    {
        bool on = true;
        Equalizer::BandType type = Equalizer::BandType::peak;
        double frequency = 1000.0;
        double gainDb = 0.0;
        double q = 1.0;
    };

    bool decodePeq2State (std::span<const uint8_t> stateBytes, std::vector<EqBandData>& activeBandsOut)
    {
        activeBandsOut.clear();
        // Standard FL Parametric EQ 2 layout: int32 version + 7x gain(centi-dB) + 7x freq(0..65536)
        // + 7x width(0..65536) + 7x type(0..7) = 116 bytes minimum.
        if (stateBytes.size() < 116u)
            return false;

        ByteReader r (stateBytes);
        int32_t version = 0;
        if (! r.readI32 (version) || version < 0 || version > 32)
            return false;

        std::array<int32_t, 7> gains {}, freqs {}, widths {}, types {};
        for (auto& g : gains)  if (! r.readI32 (g) || g < -2400 || g > 2400) return false;
        for (auto& f : freqs)  if (! r.readI32 (f) || f < 0     || f > 65536) return false;
        for (auto& w : widths) if (! r.readI32 (w) || w < 0     || w > 65536) return false;
        for (auto& t : types)  if (! r.readI32 (t) || t < 0     || t > 7) return false;

        for (size_t i = 0; i < 7; ++i)
        {
            const int32_t flType = types[i];
            if (flType == 0)
                continue; // Band disabled

            const double freqNorm = safeClamp (static_cast<double> (freqs[i]) / 65536.0, 0.0, 1.0, 0.5);
            const double freqHz = safeClamp (20.0 * std::pow (1000.0, freqNorm), 20.0, 20000.0, 1000.0);
            const double gainDb = safeClamp (static_cast<double> (gains[i]) / 100.0, -24.0, 24.0, 0.0);
            const double widthNorm = safeClamp (static_cast<double> (widths[i]) / 65536.0, 0.0, 1.0, 0.5);
            const double qVal = safeClamp (0.7071067811865476 * std::pow (2.0, (0.5 - widthNorm) * 4.0), 0.1, 20.0, 1.0);

            EqBandData b;
            b.on = true;
            b.frequency = freqHz;
            b.gainDb = gainDb;
            b.q = qVal;

            bool isPass = false;
            switch (flType)
            {
                case 1: b.type = Equalizer::BandType::lowPass;   b.gainDb = 0.0; isPass = true; break;
                case 2: b.type = Equalizer::BandType::peak;      b.q = safeClamp (qVal * 2.0, 0.5, 20.0, 2.0); break; // BandPass approx
                case 3: b.type = Equalizer::BandType::highPass;  b.gainDb = 0.0; isPass = true; break;
                case 4: b.type = Equalizer::BandType::peak;      b.gainDb = -18.0; b.q = safeClamp (qVal * 4.0, 2.0, 20.0, 8.0); break; // Notch approx
                case 5: b.type = Equalizer::BandType::lowShelf;  b.q = defaultShelfQ; break;
                case 6: b.type = Equalizer::BandType::peak;      break;
                case 7: b.type = Equalizer::BandType::highShelf; b.q = defaultShelfQ; break;
                default: continue;
            }

            if (isPass || std::abs (b.gainDb) > 0.05)
                activeBandsOut.push_back (b);
        }

        return true;
    }

    MappedPlugin buildParametricEqSlot (const std::array<EqBandData, 5>& bands,
                                        bool bypassed,
                                        torq::uint32 slotId,
                                        const torq::String& label,
                                        const torq::String& note)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::parametricEqId);
        if (! desc.has_value())
        {
            out.note = "Torqwave Parametric EQ built-in description not available";
            return out;
        }

        torq::XmlElement state ("TORQWAVE_PARAMETRIC_EQ");
        state.setAttribute ("version", 1);
        for (int i = 0; i < 5; ++i)
        {
            const auto n = torq::String (i + 1);
            const auto& b = bands[static_cast<size_t> (i)];
            state.setAttribute ("band" + n + "On", b.on ? 1 : 0);
            state.setAttribute ("band" + n + "Type", safeClampInt (static_cast<int> (b.type), 0, 4));
            state.setAttribute ("band" + n + "Channel", 0);
            state.setAttribute ("band" + n + "Frequency", safeClamp (b.frequency, 20.0, 20000.0, 1000.0));
            state.setAttribute ("band" + n + "Gain", safeClamp (b.gainDb, -24.0, 24.0, 0.0));
            state.setAttribute ("band" + n + "Q", safeClamp (b.q, 0.1, 20.0, 1.0));
        }
        state.setAttribute ("linearPhase", 0);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = label.isNotEmpty() ? label : desc->name;
        out.note = note;
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    std::vector<MappedPlugin> mapParametricEq (const torq::String& displayName,
                                               std::span<const uint8_t> stateBytes,
                                               bool bypassed,
                                               torq::uint32& nextSlotId)
    {
        static const std::array<EqBandData, 5> kDefaultBands {{
            { true, Equalizer::BandType::lowShelf,  100.0,  0.0, defaultShelfQ },
            { true, Equalizer::BandType::peak,      400.0,  0.0, 1.0 },
            { true, Equalizer::BandType::peak,      1000.0, 0.0, 1.0 },
            { true, Equalizer::BandType::peak,      3000.0, 0.0, 1.0 },
            { true, Equalizer::BandType::highShelf, 8000.0, 0.0, defaultShelfQ },
        }};

        std::vector<EqBandData> active;
        const bool decoded = decodePeq2State (stateBytes, active);

        std::vector<MappedPlugin> result;
        if (! decoded || active.empty())
        {
            const auto id = nextSlotId++;
            const torq::String note = decoded
                                        ? "Fruity Parametric EQ 2 mapped to Parametric EQ (flat bands)"
                                        : "Fruity Parametric EQ 2 mapped to Parametric EQ (neutral defaults)";
            result.push_back (buildParametricEqSlot (kDefaultBands, bypassed, id, displayName, note));
            return result;
        }

        if (active.size() <= 5)
        {
            std::array<EqBandData, 5> bands = kDefaultBands;
            for (size_t i = 0; i < 5; ++i)
            {
                if (i < active.size())
                    bands[i] = active[i];
                else
                    bands[i].on = false;
            }
            const auto id = nextSlotId++;
            result.push_back (buildParametricEqSlot (bands, bypassed, id, displayName,
                                                     "Fruity Parametric EQ 2 mapped to Parametric EQ ("
                                                         + torq::String (static_cast<int> (active.size())) + " active bands)"));
            return result;
        }

        // 6 or 7 active bands: split cleanly across 2 chained Parametric EQ instances.
        std::array<EqBandData, 5> firstBands = kDefaultBands;
        for (size_t i = 0; i < 5; ++i)
            firstBands[i] = active[i];

        std::array<EqBandData, 5> secondBands = kDefaultBands;
        for (size_t i = 0; i < 5; ++i)
        {
            if (5 + i < active.size())
                secondBands[i] = active[5 + i];
            else
                secondBands[i].on = false;
        }

        const auto id1 = nextSlotId++;
        const auto id2 = nextSlotId++;
        const torq::String baseLabel = displayName.isNotEmpty() ? displayName : torq::String ("Parametric EQ");
        const auto totalStr = torq::String (static_cast<int> (active.size()));
        result.push_back (buildParametricEqSlot (firstBands, bypassed, id1, baseLabel + " (1/2)",
                                                 "Fruity Parametric EQ 2 split across 2 Parametric EQ slots (bands 1-5 of " + totalStr + ")"));
        result.push_back (buildParametricEqSlot (secondBands, bypassed, id2, baseLabel + " (2/2)",
                                                 "Fruity Parametric EQ 2 split across 2 Parametric EQ slots (bands 6-" + totalStr + " of " + totalStr + ")"));
        return result;
    }

    MappedPlugin mapReverb (const torq::String& flName,
                            const torq::String& displayName,
                            std::span<const uint8_t> stateBytes,
                            bool bypassed,
                            torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::reverbId);
        if (! desc.has_value())
            return out;

        double preDelayMs = 20.0;
        double decaySec   = 2.0;
        double sizePct    = 100.0;
        double dampPct    = 30.0;
        double widthPct   = 100.0;
        double mixPct     = 30.0;
        bool parsedParams = false;

        // Fruity Reeverb 2 int32 block (14+ int32 fields = 56+ bytes):
        // [0] version, [1] lowCut, [2] highCut, [3] preDelay(ms), [4] roomSize(0..100),
        // [5] diffusion, [6] decay(deci-sec 1..200), [7] highDamp(Hz or 0..100),
        // [8] bassMult, [9] crossOver, [10] dry(0..128), [11] earlyRefl(0..128),
        // [12] wet(0..128), [13] stereoSep(-100..100)
        if (stateBytes.size() >= 56u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 14> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[3] >= 0 && f[3] <= 1000
                && f[4] >= 0 && f[4] <= 100
                && f[6] >= 1 && f[6] <= 200
                && f[10] >= 0 && f[10] <= 256
                && f[12] >= 0 && f[12] <= 256
                && f[13] >= -128 && f[13] <= 128)
            {
                preDelayMs = safeClamp (static_cast<double> (f[3]), 0.0, 200.0, 20.0);
                sizePct    = safeClamp (50.0 + static_cast<double> (f[4]), 50.0, 150.0, 100.0);
                decaySec   = safeClamp (static_cast<double> (f[6]) * 0.1, 0.1, 20.0, 2.0);
                if (f[7] >= 0 && f[7] <= 100)
                    dampPct = safeClamp (static_cast<double> (f[7]), 0.0, 100.0, 30.0);
                else if (f[7] > 100 && f[7] <= 20000)
                    dampPct = safeClamp (100.0 * (1.0 - (std::log10 (static_cast<double> (f[7])) - 2.0) / 2.30103), 0.0, 100.0, 30.0);

                const double dry = static_cast<double> (f[10]);
                const double wet = static_cast<double> (f[12]);
                if (dry + wet > 0.0)
                    mixPct = safeClamp (100.0 * wet / (dry + wet), 0.0, 100.0, 30.0);

                widthPct = safeClamp (50.0 + static_cast<double> (f[13]) * 0.5, 0.0, 100.0, 100.0);
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_REVERB");
        state.setAttribute ("version", 1);
        state.setAttribute ("preDelay", preDelayMs);
        state.setAttribute ("decay", decaySec);
        state.setAttribute ("size", sizePct);
        state.setAttribute ("damping", dampPct);
        state.setAttribute ("width", widthPct);
        state.setAttribute ("mix", mixPct);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = flName + (parsedParams ? " mapped to Reverb (parameters translated)"
                                          : " mapped to Reverb (default parameters)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    std::vector<torq::String> extractEmbeddedAudioPaths (std::span<const uint8_t> stateBytes, size_t maxPaths)
    {
        std::vector<torq::String> found;
        if (maxPaths == 0 || stateBytes.size() < 5u)
            return found;

        static const char* const kExts[] = { ".wav", ".aiff", ".aif", ".flac", ".ogg", ".mp3", ".wv" };
        const size_t scanLimit = std::min<size_t> (stateBytes.size(), 65536u);

        auto hasAudioExt = [&] (const std::string& s) -> bool
        {
            std::string lower = s;
            std::transform (lower.begin(), lower.end(), lower.begin(),
                            [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
            for (const char* ext : kExts)
            {
                const size_t elen = std::strlen (ext);
                if (lower.size() > elen && lower.compare (lower.size() - elen, elen, ext) == 0)
                    return true;
            }
            return false;
        };

        auto addIfUnique = [&] (const torq::String& candidate)
        {
            const auto trimmed = candidate.trim();
            if (trimmed.isEmpty() || stemOfPath (trimmed).isEmpty())
                return;
            for (const auto& existing : found)
                if (existing == trimmed)
                    return;
            found.push_back (trimmed);
        };

        // Pass 1: scan printable ASCII runs
        size_t i = 0;
        while (i < scanLimit && found.size() < maxPaths)
        {
            if (stateBytes[i] >= 0x20u && stateBytes[i] <= 0x7Eu)
            {
                const size_t start = i;
                while (i < scanLimit && (i - start) < maxIrPathChars
                       && stateBytes[i] >= 0x20u && stateBytes[i] <= 0x7Eu)
                {
                    ++i;
                }
                if (i - start >= 5)
                {
                    std::string run (reinterpret_cast<const char*> (stateBytes.data() + start), i - start);
                    if (hasAudioExt (run))
                        addIfUnique (torq::String (run));
                }
            }
            else
            {
                ++i;
            }
        }

        // Pass 2: scan UTF-16LE ASCII runs
        for (size_t offset = 0; offset < 2 && scanLimit >= 12 && found.size() < maxPaths; ++offset)
        {
            size_t p = offset;
            while (p + 1 < scanLimit && found.size() < maxPaths)
            {
                if (stateBytes[p] >= 0x20u && stateBytes[p] <= 0x7Eu && stateBytes[p + 1] == 0)
                {
                    std::string run;
                    run.reserve (64);
                    while (p + 1 < scanLimit && run.size() < maxIrPathChars
                           && stateBytes[p] >= 0x20u && stateBytes[p] <= 0x7Eu && stateBytes[p + 1] == 0)
                    {
                        run.push_back (static_cast<char> (stateBytes[p]));
                        p += 2;
                    }
                    if (run.size() >= 5 && hasAudioExt (run))
                        addIfUnique (torq::String (run));
                }
                else
                {
                    p += 2;
                }
            }
        }

        return found;
    }

    torq::String extractEmbeddedIrPath (std::span<const uint8_t> stateBytes)
    {
        const auto paths = extractEmbeddedAudioPaths (stateBytes, 1u);
        return paths.empty() ? torq::String() : paths.front();
    }

    MappedPlugin mapConvolver (const torq::String& displayName,
                               std::span<const uint8_t> stateBytes,
                               bool bypassed,
                               torq::uint32 slotId,
                               const std::function<torq::File (const torq::String&)>& resolveSample)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::convolutionId);
        if (! desc.has_value())
            return out;

        double mixPct = 30.0;
        // Optional simple header: version(i32), dry(0..100 or 0..128), wet(0..100 or 0..128)
        if (stateBytes.size() >= 12u)
        {
            ByteReader r (stateBytes);
            int32_t ver = 0, dry = 0, wet = 0;
            if (r.readI32 (ver) && r.readI32 (dry) && r.readI32 (wet)
                && ver >= 0 && ver <= 32
                && dry >= 0 && dry <= 256 && wet >= 0 && wet <= 256 && (dry + wet) > 0)
            {
                mixPct = safeClamp (100.0 * static_cast<double> (wet) / static_cast<double> (dry + wet), 0.0, 100.0, 30.0);
            }
        }

        torq::XmlElement state ("TORQWAVE_CONVOLUTION_REVERB");
        state.setAttribute ("version", 1);
        state.setAttribute ("mix", mixPct);

        torq::String note = "Fruity Convolver mapped to Convolution Reverb";
        const auto irPath = extractEmbeddedIrPath (stateBytes);
        if (irPath.isNotEmpty())
        {
            torq::File resolved;
            if (resolveSample != nullptr)
                resolved = resolveSample (irPath);

            if (resolved.existsAsFile())
            {
                torq::AudioFormatManager formats;
                AudioFileIO::registerFormats (formats);
                torq::String readErr;
                const auto impulse = Convolver::read (resolved, formats, readErr);
                if (readErr.isEmpty() && Convolver::problemWith (impulse).isEmpty())
                {
                    auto* impXml = state.createNewChildElement ("IMPULSE");
                    impXml->setAttribute ("name", impulse.name);
                    impXml->setAttribute ("rate", impulse.sampleRate);
                    impXml->setAttribute ("frames", impulse.samples.getNumSamples());

                    for (int ch = 0; ch < impulse.samples.getNumChannels(); ++ch)
                    {
                        const torq::MemoryBlock chBlock (impulse.samples.getReadPointer (ch),
                                                         static_cast<size_t> (impulse.samples.getNumSamples()) * sizeof (float));
                        impXml->createNewChildElement ("CHANNEL")->addTextElement (chBlock.toBase64Encoding());
                    }
                    note = "Fruity Convolver mapped to Convolution Reverb with IR '" + resolved.getFileName() + "'";
                }
                else
                {
                    note = "Fruity Convolver mapped to Convolution Reverb (IR '" + resolved.getFileName()
                         + "' could not be loaded: " + readErr + ")";
                }
            }
            else
            {
                note = "Fruity Convolver mapped to Convolution Reverb (IR '" + irPath + "' not found; load manually)";
            }
        }
        else
        {
            note = "Fruity Convolver mapped to Convolution Reverb (no IR path found in state; load IR manually)";
        }

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = note;
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    int nearestDelayDivisionIndex (double beats) noexcept
    {
        static constexpr double kDivBeats[14] = {
            8.0, 4.0, 2.0, 4.0 / 3.0, 1.5, 1.0, 2.0 / 3.0,
            0.75, 0.5, 1.0 / 3.0, 0.375, 0.25, 1.0 / 6.0, 0.125
        };
        int bestIdx = 7;
        double bestErr = std::numeric_limits<double>::max();
        for (int i = 0; i < 14; ++i)
        {
            const double err = std::abs (kDivBeats[i] - beats);
            if (err < bestErr)
            {
                bestErr = err;
                bestIdx = i;
            }
        }
        return bestIdx;
    }

    MappedPlugin mapDelay (const torq::String& flName,
                           const torq::String& displayName,
                           std::span<const uint8_t> stateBytes,
                           bool bypassed,
                           torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::delayId);
        if (! desc.has_value())
            return out;

        int mode      = 0;     // 0=Stereo, 1=Ping-Pong, 2=Tape
        bool sync     = true;
        int division  = 7;     // 1/8 D
        double timeMs = 375.0;
        double offset = 0.0;
        double fbPct  = 40.0;
        double lowCut = 120.0;
        double hiCut  = 7500.0;
        double wow    = 0.0;
        double drive  = 0.0;
        double duck   = 0.0;
        double width  = 100.0;
        double mixPct = 30.0;
        bool parsedParams = false;

        // Fruity Delay 2 / Delay 3 compact int32 parameter block:
        // [0] version (0..32), [1] dry (0..128), [2] wet/inVol (0..128),
        // [3] feedbackMode (0=Normal, 1=Invert, 2=PingPong), [4] feedbackVol (0..128),
        // [5] feedbackCut (0..128), [6] timeSteps (1..128 in 16th-note steps * 4 or 1..64 steps),
        // [7] stereoOffset (-128..128)
        if (stateBytes.size() >= 32u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 8> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[1] >= 0 && f[1] <= 256
                && f[2] >= 0 && f[2] <= 256
                && f[3] >= 0 && f[3] <= 3
                && f[4] >= 0 && f[4] <= 128
                && f[5] >= 0 && f[5] <= 128
                && f[6] >= 1 && f[6] <= 256
                && f[7] >= -128 && f[7] <= 128)
            {
                mode = (f[3] == 2) ? 1 : 0;
                fbPct = safeClamp (static_cast<double> (f[4]) * (95.0 / 128.0), 0.0, 95.0, 40.0);
                const double cutNorm = safeClamp (static_cast<double> (f[5]) / 128.0, 0.0, 1.0, 0.75);
                hiCut = safeClamp (500.0 * std::pow (40.0, cutNorm), 500.0, 20000.0, 7500.0);

                // FL Delay time in steps (4 steps = 1 beat = quarter note)
                const double beats = static_cast<double> (f[6]) * 0.25;
                sync = true;
                division = nearestDelayDivisionIndex (beats);
                timeMs = safeClamp (beats * 500.0, 1.0, 2000.0, 375.0);
                offset = safeClamp (static_cast<double> (f[7]) * (50.0 / 128.0), -50.0, 50.0, 0.0);

                const double dry = static_cast<double> (f[1]);
                const double wet = static_cast<double> (f[2]);
                if (dry + wet > 0.0)
                    mixPct = safeClamp (100.0 * wet / (dry + wet), 0.0, 100.0, 30.0);

                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_DELAY");
        state.setAttribute ("version", 1);
        state.setAttribute ("mode", safeClampInt (mode, 0, 2));
        state.setAttribute ("sync", sync ? 1 : 0);
        state.setAttribute ("division", safeClampInt (division, 0, 13));
        state.setAttribute ("timeMs", timeMs);
        state.setAttribute ("offset", offset);
        state.setAttribute ("feedback", fbPct);
        state.setAttribute ("lowCut", lowCut);
        state.setAttribute ("highCut", hiCut);
        state.setAttribute ("wow", wow);
        state.setAttribute ("drive", drive);
        state.setAttribute ("ducking", duck);
        state.setAttribute ("width", width);
        state.setAttribute ("mix", mixPct);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = flName + (parsedParams ? " mapped to Delay (parameters translated)"
                                          : " mapped to Delay (default parameters)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapCompressor (const torq::String& displayName,
                                std::span<const uint8_t> stateBytes,
                                bool bypassed,
                                torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::compressorId);
        if (! desc.has_value())
            return out;

        double thresholdDb = -20.0;
        double ratio       = 4.0;
        double kneeDb      = 6.0;
        double attackMs    = 10.0;
        double releaseMs   = 100.0;
        double makeupDb    = 0.0;
        bool parsedParams  = false;

        // Fruity Compressor int32 state layout (28+ bytes):
        // [0] version (0..32), [1] threshold (deci-dB -600..0), [2] ratio (deci-ratio 10..300),
        // [3] gain (deci-dB -300..300), [4] attack (deci-ms 0..4000), [5] release (ms 1..4000),
        // [6] type (0=Hard, 1=Medium, 2=Vintage, 3=Soft, 4=Hard/R, 5=Medium/R, 6=Vintage/R, 7=Soft/R)
        if (stateBytes.size() >= 28u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 7> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[1] >= -800 && f[1] <= 0
                && f[2] >= 10 && f[2] <= 1000
                && f[3] >= -480 && f[3] <= 480
                && f[4] >= 0 && f[4] <= 10000
                && f[5] >= 1 && f[5] <= 5000
                && f[6] >= 0 && f[6] <= 15)
            {
                thresholdDb = safeClamp (static_cast<double> (f[1]) * 0.1, -80.0, 0.0, -20.0);
                ratio       = safeClamp (static_cast<double> (f[2]) * 0.1, 1.0, 100.0, 4.0);
                makeupDb    = safeClamp (static_cast<double> (f[3]) * 0.1, -48.0, 48.0, 0.0);
                attackMs    = safeClamp (static_cast<double> (f[4]) * 0.1, 0.01, 1000.0, 10.0);
                releaseMs   = safeClamp (static_cast<double> (f[5]), 1.0, 5000.0, 100.0);

                switch (f[6] % 4)
                {
                    case 0: kneeDb = 0.0;  break; // Hard
                    case 1: kneeDb = 6.0;  break; // Medium
                    case 2: kneeDb = 9.0;  break; // Vintage
                    case 3: kneeDb = 12.0; break; // Soft
                    default: kneeDb = 6.0; break;
                }
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_COMPRESSOR");
        state.setAttribute ("version", 1);
        state.setAttribute ("threshold", thresholdDb);
        state.setAttribute ("ratio", ratio);
        state.setAttribute ("knee", kneeDb);
        state.setAttribute ("attack", attackMs);
        state.setAttribute ("release", releaseMs);
        state.setAttribute ("makeup", makeupDb);
        state.setAttribute ("sidechain", 0);

        out.mapped = true;
        out.slotId = slotId;
        out.takesSidechain = true;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = parsedParams ? "Fruity Compressor mapped to Compressor (parameters translated)"
                                : "Fruity Compressor mapped to Compressor (default parameters)";
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapLimiter (const torq::String& displayName,
                             std::span<const uint8_t> stateBytes,
                             bool bypassed,
                             torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::limiterId);
        if (! desc.has_value())
            return out;

        double gainDb    = 0.0;
        double ceilingDb = -1.0;
        double releaseMs = 50.0;
        bool parsedParams = false;

        // Compact Fruity Limiter parameter block:
        // [0] version (0..32), [1] gain (centi-dB -4800..4800), [2] ceiling (centi-dB -4800..0), [3] release (ms 1..5000)
        if (stateBytes.size() >= 16u)
        {
            ByteReader r (stateBytes);
            int32_t ver = 0, g = 0, c = 0, rel = 0;
            if (r.readI32 (ver) && r.readI32 (g) && r.readI32 (c) && r.readI32 (rel)
                && ver >= 0 && ver <= 32
                && g >= -4800 && g <= 4800
                && c >= -4800 && c <= 0
                && rel >= 1 && rel <= 5000)
            {
                gainDb    = safeClamp (static_cast<double> (g) * 0.01, -48.0, 48.0, 0.0);
                ceilingDb = safeClamp (static_cast<double> (c) * 0.01, -48.0, 0.0, -1.0);
                releaseMs = safeClamp (static_cast<double> (rel), 1.0, 5000.0, 50.0);
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_LIMITER");
        state.setAttribute ("version", 1);
        state.setAttribute ("gain", gainDb);
        state.setAttribute ("ceiling", ceilingDb);
        state.setAttribute ("release", releaseMs);

        out.mapped = true;
        out.slotId = slotId;
        out.takesSidechain = false;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = parsedParams ? "Fruity Limiter mapped to Limiter (parameters translated)"
                                : "Fruity Limiter mapped to Limiter (default parameters)";
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapMultibandCompressor (const torq::String& flName,
                                         const torq::String& displayName,
                                         std::span<const uint8_t> stateBytes,
                                         bool bypassed,
                                         torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::multibandId);
        if (! desc.has_value())
            return out;

        Multiband::Compressor settings;
        bool parsedParams = false;

        // Compact multiband block: version(i32), lowXover(Hz), highXover(Hz), output(centi-dB),
        // followed by 3 bands x (thresh centi-dB, ratio deci-ratio, attack deci-ms, release ms, makeup centi-dB)
        if (stateBytes.size() >= 76u)
        {
            ByteReader r (stateBytes);
            int32_t ver = 0, loX = 0, hiX = 0, outCenti = 0;
            bool ok = r.readI32 (ver) && r.readI32 (loX) && r.readI32 (hiX) && r.readI32 (outCenti)
                   && ver >= 0 && ver <= 32
                   && loX >= 20 && loX <= 8000
                   && hiX >= loX * 2 && hiX <= 20000
                   && outCenti >= -2400 && outCenti <= 2400;

            std::array<Dynamics::Compressor, 3> bands {};
            for (size_t b = 0; ok && b < 3; ++b)
            {
                int32_t th = 0, rat = 0, atk = 0, rel = 0, mk = 0;
                ok = r.readI32 (th) && r.readI32 (rat) && r.readI32 (atk) && r.readI32 (rel) && r.readI32 (mk)
                  && th >= -8000 && th <= 0
                  && rat >= 10 && rat <= 1000
                  && atk >= 1 && atk <= 10000
                  && rel >= 1 && rel <= 5000
                  && mk >= -4800 && mk <= 4800;
                if (ok)
                {
                    bands[b].thresholdDb = safeClamp (th * 0.01, -80.0, 0.0, -20.0);
                    bands[b].ratio       = safeClamp (rat * 0.1, 1.0, 100.0, 4.0);
                    bands[b].attackMs    = safeClamp (atk * 0.1, 0.01, 1000.0, 10.0);
                    bands[b].releaseMs   = safeClamp (static_cast<double> (rel), 1.0, 5000.0, 100.0);
                    bands[b].makeupDb    = safeClamp (mk * 0.01, -48.0, 48.0, 0.0);
                }
            }

            if (ok)
            {
                settings.lowCrossover  = safeClamp (static_cast<double> (loX), 20.0, 8000.0, 200.0);
                settings.highCrossover = safeClamp (static_cast<double> (hiX), settings.lowCrossover * 2.0, 20000.0, 2000.0);
                settings.outputDb      = safeClamp (outCenti * 0.01, -24.0, 24.0, 0.0);
                settings.bands         = bands;
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_MULTIBAND");
        state.setAttribute ("version", 1);
        state.setAttribute ("lowCrossover", settings.lowCrossover);
        state.setAttribute ("highCrossover", settings.highCrossover);
        static constexpr std::array<const char*, 3> kBandNames { "low", "mid", "high" };
        for (size_t b = 0; b < 3; ++b)
        {
            const torq::String prefix (kBandNames[b]);
            state.setAttribute (prefix + "Threshold", settings.bands[b].thresholdDb);
            state.setAttribute (prefix + "Ratio",     settings.bands[b].ratio);
            state.setAttribute (prefix + "Attack",    settings.bands[b].attackMs);
            state.setAttribute (prefix + "Release",   settings.bands[b].releaseMs);
            state.setAttribute (prefix + "Makeup",    settings.bands[b].makeupDb);
        }
        state.setAttribute ("output", settings.outputDb);
        state.setAttribute ("linearPhase", settings.linearPhase ? 1 : 0);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = flName + (parsedParams ? " mapped to Multiband Compressor (parameters translated)"
                                          : " mapped to Multiband Compressor (default parameters)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapSweptModulation (bool isFlanger,
                                     const torq::String& flName,
                                     const torq::String& displayName,
                                     std::span<const uint8_t> stateBytes,
                                     bool bypassed,
                                     torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (isFlanger ? BuiltInEffects::flangerId : BuiltInEffects::chorusId);
        if (! desc.has_value())
            return out;

        Modulation::Delay settings = isFlanger ? Modulation::flangerDefaults() : Modulation::chorusDefaults();
        bool parsedParams = false;

        // Compact modulation block: version(i32), rate(milli-Hz 10..10000), delay(centi-ms 0..5000),
        // depth(centi-ms 0..5000), feedback(percent -95..95), mix(0..100), spread(0..180)
        if (stateBytes.size() >= 28u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 7> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[1] >= 10 && f[1] <= 10000
                && f[2] >= 0 && f[2] <= 5000
                && f[3] >= 0 && f[3] <= 5000
                && f[4] >= -95 && f[4] <= 95
                && f[5] >= 0 && f[5] <= 100
                && f[6] >= 0 && f[6] <= 180)
            {
                settings.rateHz        = safeClamp (f[1] * 0.001, 0.01, 10.0, settings.rateHz);
                settings.delayMs       = safeClamp (f[2] * 0.01, 0.0, 50.0, settings.delayMs);
                settings.depthMs       = safeClamp (f[3] * 0.01, 0.0, 50.0, settings.depthMs);
                settings.feedback      = safeClamp (f[4] * 0.01, -0.95, 0.95, settings.feedback);
                settings.mixPercent    = safeClamp (static_cast<double> (f[5]), 0.0, 100.0, settings.mixPercent);
                settings.spreadDegrees = safeClamp (static_cast<double> (f[6]), 0.0, 180.0, settings.spreadDegrees);
                parsedParams = true;
            }
        }

        torq::XmlElement state (isFlanger ? "TORQWAVE_FLANGER" : "TORQWAVE_CHORUS");
        state.setAttribute ("version", 1);
        state.setAttribute ("rate", settings.rateHz);
        state.setAttribute ("delay", settings.delayMs);
        state.setAttribute ("depth", settings.depthMs);
        state.setAttribute ("feedback", settings.feedback);
        state.setAttribute ("mix", settings.mixPercent);
        state.setAttribute ("spread", settings.spreadDegrees);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = flName + " mapped to " + desc->name
                 + (parsedParams ? " (parameters translated)" : " (default parameters)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapPhaser (const torq::String& displayName,
                            std::span<const uint8_t> stateBytes,
                            bool bypassed,
                            torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::phaserId);
        if (! desc.has_value())
            return out;

        Modulation::Phaser settings;
        bool parsedParams = false;

        // Compact phaser block: version(i32), rate(milli-Hz), low(Hz), high(Hz), stages(2..12), feedback(-95..95), mix(0..100), spread(0..180)
        if (stateBytes.size() >= 32u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 8> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[1] >= 10 && f[1] <= 10000
                && f[2] >= 20 && f[2] <= 20000
                && f[3] >= f[2] && f[3] <= 20000
                && f[4] >= 2 && f[4] <= 12
                && f[5] >= -95 && f[5] <= 95
                && f[6] >= 0 && f[6] <= 100
                && f[7] >= 0 && f[7] <= 180)
            {
                settings.rateHz        = safeClamp (f[1] * 0.001, 0.01, 10.0, settings.rateHz);
                settings.lowHz         = safeClamp (static_cast<double> (f[2]), 20.0, 20000.0, settings.lowHz);
                settings.highHz        = safeClamp (static_cast<double> (f[3]), settings.lowHz, 20000.0, settings.highHz);
                settings.stages        = safeClampInt ((f[4] / 2) * 2, 2, 12);
                settings.feedback      = safeClamp (f[5] * 0.01, -0.95, 0.95, settings.feedback);
                settings.mixPercent    = safeClamp (static_cast<double> (f[6]), 0.0, 100.0, settings.mixPercent);
                settings.spreadDegrees = safeClamp (static_cast<double> (f[7]), 0.0, 180.0, settings.spreadDegrees);
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_PHASER");
        state.setAttribute ("version", 1);
        state.setAttribute ("rate", settings.rateHz);
        state.setAttribute ("low", settings.lowHz);
        state.setAttribute ("high", settings.highHz);
        state.setAttribute ("stages", safeClampInt (settings.stages / 2 - 1, 0, 5));
        state.setAttribute ("feedback", settings.feedback);
        state.setAttribute ("mix", settings.mixPercent);
        state.setAttribute ("spread", settings.spreadDegrees);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = parsedParams ? "Fruity Phaser mapped to Phaser (parameters translated)"
                                : "Fruity Phaser mapped to Phaser (default parameters)";
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapDistortion (const torq::String& flName,
                                const torq::String& normKey,
                                const torq::String& displayName,
                                std::span<const uint8_t> stateBytes,
                                bool bypassed,
                                torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::distortionId);
        if (! desc.has_value())
            return out;

        // Distortion modes: 0=Tape, 1=Tube, 2=Soft Clip, 3=Hard Clip, 4=Wavefold, 5=Bitcrush
        int mode        = 0;
        double driveDb  = 12.0;
        double bias     = 0.0;
        double preHp    = 20.0;
        double postLp   = 18000.0;
        double outputDb = 0.0;
        double mixPct   = 100.0;
        bool parsedParams = false;

        if (normKey == "fruityfastdist")
        {
            mode = 3; // Hard Clip
            driveDb = 16.0;
        }
        else if (normKey == "fruitybloodoverdrive")
        {
            mode = 1; // Tube
            driveDb = 18.0;
            postLp = 8000.0;
        }
        else if (normKey == "fruitysoftclipper")
        {
            mode = 2; // Soft Clip
            driveDb = 6.0;
        }
        else if (normKey == "fruitywaveshaper")
        {
            mode = 2; // Soft Clip
            driveDb = 10.0;
        }
        else // Distructor
        {
            mode = 0; // Tape
            driveDb = 12.0;
        }

        // Compact distortion state: version(i32), drive(centi-dB 0..3600), postLp(Hz 500..20000),
        // output(centi-dB -2400..1200), mix(0..100), modeHint(0..5)
        if (stateBytes.size() >= 24u)
        {
            ByteReader r (stateBytes);
            std::array<int32_t, 6> f {};
            bool ok = true;
            for (auto& v : f)
                if (! r.readI32 (v)) { ok = false; break; }

            if (ok && f[0] >= 0 && f[0] <= 32
                && f[1] >= 0 && f[1] <= 3600
                && f[2] >= 500 && f[2] <= 20000
                && f[3] >= -2400 && f[3] <= 1200
                && f[4] >= 0 && f[4] <= 100
                && f[5] >= 0 && f[5] <= 5)
            {
                driveDb  = safeClamp (f[1] * 0.01, 0.0, 36.0, driveDb);
                postLp   = safeClamp (static_cast<double> (f[2]), 500.0, 20000.0, postLp);
                outputDb = safeClamp (f[3] * 0.01, -24.0, 12.0, outputDb);
                mixPct   = safeClamp (static_cast<double> (f[4]), 0.0, 100.0, mixPct);
                mode     = safeClampInt (f[5], 0, 5);
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_DISTORTION");
        state.setAttribute ("version", 1);
        state.setAttribute ("mode", safeClampInt (mode, 0, 5));
        state.setAttribute ("driveDb", driveDb);
        state.setAttribute ("bias", bias);
        state.setAttribute ("bits", 8.0);
        state.setAttribute ("downsample", 1.0);
        state.setAttribute ("oversample", 1);
        state.setAttribute ("preHp", preHp);
        state.setAttribute ("postLp", postLp);
        state.setAttribute ("outputDb", outputDb);
        state.setAttribute ("mix", mixPct);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        if (normKey == "distructor")
            out.note = "Distructor approximated by Distortion (multi-module rack simplified)";
        else
            out.note = flName + (parsedParams ? " mapped to Distortion (parameters translated)"
                                              : " mapped to Distortion (character preset)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapGrossBeat (const torq::String& displayName,
                               std::span<const uint8_t> stateBytes,
                               bool bypassed,
                               torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::volumeShaperId);
        if (! desc.has_value())
            return out;

        int shape       = 0;     // 0=Club Pump, 7=Custom
        int division    = 5;     // 1/4 (1=1 bar when 8 custom steps decoded)
        double depthPct = 80.0;
        double mixPct   = 100.0;
        std::array<double, 8> steps { 0.0, 35.0, 80.0, 100.0, 100.0, 95.0, 85.0, 60.0 };

        // Optional compact Gross Beat volume state: version(i32), mix(0..100), 8 step gains (0..100)
        if (stateBytes.size() >= 40u)
        {
            ByteReader r (stateBytes);
            int32_t ver = 0, mix = 0;
            std::array<int32_t, 8> rawSteps {};
            bool ok = r.readI32 (ver) && r.readI32 (mix) && ver >= 0 && ver <= 32 && mix >= 0 && mix <= 100;
            for (auto& s : rawSteps)
                if (! ok || ! r.readI32 (s) || s < 0 || s > 100) { ok = false; break; }

            if (ok)
            {
                shape    = 7; // Custom 8-step curve
                division = 1; // 1 bar
                depthPct = 100.0;
                mixPct   = safeClamp (static_cast<double> (mix), 0.0, 100.0, 100.0);
                for (size_t i = 0; i < 8; ++i)
                    steps[i] = safeClamp (static_cast<double> (rawSteps[i]), 0.0, 100.0, 100.0);
            }
        }

        torq::XmlElement state ("TORQWAVE_VOLUME_SHAPER");
        state.setAttribute ("version", 1);
        state.setAttribute ("shape", safeClampInt (shape, 0, 7));
        state.setAttribute ("sync", 1);
        state.setAttribute ("division", safeClampInt (division, 0, 13));
        state.setAttribute ("rateHz", 2.0);
        state.setAttribute ("depth", depthPct);
        state.setAttribute ("smoothMs", 4.0);
        state.setAttribute ("phaseOffset", 0.0);
        state.setAttribute ("splitHz", 20.0);
        state.setAttribute ("mix", mixPct);
        for (int i = 0; i < 8; ++i)
            state.setAttribute ("step" + torq::String (i + 1), steps[static_cast<size_t> (i)]);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = "Gross Beat mapped to Volume Shaper (volume slot only; time-scratch slot is not mapped)";
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    MappedPlugin mapStereoWidth (const torq::String& flName,
                                 const torq::String& normKey,
                                 const torq::String& displayName,
                                 std::span<const uint8_t> stateBytes,
                                 bool bypassed,
                                 torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::multibandWidthId);
        if (! desc.has_value())
            return out;

        double widthPct = 100.0;
        bool parsedParams = false;

        // Compact stereo width block: version(i32), separation(-100..100 -> 0..200% width)
        if (stateBytes.size() >= 8u && normKey != "fruitybalance")
        {
            ByteReader r (stateBytes);
            int32_t ver = 0, sep = 0;
            if (r.readI32 (ver) && r.readI32 (sep) && ver >= 0 && ver <= 32 && sep >= -100 && sep <= 100)
            {
                widthPct = safeClamp (100.0 + static_cast<double> (sep), 0.0, 200.0, 100.0);
                parsedParams = true;
            }
        }

        torq::XmlElement state ("TORQWAVE_MULTIBAND_WIDTH");
        state.setAttribute ("version", 1);
        state.setAttribute ("lowCrossover", 150.0);
        state.setAttribute ("highCrossover", 2000.0);
        state.setAttribute ("low", widthPct);
        state.setAttribute ("mid", widthPct);
        state.setAttribute ("high", widthPct);
        state.setAttribute ("linearPhase", 0);

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        if (normKey == "fruitybalance")
            out.note = "Fruity Balance mapped to neutral Multiband Stereo Width (level/pan utility; adjust track gain/pan directly)";
        else
            out.note = flName + (parsedParams ? " mapped to Multiband Stereo Width (width translated)"
                                              : " mapped to Multiband Stereo Width (default width)");
        out.pluginXml = buildBuiltInSlotXml (*desc, state, bypassed, slotId);
        return out;
    }

    //==========================================================================
    // Unified stock FX dispatch

    std::vector<MappedPlugin> makeSingle (MappedPlugin&& m)
    {
        std::vector<MappedPlugin> out;
        out.push_back (std::move (m));
        return out;
    }

    std::vector<MappedPlugin> mapStockEffect (const torq::String& pluginDll,
                                              const torq::String& displayName,
                                              std::span<const uint8_t> stateBytes,
                                              bool bypassed,
                                              torq::uint32& nextSlotId,
                                              const std::function<torq::File (const torq::String&)>& resolveSample)
    {
        const auto dllNorm = normalizePluginName (pluginDll);
        const auto dispNorm = normalizePluginName (displayName);
        const auto key = dllNorm.isNotEmpty() ? dllNorm : dispNorm;
        const auto flName = pluginDll.isNotEmpty() ? pluginDll : displayName;

        // 1. Parametric EQ
        if (key == "fruityparametriceq2" || key == "fruityparametriceq")
            return mapParametricEq (displayName, stateBytes, bypassed, nextSlotId);

        // 2. Reverb
        if (key == "fruityreeverb2" || key == "fruityreeverb" || key == "fruityreverb2" || key == "fruityreverb")
            return makeSingle (mapReverb (flName, displayName, stateBytes, bypassed, nextSlotId++));

        // 3. Convolver
        if (key == "fruityconvolver")
            return makeSingle (mapConvolver (displayName, stateBytes, bypassed, nextSlotId++, resolveSample));

        // 4. Delay
        if (key == "fruitydelay2" || key == "fruitydelay3" || key == "fruitydelaybank" || key == "fruitydelay")
            return makeSingle (mapDelay (flName, displayName, stateBytes, bypassed, nextSlotId++));

        // 5. Compressor & Limiter
        if (key == "fruitycompressor")
            return makeSingle (mapCompressor (displayName, stateBytes, bypassed, nextSlotId++));
        if (key == "fruitylimiter")
            return makeSingle (mapLimiter (displayName, stateBytes, bypassed, nextSlotId++));

        // 6. Multiband Compressor / Maximus
        if (key == "fruitymultibandcompressor" || key == "maximus")
            return makeSingle (mapMultibandCompressor (flName, displayName, stateBytes, bypassed, nextSlotId++));

        // 7. Chorus / Flanger / Phaser
        if (key == "fruitychorus")
            return makeSingle (mapSweptModulation (false, flName, displayName, stateBytes, bypassed, nextSlotId++));
        if (key == "fruityflanger" || key == "fruityflangus")
            return makeSingle (mapSweptModulation (true, flName, displayName, stateBytes, bypassed, nextSlotId++));
        if (key == "fruityphaser")
            return makeSingle (mapPhaser (displayName, stateBytes, bypassed, nextSlotId++));

        // 8. Distortion family
        if (key == "fruityfastdist" || key == "fruitybloodoverdrive"
            || key == "fruitywaveshaper" || key == "fruitysoftclipper" || key == "distructor")
        {
            return makeSingle (mapDistortion (flName, key, displayName, stateBytes, bypassed, nextSlotId++));
        }

        // 9. Gross Beat
        if (key == "grossbeat")
            return makeSingle (mapGrossBeat (displayName, stateBytes, bypassed, nextSlotId++));

        // 10. Stereo Shaper / Stereo Enhancer / Balance
        if (key == "fruitystereoshaper" || key == "fruitystereoenhancer" || key == "fruitybalance")
            return makeSingle (mapStereoWidth (flName, key, displayName, stateBytes, bypassed, nextSlotId++));

        // Unmapped stock FX or native generator
        MappedPlugin skipped;
        skipped.mapped = false;
        skipped.displayName = displayName.isNotEmpty() ? displayName : pluginDll;
        if (skipped.displayName.isEmpty())
            skipped.displayName = "Unknown FL Plug-in";
        skipped.note = "FL Studio plug-in '" + skipped.displayName + "' has no direct Torqwave built-in equivalent and was skipped";
        return makeSingle (std::move (skipped));
    }

    //==========================================================================
    // Phase 3.2: Specialized FL generator translators (3xOsc, FPC, Slicex / Slicer)

    MappedPlugin map3xOsc (const torq::String& displayName,
                           std::span<const uint8_t> stateBytes,
                           bool bypassed,
                           torq::uint32 slotId)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::basicSynthId);
        if (! desc.has_value())
            return out;

        const auto decoded = decode3xOsc (stateBytes);
        ThreeXOscParams params = decoded;
        if (! params.valid)
        {
            params.shapes[0] = 0; params.shapes[1] = 0; params.shapes[2] = 0;
            params.coarseSemi[0] = 0; params.coarseSemi[1] = -12; params.coarseSemi[2] = -24;
            params.fineCents[0] = 0; params.fineCents[1] = 0; params.fineCents[2] = 0;
            params.stereoDetune[0] = 0.0f; params.stereoDetune[1] = 0.0f; params.stereoDetune[2] = 0.0f;
            params.mixLevel[0] = 1.0f; params.mixLevel[1] = 0.5f; params.mixLevel[2] = 0.25f;
            params.pan[0] = 0.0f; params.pan[1] = 0.0f; params.pan[2] = 0.0f;
        }

        BuiltInEffects::BasicSynthProcessor synth;
        synth.setPatchName (displayName.isNotEmpty() ? displayName : torq::String ("3xOsc"));

        auto setFloat = [&synth] (const torq::String& id, float value)
        {
            if (auto* p = dynamic_cast<torq::AudioParameterFloat*> (synth.parameter (id)))
                BuiltInEffects::setExactly (*p, safeClampFloat (value, p->range.start, p->range.end, p->get()));
        };
        auto setBool = [&synth] (const torq::String& id, bool value)
        {
            if (auto* p = dynamic_cast<torq::AudioParameterBool*> (synth.parameter (id)))
                p->setValueNotifyingHost (value ? 1.0f : 0.0f);
        };
        auto setChoice = [&synth] (const torq::String& id, int index)
        {
            if (auto* p = dynamic_cast<torq::AudioParameterChoice*> (synth.parameter (id)))
            {
                const int clamped = safeClampInt (index, 0, std::max (0, p->choices.size() - 1));
                p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (clamped)));
            }
        };

        // Bypass WaveSynth's default low-pass filter so 3xOsc oscillators pass full-bandwidth.
        setChoice ("filter1Type", static_cast<int> (WaveSynth::FilterType::off));

        float noiseMixAccum = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            const auto prefix = "osc" + torq::String (i + 1);
            const int shape = safeClampInt (params.shapes[i], 0, 5);
            const float mix = safeClampFloat (params.mixLevel[i], 0.0f, 1.0f, 0.0f);
            const float panPct = safeClampFloat (params.pan[i] * 100.0f, -100.0f, 100.0f, 0.0f);
            const float detuneAbs = safeClampFloat (std::abs (params.stereoDetune[i]), 0.0f, 100.0f, 0.0f);

            if (shape == 5)
            {
                setBool (prefix + "On", false);
                noiseMixAccum += mix;
                continue;
            }

            // WaveTables::Table::analog morphs linearly: 0% Sine, 33.33% Triangle, 66.67% Saw, 100% Square.
            float analogPos = 0.0f;
            switch (shape)
            {
                case 0: analogPos = 0.0f;        break; // Sine
                case 1: analogPos = 33.333332f;  break; // Triangle
                case 2: analogPos = 100.0f;      break; // Square
                case 3: analogPos = 66.666664f;  break; // Saw
                case 4: analogPos = 50.0f;       break; // Rounded Saw (triangle/saw blend)
                default: analogPos = 0.0f;       break;
            }

            setBool (prefix + "On", mix > 0.001f);
            setChoice (prefix + "Table", static_cast<int> (WaveTables::Table::analog));
            setFloat (prefix + "Position", analogPos);
            setFloat (prefix + "Pitch", static_cast<float> (safeClampInt (params.coarseSemi[i], -24, 24)));
            setFloat (prefix + "Fine", static_cast<float> (safeClampInt (params.fineCents[i], -100, 100)));
            setFloat (prefix + "Volume", mix * 100.0f);
            setFloat (prefix + "Pan", panPct);

            if (detuneAbs > 0.5f)
            {
                setFloat (prefix + "Unison", 2.0f);
                setFloat (prefix + "UnisonDetune", detuneAbs);
                setFloat (prefix + "UnisonSpread", 100.0f);
            }
            else
            {
                setFloat (prefix + "Unison", 1.0f);
            }
        }

        if (noiseMixAccum > 0.001f)
        {
            setFloat ("noiseLevel", safeClampFloat (noiseMixAccum * 100.0f, 0.0f, 100.0f, 0.0f));
            setChoice ("noiseType", 0); // White noise
        }
        else
        {
            setFloat ("noiseLevel", 0.0f);
        }

        torq::MemoryBlock rawState;
        synth.getStateInformation (rawState);
        std::span<const uint8_t> stateSpan (static_cast<const uint8_t*> (rawState.getData()), rawState.getSize());

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        out.note = decoded.valid ? "3xOsc mapped to WaveSynth (parameters translated)"
                                 : "3xOsc mapped to WaveSynth (default parameters)";
        out.pluginXml = buildSlotXmlWithRawState (*desc, bypassed, slotId, stateSpan);
        return out;
    }

    MappedPlugin mapFpc (const torq::String& displayName,
                         std::span<const uint8_t> stateBytes,
                         bool bypassed,
                         torq::uint32 slotId,
                         const std::function<torq::File (const torq::String&)>& resolveSample)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::basicDrumsId);
        if (! desc.has_value())
            return out;

        const auto decoded = decodeFpc (stateBytes);
        BuiltInEffects::BasicDrumsProcessor drums;

        int padsMapped = 0;
        int samplesLoaded = 0;
        int samplesMissing = 0;

        if (decoded.valid && ! decoded.pads.empty())
        {
            // Switch GM sound pads to Sample mode so unused synthesized sounds do not double-trigger.
            for (int s = 0; s < DrumMachine::numSounds; ++s)
                drums.setType (static_cast<DrumMachine::Sound> (s), DrumMachine::sampleType);

            std::array<bool, static_cast<size_t> (DrumMachine::numSounds)> usedSoundPad {};
            int nextUserPad = 0;

            for (const auto& pad : decoded.pads)
            {
                const int note = safeClampInt (pad.midiNote, 0, 127);
                int padIdx = -1;

                if (const auto snd = DrumMachine::soundFor (note);
                    snd.has_value()
                    && DrumMachine::padNote (*snd) == note
                    && ! usedSoundPad[static_cast<size_t> (*snd)])
                {
                    padIdx = static_cast<int> (*snd);
                    usedSoundPad[static_cast<size_t> (*snd)] = true;
                }
                else if (nextUserPad < DrumMachine::numUserPads)
                {
                    padIdx = DrumMachine::numSounds + nextUserPad++;
                    drums.setPadNote (padIdx, note);
                }
                else
                {
                    break;
                }

                drums.setSource (padIdx, 0);
                if (auto* decay = drums.parameterOf (padIdx, "decay"))
                    BuiltInEffects::setExactly (*decay, static_cast<float> (DrumMachine::longestDecaySeconds * 1000.0));

                if (pad.name.isNotEmpty())
                    drums.setPadName (padIdx, pad.name);

                float gainDb = safeClampFloat (pad.gainDb, -48.0f, 6.0f, 0.0f);
                float pan = safeClampFloat (pad.pan, -1.0f, 1.0f, 0.0f);
                if (pad.layers.size() == 1u)
                {
                    if (std::abs (gainDb) < 1.0e-5f)
                        gainDb = safeClampFloat (pad.layers[0].gainDb, -48.0f, 6.0f, 0.0f);
                    if (std::abs (pan) < 1.0e-5f)
                        pan = safeClampFloat (pad.layers[0].pan, -1.0f, 1.0f, 0.0f);
                }

                if (auto* lvl = drums.parameterOf (padIdx, "level"))
                    BuiltInEffects::setExactly (*lvl, gainDb);
                if (auto* panParam = drums.parameterOf (padIdx, "pan"))
                    BuiltInEffects::setExactly (*panParam, pan * 100.0f);

                drums.setChoke (padIdx, safeClampInt (pad.cutGroup, 0, DrumMachine::numChokeGroups));
                drums.setOutputBus (padIdx, safeClampInt (pad.mixerOffset, 0, DrumMachine::numAuxBuses));

                std::vector<DrumMachine::Layer> layers;
                const size_t layerLimit = std::min<size_t> (pad.layers.size(), static_cast<size_t> (DrumMachine::maxLayers));
                layers.reserve (layerLimit);

                for (size_t li = 0; li < layerLimit; ++li)
                {
                    const auto& srcLayer = pad.layers[li];
                    torq::File resolved;
                    if (srcLayer.samplePath.isNotEmpty() && resolveSample != nullptr)
                        resolved = resolveSample (srcLayer.samplePath);

                    DrumMachine::Layer dl;
                    dl.lowVelocity = safeClampInt (srcLayer.lowVel, 1, 127);
                    dl.highVelocity = safeClampInt (srcLayer.highVel, dl.lowVelocity, 127);
                    dl.file = resolved;

                    if (resolved.existsAsFile())
                    {
                        torq::String loadErr;
                        dl.sample = Sampler::sharedSample (resolved, loadErr);
                        if (dl.sample != nullptr)
                            ++samplesLoaded;
                        else
                            ++samplesMissing;
                    }
                    else if (srcLayer.samplePath.isNotEmpty())
                    {
                        ++samplesMissing;
                    }

                    if (dl.file != torq::File())
                        layers.push_back (std::move (dl));
                }

                if (! layers.empty())
                    drums.setLayers (padIdx, std::move (layers));

                ++padsMapped;
            }
        }

        torq::MemoryBlock rawState;
        drums.getStateInformation (rawState);
        std::span<const uint8_t> stateSpan (static_cast<const uint8_t*> (rawState.getData()), rawState.getSize());

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        if (padsMapped > 0)
        {
            out.note = "FPC mapped to Basic Drums (" + torq::String (padsMapped) + " pads, "
                     + torq::String (samplesLoaded) + " samples loaded"
                     + (samplesMissing > 0 ? (", " + torq::String (samplesMissing) + " missing") : torq::String()) + ")";
        }
        else
        {
            out.note = "FPC mapped to Basic Drums (default kit)";
        }
        out.pluginXml = buildSlotXmlWithRawState (*desc, bypassed, slotId, stateSpan);
        return out;
    }

    MappedPlugin mapSlicex (const torq::String& flName,
                            const torq::String& displayName,
                            std::span<const uint8_t> stateBytes,
                            bool bypassed,
                            torq::uint32 slotId,
                            const std::function<torq::File (const torq::String&)>& resolveSample)
    {
        MappedPlugin out;
        const auto desc = findBuiltInDescription (BuiltInEffects::samplerId);
        if (! desc.has_value())
            return out;

        const auto decoded = decodeSlicex (stateBytes);
        BuiltInEffects::SamplerProcessor sampler;

        torq::File resolved;
        if (decoded.samplePath.isNotEmpty() && resolveSample != nullptr)
            resolved = resolveSample (decoded.samplePath);

        Sampler::SamplePtr sample;
        if (resolved.existsAsFile())
        {
            torq::String loadErr;
            sample = Sampler::sharedSample (resolved, loadErr);
        }

        std::vector<SliceRegion> slices = decoded.slices;
        bool autoSlicedFromMarkers = false;

        if (slices.empty() && sample != nullptr && ! sample->markers.empty())
        {
            const bool hasRegions = std::any_of (sample->markers.begin(), sample->markers.end(),
                                                 [] (const Marker& m) { return m.isRegion(); });
            Sampler::Slicing autoMode;
            autoMode.on = true;
            autoMode.source = hasRegions ? Sampler::SliceSource::regions : Sampler::SliceSource::markers;
            autoMode.cutEachOther = true;

            const auto autoSlices = Sampler::findSlices (*sample, {}, autoMode);
            slices.reserve (autoSlices.size());
            for (const auto& s : autoSlices)
                slices.push_back ({ s.name, s.start, s.end, -1 });

            autoSlicedFromMarkers = ! slices.empty();
        }

        const int baseKey = safeClampInt (decoded.rootKey, 0, 127);
        std::vector<Sampler::Zone> zones;

        if (! slices.empty())
        {
            const size_t limit = std::min<size_t> (slices.size(), static_cast<size_t> (Sampler::maxZones));
            zones.reserve (limit);
            int nextAutoKey = baseKey;

            for (size_t i = 0; i < limit; ++i)
            {
                const auto& sr = slices[i];
                int key = -1;
                if (sr.midiKey >= 0 && sr.midiKey <= 127)
                {
                    key = sr.midiKey;
                }
                else
                {
                    if (nextAutoKey > 127)
                        break;
                    key = nextAutoKey++;
                }

                torq::int64 startFrame = std::max<torq::int64> (0, sr.startFrame);
                torq::int64 endFrame = sr.endFrame;
                if (sample != nullptr && sample->getNumFrames() > 0)
                {
                    const auto totalFrames = static_cast<torq::int64> (sample->getNumFrames());
                    startFrame = std::clamp<torq::int64> (startFrame, 0, totalFrames - 1);
                    if (endFrame >= 0)
                        endFrame = std::clamp<torq::int64> (endFrame, startFrame + 1, totalFrames);
                }
                else if (endFrame >= 0 && endFrame <= startFrame)
                {
                    endFrame = -1;
                }

                Sampler::Zone z;
                z.sample = sample;
                z.file = resolved;
                z.name = sr.name.isNotEmpty() ? sr.name : ("Slice " + torq::String (static_cast<int> (zones.size() + 1)));
                z.root = key;
                z.lowKey = key;
                z.highKey = key;
                z.lowVelocity = 1;
                z.highVelocity = 127;
                z.start = startFrame;
                z.end = endFrame;
                z.oneShot = true;
                z.choke = 1;
                zones.push_back (std::move (z));
            }
        }
        else if (sample != nullptr || resolved != torq::File())
        {
            Sampler::Zone z;
            z.sample = sample;
            z.file = resolved;
            z.name = displayName.isNotEmpty() ? displayName : resolved.getFileNameWithoutExtension();
            z.root = baseKey;
            z.lowKey = 0;
            z.highKey = 127;
            z.lowVelocity = 1;
            z.highVelocity = 127;
            z.start = 0;
            z.end = -1;
            z.oneShot = true;
            z.choke = 0;
            zones.push_back (std::move (z));
        }

        const int zoneCount = static_cast<int> (zones.size());
        if (! zones.empty())
        {
            Sampler::Slicing sl;
            sl.on = ! slices.empty();
            sl.source = Sampler::SliceSource::regions;
            sl.cutEachOther = true;
            sampler.setSlicing (sl);
            sampler.setZones (std::move (zones));
        }

        torq::MemoryBlock rawState;
        sampler.getStateInformation (rawState);
        std::span<const uint8_t> stateSpan (static_cast<const uint8_t*> (rawState.getData()), rawState.getSize());

        out.mapped = true;
        out.slotId = slotId;
        out.displayName = displayName.isNotEmpty() ? displayName : desc->name;
        if (! slices.empty())
        {
            out.note = flName + " mapped to Torqwave Sampler (" + torq::String (zoneCount) + " slices"
                     + (autoSlicedFromMarkers ? " from sample markers" : "")
                     + (sample == nullptr && decoded.samplePath.isNotEmpty() ? "; sample not found" : "") + ")";
        }
        else if (sample != nullptr)
        {
            out.note = flName + " mapped to Torqwave Sampler (single zone, no slice markers)";
        }
        else
        {
            out.note = flName + " mapped to Torqwave Sampler (empty; load sample manually)";
        }
        out.pluginXml = buildSlotXmlWithRawState (*desc, bypassed, slotId, stateSpan);
        return out;
    }

    std::optional<MappedPlugin> tryMapSpecializedGenerator (const torq::String& pluginDll,
                                                            const torq::String& displayName,
                                                            std::span<const uint8_t> stateBytes,
                                                            bool bypassed,
                                                            torq::uint32 slotId,
                                                            const std::function<torq::File (const torq::String&)>& resolveSample)
    {
        const auto dllNorm = normalizePluginName (pluginDll);
        const auto dispNorm = normalizePluginName (displayName);
        const auto key = dllNorm.isNotEmpty() ? dllNorm : dispNorm;
        const auto flName = pluginDll.isNotEmpty() ? pluginDll : displayName;

        if (key == "3xosc")
            return map3xOsc (displayName, stateBytes, bypassed, slotId);

        if (key == "fpc")
            return mapFpc (displayName, stateBytes, bypassed, slotId, resolveSample);

        if (key == "slicex" || key == "fruityslicer" || key == "slicer")
            return mapSlicex (flName, displayName, stateBytes, bypassed, slotId, resolveSample);

        return std::nullopt;
    }
}

//==============================================================================
ThreeXOscParams decode3xOsc (std::span<const uint8_t> stateBytes)
{
    ThreeXOscParams out;

    // Format A: explicit magic "3XOS" + u32 version(1) + 3x { i32 shape, i32 coarse, i32 fine, f32 detune, f32 mix, f32 pan } (80 bytes)
    if (stateBytes.size() >= 80u && std::memcmp (stateBytes.data(), "3XOS", 4) == 0)
    {
        ByteReader r (stateBytes);
        uint32_t version = 0;
        if (! r.skip (4u) || ! r.readU32 (version) || version != 1u)
            return {};

        ThreeXOscParams parsed;
        for (int i = 0; i < 3; ++i)
        {
            int32_t shape = 0, coarse = 0, fine = 0;
            float detune = 0.0f, mix = 0.0f, pan = 0.0f;
            if (! r.readI32 (shape) || ! r.readI32 (coarse) || ! r.readI32 (fine)
                || ! r.readF32 (detune) || ! r.readF32 (mix) || ! r.readF32 (pan))
            {
                return {};
            }

            if (shape < 0 || shape > 5 || coarse < -24 || coarse > 24 || fine < -100 || fine > 100
                || ! std::isfinite (detune) || ! std::isfinite (mix) || ! std::isfinite (pan))
            {
                return {};
            }

            parsed.shapes[i]       = shape;
            parsed.coarseSemi[i]   = coarse;
            parsed.fineCents[i]    = fine;
            parsed.stereoDetune[i] = safeClampFloat (detune, -100.0f, 100.0f, 0.0f);
            parsed.mixLevel[i]     = safeClampFloat (mix, 0.0f, 1.0f, 0.0f);
            parsed.pan[i]          = safeClampFloat (pan, -1.0f, 1.0f, 0.0f);
        }

        parsed.valid = true;
        return parsed;
    }

    // Format B: compact int32 block: i32 version(0..32) + 3x { i32 shape, i32 coarse, i32 fine, i32 detuneCents, i32 mixPct, i32 panPct } (76 bytes)
    if (stateBytes.size() >= 76u)
    {
        ByteReader r (stateBytes);
        int32_t version = 0;
        if (! r.readI32 (version) || version < 0 || version > 32)
            return {};

        ThreeXOscParams parsed;
        for (int i = 0; i < 3; ++i)
        {
            int32_t shape = 0, coarse = 0, fine = 0, detune = 0, mixPct = 0, panPct = 0;
            if (! r.readI32 (shape) || ! r.readI32 (coarse) || ! r.readI32 (fine)
                || ! r.readI32 (detune) || ! r.readI32 (mixPct) || ! r.readI32 (panPct))
            {
                return {};
            }

            if (shape < 0 || shape > 5 || coarse < -24 || coarse > 24 || fine < -100 || fine > 100
                || detune < -100 || detune > 100 || mixPct < 0 || mixPct > 100 || panPct < -100 || panPct > 100)
            {
                return {};
            }

            parsed.shapes[i]       = shape;
            parsed.coarseSemi[i]   = coarse;
            parsed.fineCents[i]    = fine;
            parsed.stereoDetune[i] = static_cast<float> (detune);
            parsed.mixLevel[i]     = static_cast<float> (mixPct) * 0.01f;
            parsed.pan[i]          = static_cast<float> (panPct) * 0.01f;
        }

        parsed.valid = true;
        return parsed;
    }

    return out;
}

//==============================================================================
FpcParams decodeFpc (std::span<const uint8_t> stateBytes)
{
    FpcParams out;
    if (stateBytes.empty())
        return out;

    // Format A: explicit magic "FPC1" structured binary layout
    if (stateBytes.size() >= 12u && std::memcmp (stateBytes.data(), "FPC1", 4) == 0)
    {
        ByteReader r (stateBytes);
        uint32_t version = 0, padCount = 0;
        if (! r.skip (4u) || ! r.readU32 (version) || ! r.readU32 (padCount)
            || version != 1u || padCount == 0u || padCount > static_cast<uint32_t> (DrumMachine::numPads))
        {
            return {};
        }

        FpcParams parsed;
        parsed.pads.reserve (padCount);

        for (uint32_t p = 0; p < padCount; ++p)
        {
            uint16_t nameLen = 0;
            std::span<const uint8_t> nameSpan;
            if (! r.readU16 (nameLen) || nameLen > 256u || ! r.readSpan (nameLen, nameSpan))
                return {};

            int32_t midiNote = 36, cutGroup = 0, mixerOffset = 0;
            float gainDb = 0.0f, pan = 0.0f;
            uint32_t layerCount = 0;

            if (! r.readI32 (midiNote) || ! r.readF32 (gainDb) || ! r.readF32 (pan)
                || ! r.readI32 (cutGroup) || ! r.readI32 (mixerOffset) || ! r.readU32 (layerCount))
            {
                return {};
            }

            if (midiNote < 0 || midiNote > 127
                || ! std::isfinite (gainDb) || ! std::isfinite (pan)
                || cutGroup < 0 || cutGroup > DrumMachine::numChokeGroups
                || mixerOffset < 0 || mixerOffset > DrumMachine::numAuxBuses
                || layerCount > static_cast<uint32_t> (DrumMachine::maxLayers))
            {
                return {};
            }

            FpcPad pad;
            pad.name        = decodeCleanString (nameSpan);
            pad.midiNote    = midiNote;
            pad.gainDb      = safeClampFloat (gainDb, -48.0f, 6.0f, 0.0f);
            pad.pan         = safeClampFloat (pan, -1.0f, 1.0f, 0.0f);
            pad.cutGroup    = cutGroup;
            pad.mixerOffset = mixerOffset;
            pad.layers.reserve (layerCount);

            for (uint32_t li = 0; li < layerCount; ++li)
            {
                uint16_t pathLen = 0;
                std::span<const uint8_t> pathSpan;
                if (! r.readU16 (pathLen) || pathLen > 1024u || ! r.readSpan (pathLen, pathSpan))
                    return {};

                int32_t lowVel = 1, highVel = 127;
                float layerGainDb = 0.0f, layerPan = 0.0f;
                if (! r.readI32 (lowVel) || ! r.readI32 (highVel)
                    || ! r.readF32 (layerGainDb) || ! r.readF32 (layerPan))
                {
                    return {};
                }

                if (lowVel < 1 || lowVel > 127 || highVel < lowVel || highVel > 127
                    || ! std::isfinite (layerGainDb) || ! std::isfinite (layerPan))
                {
                    return {};
                }

                FpcLayer layer;
                layer.samplePath = decodeCleanString (pathSpan);
                layer.lowVel     = lowVel;
                layer.highVel    = highVel;
                layer.gainDb     = safeClampFloat (layerGainDb, -48.0f, 6.0f, 0.0f);
                layer.pan        = safeClampFloat (layerPan, -1.0f, 1.0f, 0.0f);
                pad.layers.push_back (std::move (layer));
            }

            parsed.pads.push_back (std::move (pad));
        }

        parsed.valid = true;
        return parsed;
    }

    // Format B: safe bounded embedded audio-path scan fallback for opaque FPC state blobs
    const auto paths = extractEmbeddedAudioPaths (stateBytes, 32u);
    if (! paths.empty())
    {
        out.pads.reserve (paths.size());
        for (size_t i = 0; i < paths.size(); ++i)
        {
            FpcPad pad;
            pad.name = stemOfPath (paths[i]);
            pad.midiNote = safeClampInt (36 + static_cast<int> (i), 0, 127);
            pad.layers.push_back ({ paths[i], 1, 127, 0.0f, 0.0f });
            out.pads.push_back (std::move (pad));
        }
        out.valid = true;
    }

    return out;
}

//==============================================================================
SlicexParams decodeSlicex (std::span<const uint8_t> stateBytes)
{
    SlicexParams out;
    if (stateBytes.empty())
        return out;

    // Format A: explicit magic "SLX1" structured binary layout
    if (stateBytes.size() >= 18u && std::memcmp (stateBytes.data(), "SLX1", 4) == 0)
    {
        ByteReader r (stateBytes);
        uint32_t version = 0;
        int32_t rootKey = 60;
        uint16_t pathLen = 0;
        std::span<const uint8_t> pathSpan;
        uint32_t sliceCount = 0;

        if (! r.skip (4u) || ! r.readU32 (version) || ! r.readI32 (rootKey)
            || ! r.readU16 (pathLen) || pathLen > 1024u || ! r.readSpan (pathLen, pathSpan)
            || ! r.readU32 (sliceCount)
            || version != 1u || rootKey < 0 || rootKey > 127
            || sliceCount > static_cast<uint32_t> (Sampler::maxZones))
        {
            return {};
        }

        SlicexParams parsed;
        parsed.rootKey    = rootKey;
        parsed.samplePath = decodeCleanString (pathSpan);
        parsed.slices.reserve (sliceCount);

        for (uint32_t s = 0; s < sliceCount; ++s)
        {
            uint16_t nameLen = 0;
            std::span<const uint8_t> nameSpan;
            int64_t startFrame = 0, endFrame = -1;
            int32_t midiKey = -1;

            if (! r.readU16 (nameLen) || nameLen > 256u || ! r.readSpan (nameLen, nameSpan)
                || ! r.readI64 (startFrame) || ! r.readI64 (endFrame) || ! r.readI32 (midiKey))
            {
                return {};
            }

            if (startFrame < 0 || (endFrame != -1 && endFrame < startFrame)
                || (midiKey != -1 && (midiKey < 0 || midiKey > 127)))
            {
                return {};
            }

            SliceRegion sr;
            sr.name       = decodeCleanString (nameSpan);
            sr.startFrame = startFrame;
            sr.endFrame   = endFrame;
            sr.midiKey    = midiKey;
            parsed.slices.push_back (std::move (sr));
        }

        parsed.valid = true;
        return parsed;
    }

    // Format B: safe bounded embedded audio-path scan fallback for opaque Slicex / Slicer blobs
    const auto paths = extractEmbeddedAudioPaths (stateBytes, 1u);
    if (! paths.empty())
    {
        out.samplePath = paths.front();
        out.rootKey = 60;
        out.valid = true;
    }

    return out;
}

//==============================================================================
WrapperInfo decodeFruityWrapper (std::span<const uint8_t> stateBytes)
{
    WrapperInfo info;
    if (stateBytes.size() < 12u)
        return info;

    ByteReader hdrReader (stateBytes);
    uint32_t version = 0;
    if (! hdrReader.readU32 (version))
        return info;

    std::vector<WrapperChunk> chunks;
    bool framed = false;

    if (version <= 64u)
    {
        // Try standard FL Fruity Wrapper TLV framings in strict priority order.
        const std::array<std::pair<size_t, ChunkHeaderKind>, 5> candidates {{
            { 4u, ChunkHeaderKind::u32TagU64Size },
            { 4u, ChunkHeaderKind::u32TagU64SizeU32Flags },
            { 8u, ChunkHeaderKind::u32TagU64Size },
            { 4u, ChunkHeaderKind::u32TagU32Size },
            { 8u, ChunkHeaderKind::u32TagU32Size },
        }};

        for (const auto& [offset, kind] : candidates)
        {
            if (parseChunksWithFraming (stateBytes, offset, kind, chunks))
            {
                framed = true;
                break;
            }
        }
    }

    if (! framed)
    {
        // Fallback: headerless TLV stream starting at offset 0.
        if (parseChunksWithFraming (stateBytes, 0u, ChunkHeaderKind::u32TagU64Size, chunks)
            || parseChunksWithFraming (stateBytes, 0u, ChunkHeaderKind::u32TagU32Size, chunks))
        {
            framed = true;
        }
    }

    if (! framed)
        return info;

    std::vector<uint8_t> compState;
    std::vector<uint8_t> ctrlState;

    for (const auto& chunk : chunks)
    {
        switch (chunk.tag)
        {
            case 1u: // Inner raw state bytes
            {
                compState.assign (chunk.payload.begin(), chunk.payload.end());
                break;
            }
            case 30u: // Format selector
            {
                if (chunk.payload.size() == 4u)
                {
                    ByteReader r (chunk.payload);
                    uint32_t code = 0;
                    if (r.readU32 (code))
                    {
                        if (code == 1u)      info.format = WrapperFormat::vst2;
                        else if (code == 2u) info.format = WrapperFormat::vst3;
                        else if (code == 3u) info.format = WrapperFormat::clap;
                        else if (code == 4u) info.format = WrapperFormat::au;
                        else if (std::memcmp (chunk.payload.data(), "VST2", 4) == 0) info.format = WrapperFormat::vst2;
                        else if (std::memcmp (chunk.payload.data(), "VST3", 4) == 0) info.format = WrapperFormat::vst3;
                        else if (std::memcmp (chunk.payload.data(), "CLAP", 4) == 0) info.format = WrapperFormat::clap;
                        else if (std::memcmp (chunk.payload.data(), "AU  ", 4) == 0
                                 || std::memcmp (chunk.payload.data(), "AUNT", 4) == 0)
                            info.format = WrapperFormat::au;
                    }
                }
                break;
            }
            case 50u: // VST2 4-byte unique ID
            {
                if (chunk.payload.size() == 4u)
                {
                    if (info.format == WrapperFormat::unknown)
                        info.format = WrapperFormat::vst2;
                    if (info.uniqueId.isEmpty())
                        info.uniqueId = bytesToUpperHex (chunk.payload);
                }
                break;
            }
            case 51u: // VST3 16-byte FUID (or 32-char hex string)
            {
                if (chunk.payload.size() == 16u)
                {
                    info.uniqueId = bytesToUpperHex (chunk.payload);
                    if (info.format == WrapperFormat::unknown)
                        info.format = WrapperFormat::vst3;
                }
                else if (chunk.payload.size() >= 32u && chunk.payload.size() <= 64u)
                {
                    const auto s = decodeCleanString (chunk.payload);
                    std::array<uint8_t, 16> fuid {};
                    if (parseHexFuid16 (s, fuid))
                    {
                        info.uniqueId = bytesToUpperHex (fuid);
                        if (info.format == WrapperFormat::unknown)
                            info.format = WrapperFormat::vst3;
                    }
                }
                break;
            }
            case 52u: // VST3 IEditController state
            {
                ctrlState.assign (chunk.payload.begin(), chunk.payload.end());
                if (info.format == WrapperFormat::unknown)
                    info.format = WrapperFormat::vst3;
                break;
            }
            case 53u: // Plugin display name
                info.pluginName = decodeCleanString (chunk.payload);
                break;
            case 32u: // Legacy plugin display name
                if (info.pluginName.isEmpty())
                    info.pluginName = decodeCleanString (chunk.payload);
                break;
            case 54u: // Plugin file path / DLL
                info.filePath = decodeCleanString (chunk.payload);
                break;
            case 33u: // Legacy file path
                if (info.filePath.isEmpty())
                    info.filePath = decodeCleanString (chunk.payload);
                break;
            case 55u: // Plugin vendor
                info.vendor = decodeCleanString (chunk.payload);
                break;
            case 34u: // Legacy vendor
                if (info.vendor.isEmpty())
                    info.vendor = decodeCleanString (chunk.payload);
                break;
            case 56u: // CLAP string ID
            {
                const auto cid = decodeCleanString (chunk.payload);
                if (cid.isNotEmpty())
                {
                    info.uniqueId = cid;
                    if (info.format == WrapperFormat::unknown)
                        info.format = WrapperFormat::clap;
                }
                break;
            }
            case 57u: // AU 4CC triplet
            {
                const auto triplet = parseAuTriplet (chunk.payload);
                if (triplet.isNotEmpty())
                {
                    info.uniqueId = triplet;
                    if (info.format == WrapperFormat::unknown)
                        info.format = WrapperFormat::au;
                }
                break;
            }
            default:
                break;
        }
    }

    // Infer format from file path extension or inner state magic if not explicitly declared.
    if (info.format == WrapperFormat::unknown && info.filePath.isNotEmpty())
        info.format = inferFormatFromPath (info.filePath);
    if (info.format == WrapperFormat::unknown && ! compState.empty())
        info.format = inferFormatFromStateBytes (compState);

    // If inner state is a Steinberg .vstpreset ("VST3" + version + 32-char classID) and FUID was not in a chunk, extract it.
    if (info.format == WrapperFormat::vst3 && info.uniqueId.isEmpty()
        && compState.size() >= 48u && std::memcmp (compState.data(), "VST3", 4) == 0)
    {
        const auto cidStr = decodeCleanString (std::span<const uint8_t> (compState.data() + 8, 32));
        std::array<uint8_t, 16> fuid {};
        if (parseHexFuid16 (cidStr, fuid))
            info.uniqueId = bytesToUpperHex (fuid);
    }

    // Assemble inner rawState (packaging both IComponent and IEditController for VST3 when both exist).
    if (info.format == WrapperFormat::vst3 && ! compState.empty() && ! ctrlState.empty())
        info.rawState = buildCombinedVst3StateXml (compState, ctrlState);
    else if (! compState.empty())
        info.rawState = std::move (compState);
    else if (! ctrlState.empty())
        info.rawState = std::move (ctrlState);

    info.isWrapper = (info.format != WrapperFormat::unknown)
                  || info.pluginName.isNotEmpty()
                  || info.filePath.isNotEmpty()
                  || info.uniqueId.isNotEmpty()
                  || ! info.rawState.empty();

    return info;
}

//==============================================================================
MappedPlugin mapSlot (const torq::String& pluginDll,
                      const torq::String& displayName,
                      std::span<const uint8_t> stateBytes,
                      bool bypassed,
                      torq::uint32 slotId,
                      const torq::KnownPluginList* knownPlugins,
                      const std::function<torq::File (const torq::String&)>& resolveSample)
{
    const torq::uint32 assignedId = slotId > 0 ? slotId : 1u;

    if (isFruityWrapperName (pluginDll))
    {
        const auto info = decodeFruityWrapper (stateBytes);
        return mapFruityWrapperSlot (info, displayName, bypassed, assignedId, knownPlugins);
    }

    if (pluginDll.isEmpty() && ! stateBytes.empty())
    {
        const auto info = decodeFruityWrapper (stateBytes);
        if (info.isWrapper)
            return mapFruityWrapperSlot (info, displayName, bypassed, assignedId, knownPlugins);
    }

    if (pluginDll.isEmpty() && displayName.isEmpty())
        return {};

    if (auto specialized = tryMapSpecializedGenerator (pluginDll, displayName, stateBytes, bypassed, assignedId, resolveSample))
        return std::move (*specialized);

    torq::uint32 localNext = assignedId;
    auto list = mapStockEffect (pluginDll, displayName, stateBytes, bypassed, localNext, resolveSample);
    if (! list.empty())
        return std::move (list.front());

    return {};
}

//==============================================================================
std::vector<MappedPlugin> mapMixerFxSlot (const torq::String& pluginDll,
                                          const torq::String& displayName,
                                          std::span<const uint8_t> stateBytes,
                                          bool bypassed,
                                          torq::uint32& nextSlotId,
                                          const torq::KnownPluginList* knownPlugins,
                                          const std::function<torq::File (const torq::String&)>& resolveSample)
{
    if (nextSlotId == 0)
        nextSlotId = 1u;

    if (pluginDll.isEmpty() && displayName.isEmpty() && stateBytes.empty())
        return {};

    if (isFruityWrapperName (pluginDll))
    {
        const auto info = decodeFruityWrapper (stateBytes);
        auto mapped = mapFruityWrapperSlot (info, displayName, bypassed, nextSlotId, knownPlugins);
        if (mapped.mapped)
            ++nextSlotId;
        std::vector<MappedPlugin> out;
        out.push_back (std::move (mapped));
        return out;
    }

    if (pluginDll.isEmpty() && ! stateBytes.empty())
    {
        const auto info = decodeFruityWrapper (stateBytes);
        if (info.isWrapper)
        {
            auto mapped = mapFruityWrapperSlot (info, displayName, bypassed, nextSlotId, knownPlugins);
            if (mapped.mapped)
                ++nextSlotId;
            std::vector<MappedPlugin> out;
            out.push_back (std::move (mapped));
            return out;
        }
    }

    return mapStockEffect (pluginDll, displayName, stateBytes, bypassed, nextSlotId, resolveSample);
}
}
