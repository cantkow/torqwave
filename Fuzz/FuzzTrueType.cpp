#include "tq/Font.h"
#include "tq/Graphics.h"

#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 12 || size > (4u << 20))
        return 0;

    tq::FontFace face;
    if (! face.loadFromMemory (std::span<const uint8_t> (data, size), 0))
        return 0;

    (void) face.metrics();
    (void) face.measureTextWidth ("Torqwave 0.25.0 #123!", 16.0f);

    static constexpr uint32_t kCodepoints[] = {
        0x20u, 'A', 'g', 'W', '0', '9', 0x21bbu, 0x25beu, 0x2605u, 0x2318u, 0x1f3b5u
    };

    tq::Path outline;
    for (uint32_t cp : kCodepoints)
    {
        const uint16_t gid = face.glyphIndexForCodepoint (cp);
        (void) face.glyphMetrics (gid);
        outline.clear();
        face.appendGlyphOutline (gid, 18.0f, 0.0f, 18.0f, outline);
    }

    // Exercise low glyph indices directly (including simple & compound glyphs).
    for (uint16_t gid = 0; gid < 16; ++gid)
    {
        (void) face.glyphMetrics (gid);
        outline.clear();
        face.appendGlyphOutline (gid, 14.0f, 0.0f, 14.0f, outline);
    }

    return 0;
}
