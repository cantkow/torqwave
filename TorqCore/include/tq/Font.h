#pragma once

#include "tq/Graphics.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room TrueType (.ttf / .ttc) font parser & outline extractor.
        Parses cmap (formats 4 & 12), head, hhea, hmtx, maxp, loca, and glyf (simple + compound)
        with zero third-party dependencies (no FreeType/HarfBuzz). */
    class FontFace
    {
    public:
        struct Metrics
        {
            int unitsPerEm = 1000;
            int ascent = 800;
            int descent = -200;
            int lineGap = 0;
        };

        struct GlyphMetrics
        {
            int advanceWidth = 0;
            int leftSideBearing = 0;
        };

        FontFace();
        ~FontFace();
        FontFace (FontFace&&) noexcept;
        FontFace& operator= (FontFace&&) noexcept;

        [[nodiscard]] bool loadFromMemory (std::span<const uint8_t> ttfBytes, int faceIndex = 0);
        [[nodiscard]] bool loadFromFile (const std::filesystem::path& path, int faceIndex = 0);
        [[nodiscard]] bool isValid() const noexcept;

        [[nodiscard]] Metrics metrics() const noexcept;
        [[nodiscard]] uint16_t glyphIndexForCodepoint (uint32_t codepoint) const noexcept;
        [[nodiscard]] GlyphMetrics glyphMetrics (uint16_t glyphIndex) const noexcept;

        /** Registers an optional fallback face consulted when this face lacks a glyph. */
        void addFallback (const FontFace* fallback);
        /** Resolves codepoint across this face and its fallbacks; returns non-null face and glyph index. */
        void resolveGlyph (uint32_t codepoint, const FontFace*& outFace, uint16_t& outGid) const noexcept;

        /** Appends the glyph outline (scaled to fontSizePx at baseline origin) into outPath. */
        void appendGlyphOutline (uint16_t glyphIndex, float fontSizePx,
                                 float originX, float baselineY, Path& outPath) const;

        /** Measures UTF-8 string advance width in pixels. */
        [[nodiscard]] float measureTextWidth (std::string_view utf8, float fontSizePx) const noexcept;

        /** Optional diagnostic hook invoked when Canvas::drawText encounters a non-whitespace codepoint with gid == 0. */
        using MissingGlyphHook = void (*) (uint32_t codepoint, void* userContext);
        static void setMissingGlyphHook (MissingGlyphHook hook, void* userContext = nullptr) noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
