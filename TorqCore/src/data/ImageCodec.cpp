#include "tq/ImageCodec.h"
#include "tq/Deflate.h"
#include "tq/Math.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace tq
{
namespace
{
    constexpr uint8_t kPngSignature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };

    uint8_t paethPredictor (int a, int b, int c) noexcept
    {
        const int p = a + b - c;
        const int pa = std::abs (p - a);
        const int pb = std::abs (p - b);
        const int pc = std::abs (p - c);
        if (pa <= pb && pa <= pc) return static_cast<uint8_t> (a);
        if (pb <= pc)             return static_cast<uint8_t> (b);
        return static_cast<uint8_t> (c);
    }

    int channelsForColorType (uint8_t colorType) noexcept
    {
        switch (colorType)
        {
            case 0: return 1;   // Grayscale
            case 2: return 3;   // RGB
            case 3: return 1;   // Indexed
            case 4: return 2;   // Grayscale + Alpha
            case 6: return 4;   // RGBA
            default: return 0;
        }
    }

    bool validBitDepth (uint8_t colorType, uint8_t bitDepth) noexcept
    {
        switch (colorType)
        {
            case 0: return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8 || bitDepth == 16;
            case 2: return bitDepth == 8 || bitDepth == 16;
            case 3: return bitDepth == 1 || bitDepth == 2 || bitDepth == 4 || bitDepth == 8;
            case 4: return bitDepth == 8 || bitDepth == 16;
            case 6: return bitDepth == 8 || bitDepth == 16;
            default: return false;
        }
    }

    bool unfilterPass (const uint8_t* raw, size_t rawSize, size_t& rawPos,
                       int passW, int passH, int channels, uint8_t bitDepth,
                       std::vector<uint8_t>& outRows, std::string* errorOut)
    {
        if (passW <= 0 || passH <= 0)
        {
            outRows.clear();
            return true;
        }

        const size_t bitsPerPixel = static_cast<size_t> (channels) * static_cast<size_t> (bitDepth);
        const size_t stride = (static_cast<size_t> (passW) * bitsPerPixel + 7u) / 8u;
        const size_t bpp = max (static_cast<size_t> (1), bitsPerPixel / 8u);

        if (rawPos + static_cast<size_t> (passH) * (stride + 1u) > rawSize)
        {
            if (errorOut) *errorOut = "Truncated PNG IDAT scanlines";
            return false;
        }

        outRows.assign (static_cast<size_t> (passH) * stride, 0);

        for (int y = 0; y < passH; ++y)
        {
            const uint8_t filter = raw[rawPos++];
            const uint8_t* src = raw + rawPos;
            rawPos += stride;

            uint8_t* dst = outRows.data() + static_cast<size_t> (y) * stride;
            const uint8_t* prev = (y > 0) ? (outRows.data() + static_cast<size_t> (y - 1) * stride) : nullptr;

            switch (filter)
            {
                case 0: // None
                    std::memcpy (dst, src, stride);
                    break;
                case 1: // Sub
                    for (size_t i = 0; i < stride; ++i)
                    {
                        const uint8_t a = (i >= bpp) ? dst[i - bpp] : 0;
                        dst[i] = static_cast<uint8_t> (src[i] + a);
                    }
                    break;
                case 2: // Up
                    for (size_t i = 0; i < stride; ++i)
                    {
                        const uint8_t b = prev ? prev[i] : 0;
                        dst[i] = static_cast<uint8_t> (src[i] + b);
                    }
                    break;
                case 3: // Average
                    for (size_t i = 0; i < stride; ++i)
                    {
                        const int a = (i >= bpp) ? dst[i - bpp] : 0;
                        const int b = prev ? prev[i] : 0;
                        dst[i] = static_cast<uint8_t> (src[i] + ((a + b) >> 1));
                    }
                    break;
                case 4: // Paeth
                    for (size_t i = 0; i < stride; ++i)
                    {
                        const int a = (i >= bpp) ? dst[i - bpp] : 0;
                        const int b = prev ? prev[i] : 0;
                        const int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
                        dst[i] = static_cast<uint8_t> (src[i] + paethPredictor (a, b, c));
                    }
                    break;
                default:
                    if (errorOut) *errorOut = "Unknown PNG scanline filter type";
                    return false;
            }
        }
        return true;
    }

    struct PngPalette
    {
        std::array<uint8_t, 256 * 3> rgb {};
        size_t count = 0;
        std::array<uint8_t, 256> alpha {};
        bool hasTrns = false;
        uint16_t trnsGray = 0;
        uint16_t trnsR = 0, trnsG = 0, trnsB = 0;

        PngPalette() { alpha.fill (255); }
    };

    void unpackRowToRgba (const uint8_t* row, int passW, uint8_t colorType, uint8_t bitDepth,
                          const PngPalette& pal, uint8_t* dstRow, int xStart, int xStep) noexcept
    {
        auto readSample = [&] (int x, int ch, int numCh) noexcept -> uint16_t {
            const size_t bitIdx = (static_cast<size_t> (x) * static_cast<size_t> (numCh) + static_cast<size_t> (ch)) * bitDepth;
            if (bitDepth == 8)
                return row[bitIdx >> 3];
            if (bitDepth == 16)
                return ByteOrder::readBE16 (row + (bitIdx >> 3));
            const uint8_t byte = row[bitIdx >> 3];
            const int shift = 8 - bitDepth - static_cast<int> (bitIdx & 7u);
            return static_cast<uint16_t> ((byte >> shift) & ((1u << bitDepth) - 1u));
        };

        auto scaleTo8 = [bitDepth] (uint16_t v) noexcept -> uint8_t {
            if (bitDepth == 8)  return static_cast<uint8_t> (v);
            if (bitDepth == 16) return static_cast<uint8_t> (v >> 8);
            if (bitDepth == 4)  return static_cast<uint8_t> (v * 17u);
            if (bitDepth == 2)  return static_cast<uint8_t> (v * 85u);
            return v ? 255u : 0u;
        };

        for (int x = 0; x < passW; ++x)
        {
            uint8_t* px = dstRow + static_cast<size_t> (xStart + x * xStep) * 4u;
            switch (colorType)
            {
                case 0: // Grayscale
                {
                    const uint16_t rawG = readSample (x, 0, 1);
                    const uint8_t g = scaleTo8 (rawG);
                    px[0] = g; px[1] = g; px[2] = g;
                    px[3] = (pal.hasTrns && rawG == pal.trnsGray) ? 0u : 255u;
                    break;
                }
                case 2: // RGB
                {
                    const uint16_t r = readSample (x, 0, 3);
                    const uint16_t g = readSample (x, 1, 3);
                    const uint16_t b = readSample (x, 2, 3);
                    px[0] = scaleTo8 (r); px[1] = scaleTo8 (g); px[2] = scaleTo8 (b);
                    px[3] = (pal.hasTrns && r == pal.trnsR && g == pal.trnsG && b == pal.trnsB) ? 0u : 255u;
                    break;
                }
                case 3: // Indexed
                {
                    const size_t idx = readSample (x, 0, 1);
                    if (idx < pal.count)
                    {
                        px[0] = pal.rgb[idx * 3];
                        px[1] = pal.rgb[idx * 3 + 1];
                        px[2] = pal.rgb[idx * 3 + 2];
                        px[3] = pal.alpha[idx];
                    }
                    else
                    {
                        px[0] = px[1] = px[2] = 0; px[3] = 255;
                    }
                    break;
                }
                case 4: // Grayscale + Alpha
                {
                    const uint8_t g = scaleTo8 (readSample (x, 0, 2));
                    const uint8_t a = scaleTo8 (readSample (x, 1, 2));
                    px[0] = g; px[1] = g; px[2] = g; px[3] = a;
                    break;
                }
                case 6: // RGBA
                {
                    px[0] = scaleTo8 (readSample (x, 0, 4));
                    px[1] = scaleTo8 (readSample (x, 1, 4));
                    px[2] = scaleTo8 (readSample (x, 2, 4));
                    px[3] = scaleTo8 (readSample (x, 3, 4));
                    break;
                }
                default:
                    break;
            }
        }
    }

    void appendPngChunk (std::vector<uint8_t>& out, const char type[4], std::span<const uint8_t> payload)
    {
        uint8_t hdr[8] {};
        ByteOrder::writeBE32 (hdr, static_cast<uint32_t> (payload.size()));
        std::memcpy (hdr + 4, type, 4);
        out.insert (out.end(), hdr, hdr + 8);
        out.insert (out.end(), payload.begin(), payload.end());

        uint32_t c = crc32 ({ reinterpret_cast<const uint8_t*> (type), 4 }, 0u);
        c = crc32 (payload, c);
        uint8_t crcBytes[4] {};
        ByteOrder::writeBE32 (crcBytes, c);
        out.insert (out.end(), crcBytes, crcBytes + 4);
    }
}

