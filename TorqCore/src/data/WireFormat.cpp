#include "tq/WireFormat.h"
#include "tq/Math.h"

#include <array>
#include <cctype>
#include <cstring>
#include <limits>

namespace tq::WireFormat
{
namespace
{
    constexpr char kLegacyAlphabet[65] = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+";
    constexpr char kRfcAlphabet[65]    = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    constexpr uint32_t kBinaryXmlMagic = 0x21324356u;

    constexpr std::array<int8_t, 256> makeLookup (const char (&alpha)[65]) noexcept
    {
        std::array<int8_t, 256> table {};
        table.fill (-1);
        for (int i = 0; i < 64; ++i)
            table[static_cast<uint8_t> (alpha[i])] = static_cast<int8_t> (i);
        return table;
    }

    constexpr auto kLegacyDecode = makeLookup (kLegacyAlphabet);
    constexpr auto kRfcDecode    = makeLookup (kRfcAlphabet);
}

std::string encodeLegacyBase64 (std::span<const uint8_t> data)
{
    std::string out = std::to_string (data.size());
    out.push_back ('.');

    const size_t numChars = (data.size() * 8 + 5) / 6;
    out.reserve (out.size() + numChars);

    uint32_t bitBuffer = 0;
    int bitsInBuffer = 0;

    for (uint8_t byte : data)
    {
        bitBuffer |= (static_cast<uint32_t> (byte) << bitsInBuffer);
        bitsInBuffer += 8;

        while (bitsInBuffer >= 6)
        {
            out.push_back (kLegacyAlphabet[bitBuffer & 63u]);
            bitBuffer >>= 6;
            bitsInBuffer -= 6;
        }
    }

    if (bitsInBuffer > 0)
        out.push_back (kLegacyAlphabet[bitBuffer & 63u]);

    return out;
}

std::optional<std::vector<uint8_t>> decodeLegacyBase64 (std::string_view encoded)
{
    const size_t dot = encoded.find ('.');
    if (dot == std::string_view::npos || dot == 0)
        return std::nullopt;

    size_t expectedLen = 0;
    for (size_t i = 0; i < dot; ++i)
    {
        const char ch = encoded[i];
        if (ch < '0' || ch > '9')
            return std::nullopt;
        const size_t digit = static_cast<size_t> (ch - '0');
        if (expectedLen > (std::numeric_limits<size_t>::max() - digit) / 10)
            return std::nullopt;
        expectedLen = expectedLen * 10 + digit;
    }

    // Guard against absurdly malformed size prefixes (> 256 MiB or larger than payload can encode)
    const size_t remainingChars = encoded.size() - (dot + 1u);
    const size_t maxPossibleBytes = (remainingChars <= (std::numeric_limits<size_t>::max() / 6u))
        ? ((remainingChars * 6u) / 8u)
        : (256u * 1024u * 1024u);
    if (expectedLen > (256u * 1024u * 1024u) || expectedLen > maxPossibleBytes)
        return std::nullopt;

    std::vector<uint8_t> out;
    out.reserve (expectedLen);

    uint32_t bitBuffer = 0;
    int bitsInBuffer = 0;

    for (size_t i = dot + 1; i < encoded.size() && out.size() < expectedLen; ++i)
    {
        const unsigned char c = static_cast<unsigned char> (encoded[i]);
        if (std::isspace (c))
            continue;

        const int8_t val = kLegacyDecode[c];
        if (val < 0)
            return std::nullopt;

        bitBuffer |= (static_cast<uint32_t> (val) << bitsInBuffer);
        bitsInBuffer += 6;

        while (bitsInBuffer >= 8 && out.size() < expectedLen)
        {
            out.push_back (static_cast<uint8_t> (bitBuffer & 0xffu));
            bitBuffer >>= 8;
            bitsInBuffer -= 8;
        }
    }

    if (out.size() != expectedLen)
        return std::nullopt;

    return out;
}

std::vector<uint8_t> wrapLegacyBinaryXml (std::string_view utf8Xml)
{
    const uint32_t len = static_cast<uint32_t> (utf8Xml.size());
    std::vector<uint8_t> blob (8 + utf8Xml.size() + 1);
    ByteOrder::writeLE32 (blob.data(), kBinaryXmlMagic);
    ByteOrder::writeLE32 (blob.data() + 4, len);
    if (! utf8Xml.empty())
        std::memcpy (blob.data() + 8, utf8Xml.data(), utf8Xml.size());
    blob.back() = 0;
    return blob;
}

std::optional<std::string> unwrapLegacyBinaryXml (std::span<const uint8_t> blob)
{
    if (blob.size() < 8)
        return std::nullopt;

    if (ByteOrder::readLE32 (blob.data()) != kBinaryXmlMagic)
        return std::nullopt;

    const uint32_t len = ByteOrder::readLE32 (blob.data() + 4);
    if (static_cast<size_t> (len) > blob.size() - 8)
        return std::nullopt;

    return std::string (reinterpret_cast<const char*> (blob.data() + 8), len);
}

std::string encodeBase64 (std::span<const uint8_t> data)
{
    std::string out;
    out.reserve (((data.size() + 2) / 3) * 4);

    size_t i = 0;
    while (i + 3 <= data.size())
    {
        const uint32_t v = (static_cast<uint32_t> (data[i]) << 16)
                         | (static_cast<uint32_t> (data[i + 1]) << 8)
                         | static_cast<uint32_t> (data[i + 2]);
        out.push_back (kRfcAlphabet[(v >> 18) & 63u]);
        out.push_back (kRfcAlphabet[(v >> 12) & 63u]);
        out.push_back (kRfcAlphabet[(v >> 6) & 63u]);
        out.push_back (kRfcAlphabet[v & 63u]);
        i += 3;
    }

    const size_t rem = data.size() - i;
    if (rem == 1)
    {
        const uint32_t v = static_cast<uint32_t> (data[i]) << 16;
        out.push_back (kRfcAlphabet[(v >> 18) & 63u]);
        out.push_back (kRfcAlphabet[(v >> 12) & 63u]);
        out.push_back ('=');
        out.push_back ('=');
    }
    else if (rem == 2)
    {
        const uint32_t v = (static_cast<uint32_t> (data[i]) << 16)
                         | (static_cast<uint32_t> (data[i + 1]) << 8);
        out.push_back (kRfcAlphabet[(v >> 18) & 63u]);
        out.push_back (kRfcAlphabet[(v >> 12) & 63u]);
        out.push_back (kRfcAlphabet[(v >> 6) & 63u]);
        out.push_back ('=');
    }

    return out;
}

std::optional<std::vector<uint8_t>> decodeBase64 (std::string_view encoded)
{
    std::vector<uint8_t> out;
    out.reserve ((encoded.size() * 3) / 4);

    uint32_t buf = 0;
    int count = 0;
    bool sawPad = false;

    for (char ch : encoded)
    {
        const unsigned char c = static_cast<unsigned char> (ch);
        if (std::isspace (c))
            continue;

        if (c == '=')
        {
            sawPad = true;
            continue;
        }

        if (sawPad)
            return std::nullopt;

        const int8_t val = kRfcDecode[c];
        if (val < 0)
            return std::nullopt;

        buf = (buf << 6) | static_cast<uint32_t> (val);
        count += 6;

        if (count >= 8)
        {
            count -= 8;
            out.push_back (static_cast<uint8_t> ((buf >> count) & 0xffu));
        }
    }

    return out;
}

Vst3StateParts unpackVst3State (std::span<const uint8_t> blob)
{
    Vst3StateParts result;

    // 1) Steinberg .vstpreset container ("VST3"(4) + version(4) + classID(32) + listOffset(8) = 48 bytes)
    if (blob.size() >= 48 && std::memcmp (blob.data(), "VST3", 4) == 0)
    {
        int64_t listOffset = 0;
        std::memcpy (&listOffset, blob.data() + 40, 8);
        if (listOffset >= 48 && static_cast<size_t> (listOffset) <= blob.size() - 8u
            && std::memcmp (blob.data() + listOffset, "List", 4) == 0)
        {
            int32_t count = 0;
            std::memcpy (&count, blob.data() + listOffset + 4, 4);
            if (count > 0 && count <= 64)
            {
                size_t pos = static_cast<size_t> (listOffset) + 8;
                bool foundComp = false;
                for (int32_t i = 0; i < count && pos + 20 <= blob.size(); ++i, pos += 20)
                {
                    char id[5] {};
                    std::memcpy (id, blob.data() + pos, 4);
                    int64_t off = 0, sz = 0;
                    std::memcpy (&off, blob.data() + pos + 4, 8);
                    std::memcpy (&sz, blob.data() + pos + 12, 8);
                    if (off < 0 || sz < 0
                        || static_cast<size_t> (off) > blob.size()
                        || static_cast<size_t> (sz) > blob.size() - static_cast<size_t> (off))
                        continue;
                    if (std::memcmp (id, "Comp", 4) == 0)
                    {
                        result.component.assign (blob.data() + off, blob.data() + off + sz);
                        foundComp = true;
                    }
                    else if (std::memcmp (id, "Cont", 4) == 0)
                    {
                        result.controller.assign (blob.data() + off, blob.data() + off + sz);
                        result.hasController = ! result.controller.empty();
                    }
                }
                if (foundComp)
                    return result;
            }
        }
    }

    auto extractTag = [] (std::string_view xml, const char* tag, std::vector<uint8_t>& out) -> bool
    {
        const std::string open = std::string ("<") + tag + ">";
        const std::string close = std::string ("</") + tag + ">";
        const size_t p0 = xml.find (open);
        if (p0 == std::string_view::npos)
            return false;
        const size_t p1 = xml.find (close, p0 + open.size());
        if (p1 == std::string_view::npos)
            return false;

        std::string_view payload = xml.substr (p0 + open.size(), p1 - (p0 + open.size()));
        while (! payload.empty() && std::isspace (static_cast<unsigned char> (payload.front())))
            payload.remove_prefix (1);
        while (! payload.empty() && std::isspace (static_cast<unsigned char> (payload.back())))
            payload.remove_suffix (1);

        if (auto legacy = decodeLegacyBase64 (payload))
        {
            out = std::move (*legacy);
            return true;
        }
        if (auto rfc = decodeBase64 (payload))
        {
            out = std::move (*rfc);
            return true;
        }
        return false;
    };

    // 2) Legacy JUCE binary XML ("VC2!" LE magic 0x21324356 + 4-byte LE length + UTF-8 XML)
    //    or plain UTF-8 XML <VST3PluginState>
    std::string unwrappedXml;
    std::string_view xmlView;
    if (auto xml = unwrapLegacyBinaryXml (blob))
    {
        unwrappedXml = std::move (*xml);
        xmlView = unwrappedXml;
    }
    else if (blob.size() > 16 && (blob[0] == '<' || blob[0] == ' ' || blob[0] == '\n' || blob[0] == '\r'))
    {
        xmlView = std::string_view (reinterpret_cast<const char*> (blob.data()), blob.size());
    }

    if (! xmlView.empty() && xmlView.find ("<VST3PluginState") != std::string_view::npos
        && extractTag (xmlView, "IComponent", result.component))
    {
        result.hasController = extractTag (xmlView, "IEditController", result.controller)
                            && ! result.controller.empty();
        return result;
    }

    // 3) Raw IComponent state bytes (TorqCore native or vendor chunk passthrough)
    result.component.assign (blob.begin(), blob.end());
    result.controller.clear();
    result.hasController = false;
    return result;
}
}
