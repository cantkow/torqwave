#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tq::WireFormat
{
    /** Encodes raw bytes in Torqwave's legacy session/preset compact Base64 format:
        "<byteCount>.<6-bit LSB-first symbols from .A-Za-z0-9+>".
        Matches Scripts/make_presets.py and existing .tqsession / .tqseq / .tqkit files byte-for-byte. */
    [[nodiscard]] std::string encodeLegacyBase64 (std::span<const uint8_t> data);

    /** Decodes Torqwave's legacy "<byteCount>.<6-bit>" Base64 string. Returns std::nullopt on malformed input. */
    [[nodiscard]] std::optional<std::vector<uint8_t>> decodeLegacyBase64 (std::string_view encoded);

    /** Wraps UTF-8 XML text into the legacy binary plugin-state envelope:
        4-byte LE magic (0x21324356) + 4-byte LE byte length + UTF-8 XML + NUL terminator. */
    [[nodiscard]] std::vector<uint8_t> wrapLegacyBinaryXml (std::string_view utf8Xml);

    /** Unwraps a legacy 0x21324356 binary plugin-state envelope back to UTF-8 XML text. */
    [[nodiscard]] std::optional<std::string> unwrapLegacyBinaryXml (std::span<const uint8_t> blob);

    /** Standard RFC 4648 Base64 encode/decode. */
    [[nodiscard]] std::string encodeBase64 (std::span<const uint8_t> data);
    [[nodiscard]] std::optional<std::vector<uint8_t>> decodeBase64 (std::string_view encoded);

    /** Decoded IComponent + optional IEditController streams from a VST3 plugin state blob. */
    struct Vst3StateParts
    {
        std::vector<uint8_t> component;
        std::vector<uint8_t> controller;
        bool hasController = false;
    };

    /** Unpacks a VST3 state blob into raw IComponent (and optional IEditController) bytes.
        Supports Steinberg .vstpreset containers ("VST3" + "List"), legacy JUCE binary XML
        envelopes ("VC2!" LE magic 0x21324356) and plain UTF-8 <VST3PluginState> XML (with either
        legacy "<len>.<6-bit-LE>" or standard RFC 4648 Base64 tags), plus raw passthrough. */
    [[nodiscard]] Vst3StateParts unpackVst3State (std::span<const uint8_t> blob);
}
