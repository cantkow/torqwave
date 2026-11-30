#pragma once

#include "tq/compat/CoreCompat.h"
#include "tq/Font.h"
#include "tq/Graphics.h"
#include "tq/ImageCodec.h"

#include <cstdint>
#include <memory>

namespace tq
{
    template <typename T>
    using Rectangle = Rect<T>;

    template <typename T>
    struct Line
    {
        Point<T> start, end;
        constexpr Line() noexcept = default;
        constexpr Line (T x1, T y1, T x2, T y2) noexcept : start (x1, y1), end (x2, y2) {}
        constexpr Line (Point<T> a, Point<T> b) noexcept : start (a), end (b) {}
        [[nodiscard]] T getStartX() const noexcept { return start.x; }
        [[nodiscard]] T getStartY() const noexcept { return start.y; }
        [[nodiscard]] T getEndX() const noexcept   { return end.x; }
        [[nodiscard]] T getEndY() const noexcept   { return end.y; }
        [[nodiscard]] float getLength() const noexcept
        {
            return std::hypot (static_cast<float> (end.x - start.x), static_cast<float> (end.y - start.y));
        }
    };

    namespace Colours
    {
        inline constexpr Colour transparentBlack { 0x00000000u };
        inline constexpr Colour transparentWhite { 0x00ffffffu };
        inline constexpr Colour black            { 0xff000000u };
        inline constexpr Colour white            { 0xffffffffu };
        inline constexpr Colour red              { 0xffff0000u };
        inline constexpr Colour green            { 0xff00ff00u };
        inline constexpr Colour blue             { 0xff0000ffu };
        inline constexpr Colour yellow           { 0xffffff00u };
        inline constexpr Colour cyan             { 0xff00ffffu };
        inline constexpr Colour magenta          { 0xffff00ffu };
        inline constexpr Colour orange           { 0xffff5c1fu };
        inline constexpr Colour grey             { 0xff808080u };
        inline constexpr Colour darkgrey         { 0xff404040u };
        inline constexpr Colour lightgrey        { 0xffc0c0c0u };
    }

    struct Justification
    {
        enum Flags
        {
            left = 1, right = 2, horizontallyCentred = 4,
            top = 8, bottom = 16, verticallyCentred = 32,
            centred = horizontallyCentred | verticallyCentred,
            centredLeft = left | verticallyCentred,
            centredRight = right | verticallyCentred,
            centredTop = horizontallyCentred | top,
            centredBottom = horizontallyCentred | bottom,
            topLeft = left | top,
            topRight = right | top,
            bottomLeft = left | bottom,
            bottomRight = right | bottom
        };
        int flags = centredLeft;
        constexpr Justification (int f = centredLeft) noexcept : flags (f) {}
        [[nodiscard]] constexpr int getFlags() const noexcept { return flags; }
    };

    struct PathStrokeType
    {
        enum JointStyle { mitered, curved, beveled };
        enum EndCapStyle { butt, square, rounded };
        float thickness = 1.0f;
        JointStyle joint = mitered;
        EndCapStyle cap = butt;
        explicit constexpr PathStrokeType (float t = 1.0f, JointStyle j = mitered, EndCapStyle c = butt) noexcept
            : thickness (t), joint (j), cap (c) {}
    };

    struct FontOptions
    {
        String name;
        float height = 13.0f;
        bool bold = false;
        bool italic = false;

        FontOptions() = default;
        explicit FontOptions (float h) noexcept : height (h) {}
        FontOptions (const String& n, float h, int styleFlags = 0) : name (n), height (h), bold ((styleFlags & 1) != 0), italic ((styleFlags & 2) != 0) {}

        [[nodiscard]] FontOptions withHeight (float h) const { auto f = *this; f.height = h; return f; }
        [[nodiscard]] FontOptions withName (const String& n) const { auto f = *this; f.name = n; return f; }
        [[nodiscard]] FontOptions withStyle (const String& s) const
        {
            auto f = *this;
            f.bold = s.containsIgnoreCase ("bold");
            f.italic = s.containsIgnoreCase ("italic");
            return f;
        }
    };

    class Font
    {
    public:
        enum FontStyleFlags { plain = 0, bold = 1, italic = 2, underlined = 4 };
        Font() = default;
        explicit Font (const FontOptions& o) : opts (o) {}
        explicit Font (float height) : opts (height) {}
        Font (const String& name, float height, int styleFlags = plain) : opts (name, height, styleFlags) {}

        [[nodiscard]] float getHeight() const noexcept { return opts.height; }
        [[nodiscard]] bool isBold() const noexcept     { return opts.bold; }
        [[nodiscard]] bool isItalic() const noexcept   { return opts.italic; }
        [[nodiscard]] Font withHeight (float h) const  { return Font (opts.withHeight (h)); }
        [[nodiscard]] Font boldened() const            { auto o = opts; o.bold = true; return Font (o); }

    private:
        FontOptions opts;
    };

    /** Clean-room Design G1 Image wrapper over tq::ImageBuffer + PNG/JPEG codecs. */
    class Image
    {
    public:
        enum PixelFormat { UnknownFormat = 0, RGB, ARGB, SingleChannel };

        Image() = default;
        Image (PixelFormat, int width, int height, bool clearImage)
            : buffer (std::make_shared<ImageBuffer>())
        {
            if (width > 0 && height > 0)
            {
                buffer->width = width;
                buffer->height = height;
                buffer->rgba.assign (static_cast<size_t> (width) * static_cast<size_t> (height) * 4u, 0);
            }
            (void) clearImage;
        }