std::optional<ImageBuffer> decodePng (std::span<const uint8_t> pngBytes, std::string* errorOut)
{
    if (pngBytes.size() < 33 || std::memcmp (pngBytes.data(), kPngSignature, 8) != 0)
    {
        if (errorOut) *errorOut = "Invalid PNG signature";
        return std::nullopt;
    }

    int width = 0, height = 0;
    uint8_t bitDepth = 0, colorType = 0, interlace = 0;
    bool seenIhdr = false, seenIend = false;
    PngPalette palette;
    std::vector<uint8_t> idat;

    size_t pos = 8;
    while (pos + 12 <= pngBytes.size())
    {
        const uint32_t chunkLen = ByteOrder::readBE32 (pngBytes.data() + pos);
        const char* type = reinterpret_cast<const char*> (pngBytes.data() + pos + 4);
        if (pos + 12 + static_cast<size_t> (chunkLen) > pngBytes.size())
        {
            if (errorOut) *errorOut = "Truncated PNG chunk";
            return std::nullopt;
        }

        const std::span<const uint8_t> payload (pngBytes.data() + pos + 8, chunkLen);
        const uint32_t storedCrc = ByteOrder::readBE32 (pngBytes.data() + pos + 8 + chunkLen);
        const uint32_t calcCrc   = crc32 (pngBytes.subspan (pos + 4, 4 + static_cast<size_t> (chunkLen)));
        if (storedCrc != calcCrc)
        {
            if (errorOut) *errorOut = "PNG chunk CRC mismatch";
            return std::nullopt;
        }

        pos += 12 + static_cast<size_t> (chunkLen);

        if (std::memcmp (type, "IHDR", 4) == 0)
        {
            if (chunkLen != 13 || seenIhdr)
            {
                if (errorOut) *errorOut = "Invalid PNG IHDR chunk";
                return std::nullopt;
            }
            const uint32_t w = ByteOrder::readBE32 (payload.data());
            const uint32_t h = ByteOrder::readBE32 (payload.data() + 4);
            bitDepth  = payload[8];
            colorType = payload[9];
            const uint8_t comp   = payload[10];
            const uint8_t filter = payload[11];
            interlace            = payload[12];

            if (w == 0 || h == 0 || w > 16384 || h > 16384
                || static_cast<uint64_t> (w) * static_cast<uint64_t> (h) > 33554432ULL
                || ! validBitDepth (colorType, bitDepth)
                || comp != 0 || filter != 0 || (interlace != 0 && interlace != 1))
            {
                if (errorOut) *errorOut = "Unsupported or invalid PNG IHDR parameters";
                return std::nullopt;
            }
            width  = static_cast<int> (w);
            height = static_cast<int> (h);
            seenIhdr = true;
        }
        else if (std::memcmp (type, "PLTE", 4) == 0)
        {
            if (chunkLen % 3 != 0 || chunkLen > 768)
            {
                if (errorOut) *errorOut = "Invalid PNG PLTE chunk";
                return std::nullopt;
            }
            palette.count = chunkLen / 3;
            std::memcpy (palette.rgb.data(), payload.data(), chunkLen);
        }
        else if (std::memcmp (type, "tRNS", 4) == 0)
        {
            palette.hasTrns = true;
            if (colorType == 3)
            {
                const size_t n = min (static_cast<size_t> (256), payload.size());
                std::memcpy (palette.alpha.data(), payload.data(), n);
            }
            else if (colorType == 0 && payload.size() >= 2)
            {
                palette.trnsGray = ByteOrder::readBE16 (payload.data());
            }
            else if (colorType == 2 && payload.size() >= 6)
            {
                palette.trnsR = ByteOrder::readBE16 (payload.data());
                palette.trnsG = ByteOrder::readBE16 (payload.data() + 2);
                palette.trnsB = ByteOrder::readBE16 (payload.data() + 4);
            }
        }
        else if (std::memcmp (type, "IDAT", 4) == 0)
        {
            idat.insert (idat.end(), payload.begin(), payload.end());
        }
        else if (std::memcmp (type, "IEND", 4) == 0)
        {
            seenIend = true;
            break;
        }
    }

    if (! seenIhdr || ! seenIend || idat.empty())
    {
        if (errorOut) *errorOut = "Incomplete PNG stream";
        return std::nullopt;
    }

    auto raw = inflateZlib (idat, errorOut);
    if (! raw)
        return std::nullopt;

    ImageBuffer out;
    out.width  = width;
    out.height = height;
    out.rgba.assign (static_cast<size_t> (width) * static_cast<size_t> (height) * 4u, 0);

    const int channels = channelsForColorType (colorType);
    const size_t bitsPerPixel = static_cast<size_t> (channels) * static_cast<size_t> (bitDepth);
    size_t rawPos = 0;

    if (interlace == 0)
    {
        std::vector<uint8_t> rows;
        if (! unfilterPass (raw->data(), raw->size(), rawPos, width, height, channels, bitDepth, rows, errorOut))
            return std::nullopt;

        const size_t stride = (static_cast<size_t> (width) * bitsPerPixel + 7u) / 8u;
        for (int y = 0; y < height; ++y)
            unpackRowToRgba (rows.data() + static_cast<size_t> (y) * stride, width, colorType, bitDepth, palette,
                             out.rgba.data() + static_cast<size_t> (y) * static_cast<size_t> (width) * 4u, 0, 1);
    }
    else
    {
        // Adam7 interlace passes
        static constexpr int kStartX[7] = { 0, 4, 0, 2, 0, 1, 0 };
        static constexpr int kStartY[7] = { 0, 0, 4, 0, 2, 0, 1 };
        static constexpr int kStepX[7]  = { 8, 8, 4, 4, 2, 2, 1 };
        static constexpr int kStepY[7]  = { 8, 8, 8, 4, 4, 2, 2 };

        for (int p = 0; p < 7; ++p)
        {
            if (width <= kStartX[p] || height <= kStartY[p])
                continue;
            const int passW = (width  - kStartX[p] + kStepX[p] - 1) / kStepX[p];
            const int passH = (height - kStartY[p] + kStepY[p] - 1) / kStepY[p];

            std::vector<uint8_t> rows;
            if (! unfilterPass (raw->data(), raw->size(), rawPos, passW, passH, channels, bitDepth, rows, errorOut))
                return std::nullopt;

            const size_t stride = (static_cast<size_t> (passW) * bitsPerPixel + 7u) / 8u;
            for (int y = 0; y < passH; ++y)
            {
                const int dstY = kStartY[p] + y * kStepY[p];
                unpackRowToRgba (rows.data() + static_cast<size_t> (y) * stride, passW, colorType, bitDepth, palette,
                                 out.rgba.data() + static_cast<size_t> (dstY) * static_cast<size_t> (width) * 4u,
                                 kStartX[p], kStepX[p]);
            }
        }
    }

    return out;
}

