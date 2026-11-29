#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tq
{
    /** Clean-room 8-bit-per-channel RGBA image buffer (row-major, top-to-bottom, straight alpha). */
    struct ImageBuffer
    {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> rgba;   // size == width * height * 4

        [[nodiscard]] bool isValid() const noexcept
        {
            return width > 0 && height > 0
                && rgba.size() == static_cast<size_t> (width) * static_cast<size_t> (height) * 4u;
        }
    };

    /** Clean-room ISO 15948 PNG decoder (color types 0/2/3/4/6, bit depths 1/2/4/8/16,
        all 5 scanline filters, tRNS transparency, and Adam7 interlacing). Built on tq::Deflate. */
    [[nodiscard]] std::optional<ImageBuffer> decodePng (std::span<const uint8_t> pngBytes,
                                                        std::string* errorOut = nullptr);

    /** Clean-room ISO 15948 PNG encoder (writes 8-bit RGBA or RGB PNG using tq::Deflate). */
    [[nodiscard]] std::vector<uint8_t> encodePng (const ImageBuffer& img, bool includeAlpha = true);
}