        [[nodiscard]] bool isValid() const noexcept { return buffer != nullptr && buffer->isValid(); }
        [[nodiscard]] bool isNull() const noexcept  { return ! isValid(); }
        [[nodiscard]] int getWidth() const noexcept  { return buffer ? buffer->width : 0; }
        [[nodiscard]] int getHeight() const noexcept { return buffer ? buffer->height : 0; }
        [[nodiscard]] Rectangle<int> getBounds() const noexcept { return { 0, 0, getWidth(), getHeight() }; }
        [[nodiscard]] ImageBuffer* rawBuffer() noexcept { return buffer.get(); }
        [[nodiscard]] const ImageBuffer* rawBuffer() const noexcept { return buffer.get(); }

        [[nodiscard]] Colour getPixelAt (int x, int y) const noexcept
        {
            if (! isValid() || x < 0 || y < 0 || x >= buffer->width || y >= buffer->height)
                return Colours::transparentBlack;
            const size_t off = static_cast<size_t> (y * buffer->width + x) * 4u;
            return Colour (buffer->rgba[off], buffer->rgba[off + 1], buffer->rgba[off + 2], buffer->rgba[off + 3]);
        }

        void setPixelAt (int x, int y, Colour c) noexcept
        {
            if (! isValid() || x < 0 || y < 0 || x >= buffer->width || y >= buffer->height)
                return;
            const size_t off = static_cast<size_t> (y * buffer->width + x) * 4u;
            buffer->rgba[off + 0] = c.getRed();
            buffer->rgba[off + 1] = c.getGreen();
            buffer->rgba[off + 2] = c.getBlue();
            buffer->rgba[off + 3] = c.getAlpha();
        }

        static Image loadFromData (const void* data, size_t size)
        {
            if (! data || size == 0) return {};
            const auto span = std::span<const uint8_t> (static_cast<const uint8_t*> (data), size);
            auto decoded = decodePng (span);
            if (! decoded.has_value() || ! decoded->isValid())
                decoded = decodeJpeg (span);
            if (! decoded.has_value() || ! decoded->isValid())
                return {};
            Image img;
            img.buffer = std::make_shared<ImageBuffer> (std::move (*decoded));
            return img;
        }

        static Image loadFromFile (const File& f)
        {
            const auto bytes = f.loadFileAsBytes();
            return loadFromData (bytes.data(), bytes.size());
        }

    private:
        std::shared_ptr<ImageBuffer> buffer;
    };

    /** Clean-room Design G1 Graphics context wrapping tq::Canvas. */
    class Graphics
    {
    public:
        explicit Graphics (Image& img)
            : canvas (img.rawBuffer() ? std::make_unique<Canvas> (*img.rawBuffer()) : nullptr) {}
        explicit Graphics (Canvas& existing) : external (&existing) {}

        void setColour (Colour c)                 { if (auto* g = active()) g->setColour (c); }
        void setOpacity (float alpha)             { if (auto* g = active()) g->setOpacity (alpha); }
        void setGradientFill (const ColourGradient& grad) { if (auto* g = active()) g->setGradient (grad); }
        void setFont (const Font& f)              { currentFont = f; }
        void setFont (float height)               { currentFont = Font (height); }

        void fillAll()                            { if (auto* g = active()) g->fillRect ({ 0.0f, 0.0f, 1e6f, 1e6f }); }
        void fillAll (Colour c)                   { setColour (c); fillAll(); }
        void fillRect (Rectangle<int> r)          { if (auto* g = active()) g->fillRect (r.toFloat()); }
        void fillRect (Rectangle<float> r)        { if (auto* g = active()) g->fillRect (r); }
        void fillRect (int x, int y, int w, int h) { fillRect (Rectangle<float> (static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h))); }
        void fillRect (float x, float y, float w, float h) { fillRect (Rectangle<float> (x, y, w, h)); }
        void fillRoundedRectangle (Rectangle<float> r, float rad) { if (auto* g = active()) g->fillRoundedRectangle (r, rad); }
        void drawRoundedRectangle (Rectangle<float> r, float rad, float t) { if (auto* g = active()) g->drawRoundedRectangle (r, rad, t); }
        void fillEllipse (Rectangle<float> r)     { if (auto* g = active()) g->fillEllipse (r); }
        void drawEllipse (Rectangle<float> r, float t) { if (auto* g = active()) g->drawEllipse (r, t); }
        void drawLine (float x1, float y1, float x2, float y2, float t = 1.0f) { if (auto* g = active()) g->drawLine (x1, y1, x2, y2, t); }
        void drawLine (const Line<float>& l, float t = 1.0f) { drawLine (l.start.x, l.start.y, l.end.x, l.end.y, t); }
        void fillPath (const Path& p)             { if (auto* g = active()) g->fillPath (p); }
        void strokePath (const Path& p, const PathStrokeType& s) { if (auto* g = active()) g->strokePath (p, s.thickness); }

        void saveState()                          { if (auto* g = active()) g->saveState(); }
        void restoreState()                       { if (auto* g = active()) g->restoreState(); }
        void reduceClipRegion (Rectangle<int> r)  { if (auto* g = active()) g->reduceClipRegion (r); }
        void addTransform (const AffineTransform& t) { if (auto* g = active()) g->addTransform (t); }

    private:
        Canvas* active() noexcept { return external ? external : canvas.get(); }
        std::unique_ptr<Canvas> canvas;
        Canvas* external = nullptr;
        Font currentFont;
    };
}