std::vector<uint8_t> encodePng (const ImageBuffer& img, bool includeAlpha)
{
    if (! img.isValid())
        return {};

    std::vector<uint8_t> out;
    out.insert (out.end(), kPngSignature, kPngSignature + 8);

    const uint8_t colorType = includeAlpha ? 6u : 2u;
    const size_t bpp = includeAlpha ? 4u : 3u;

    uint8_t ihdr[13] {};
    ByteOrder::writeBE32 (ihdr, static_cast<uint32_t> (img.width));
    ByteOrder::writeBE32 (ihdr + 4, static_cast<uint32_t> (img.height));
    ihdr[8]  = 8;          // 8-bit depth
    ihdr[9]  = colorType;  // RGBA or RGB
    ihdr[10] = 0;          // DEFLATE
    ihdr[11] = 0;          // standard filter
    ihdr[12] = 0;          // no interlace
    appendPngChunk (out, "IHDR", ihdr);

    const size_t stride = static_cast<size_t> (img.width) * bpp;
    std::vector<uint8_t> raw;
    raw.reserve (static_cast<size_t> (img.height) * (stride + 1u));

    std::vector<uint8_t> curRow (stride), prevRow (stride, 0);

    for (int y = 0; y < img.height; ++y)
    {
        const uint8_t* src = img.rgba.data() + static_cast<size_t> (y) * static_cast<size_t> (img.width) * 4u;
        if (includeAlpha)
        {
            std::memcpy (curRow.data(), src, stride);
        }
        else
        {
            for (int x = 0; x < img.width; ++x)
            {
                curRow[static_cast<size_t> (x) * 3u]     = src[static_cast<size_t> (x) * 4u];
                curRow[static_cast<size_t> (x) * 3u + 1] = src[static_cast<size_t> (x) * 4u + 1];
                curRow[static_cast<size_t> (x) * 3u + 2] = src[static_cast<size_t> (x) * 4u + 2];
            }
        }

        // Paeth filter (filter type 4) gives strong compression on UI screenshots & gradients
        raw.push_back (4u);
        for (size_t i = 0; i < stride; ++i)
        {
            const int a = (i >= bpp) ? curRow[i - bpp] : 0;
            const int b = (y > 0) ? prevRow[i] : 0;
            const int c = (y > 0 && i >= bpp) ? prevRow[i - bpp] : 0;
            raw.push_back (static_cast<uint8_t> (curRow[i] - paethPredictor (a, b, c)));
        }
        prevRow.swap (curRow);
    }

    const auto zdata = deflateZlib (raw, 6);
    appendPngChunk (out, "IDAT", zdata);
    appendPngChunk (out, "IEND", {});
    return out;
}
}
