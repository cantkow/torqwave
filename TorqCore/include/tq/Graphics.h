#pragma once

#include "tq/ImageCodec.h"
#include "tq/Math.h"

#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room 32-bit ARGB colour (0xAARRGGBB). */
    struct Colour
    {
        uint32_t argb = 0xff000000u;

        constexpr Colour() noexcept = default;
        constexpr explicit Colour (uint32_t argbValue) noexcept : argb (argbValue) {}
        constexpr Colour (uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u) noexcept
            : argb ((static_cast<uint32_t> (a) << 24)
                  | (static_cast<uint32_t> (r) << 16)
                  | (static_cast<uint32_t> (g) << 8)
                  | static_cast<uint32_t> (b)) {}

        [[nodiscard]] constexpr uint8_t getAlpha() const noexcept { return static_cast<uint8_t> ((argb >> 24) & 0xffu); }
        [[nodiscard]] constexpr uint8_t getRed() const noexcept   { return static_cast<uint8_t> ((argb >> 16) & 0xffu); }
        [[nodiscard]] constexpr uint8_t getGreen() const noexcept { return static_cast<uint8_t> ((argb >> 8) & 0xffu); }
        [[nodiscard]] constexpr uint8_t getBlue() const noexcept  { return static_cast<uint8_t> (argb & 0xffu); }
        [[nodiscard]] constexpr float getFloatAlpha() const noexcept { return getAlpha() / 255.0f; }

        [[nodiscard]] constexpr Colour withAlpha (float a) const noexcept
        {
            const uint8_t ua = static_cast<uint8_t> (clamp (0, 255, static_cast<int> (a * 255.0f + 0.5f)));
            return Colour ((argb & 0x00ffffffu) | (static_cast<uint32_t> (ua) << 24));
        }

        [[nodiscard]] constexpr Colour withMultipliedAlpha (float factor) const noexcept
        {
            return withAlpha (getFloatAlpha() * factor);
        }

        [[nodiscard]] Colour interpolatedWith (Colour other, float t) const noexcept
        {
            const float u = clamp (0.0f, 1.0f, t);
            auto lerp8 = [u] (uint8_t a, uint8_t b) noexcept -> uint8_t {
                return static_cast<uint8_t> (clamp (0, 255, roundToInt (a + (b - a) * u)));
            };
            return Colour (lerp8 (getRed(), other.getRed()),
                           lerp8 (getGreen(), other.getGreen()),
                           lerp8 (getBlue(), other.getBlue()),
                           lerp8 (getAlpha(), other.getAlpha()));
        }

        constexpr bool operator== (const Colour&) const noexcept = default;
    };

    template <typename T>
    struct Point
    {
        T x {}, y {};
        constexpr Point() noexcept = default;
        constexpr Point (T px, T py) noexcept : x (px), y (py) {}
        constexpr Point operator+ (Point o) const noexcept { return { x + o.x, y + o.y }; }
        constexpr Point operator- (Point o) const noexcept { return { x - o.x, y - o.y }; }
        constexpr Point operator* (T s) const noexcept     { return { x * s, y * s }; }
        constexpr bool operator== (const Point&) const noexcept = default;
    };

    template <typename T>
    struct Rect
    {
        T x {}, y {}, w {}, h {};
        constexpr Rect() noexcept = default;
        constexpr Rect (T rx, T ry, T rw, T rh) noexcept : x (rx), y (ry), w (rw), h (rh) {}

        [[nodiscard]] constexpr T getX() const noexcept      { return x; }
        [[nodiscard]] constexpr T getY() const noexcept      { return y; }
        [[nodiscard]] constexpr T getWidth() const noexcept  { return w; }
        [[nodiscard]] constexpr T getHeight() const noexcept { return h; }
        [[nodiscard]] constexpr T getRight() const noexcept  { return x + w; }
        [[nodiscard]] constexpr T getBottom() const noexcept { return y + h; }
        [[nodiscard]] constexpr bool isEmpty() const noexcept { return w <= T (0) || h <= T (0); }
        [[nodiscard]] constexpr bool contains (T px, T py) const noexcept { return px >= x && py >= y && px < x + w && py < y + h; }
        [[nodiscard]] constexpr Rect reduced (T dx, T dy) const noexcept { return { x + dx, y + dy, max (T (0), w - dx * 2), max (T (0), h - dy * 2) }; }
        [[nodiscard]] constexpr Rect reduced (T d) const noexcept { return reduced (d, d); }

        [[nodiscard]] constexpr Rect getIntersection (Rect o) const noexcept
        {
            const T nx = max (x, o.x);
            const T ny = max (y, o.y);
            const T nr = min (getRight(), o.getRight());
            const T nb = min (getBottom(), o.getBottom());
            return { nx, ny, max (T (0), nr - nx), max (T (0), nb - ny) };
        }

        [[nodiscard]] constexpr Rect<float> toFloat() const noexcept
        {
            return { static_cast<float> (x), static_cast<float> (y),
                     static_cast<float> (w), static_cast<float> (h) };
        }

        [[nodiscard]] constexpr Rect<int> toNearestInt() const noexcept
        {
            return { roundToInt (static_cast<float> (x)), roundToInt (static_cast<float> (y)),
                     roundToInt (static_cast<float> (w)), roundToInt (static_cast<float> (h)) };
        }

        constexpr bool operator== (const Rect&) const noexcept = default;
    };

    struct AffineTransform
    {
        float m00 = 1.0f, m01 = 0.0f, m02 = 0.0f;
        float m10 = 0.0f, m11 = 1.0f, m12 = 0.0f;

        [[nodiscard]] static constexpr AffineTransform translation (float dx, float dy) noexcept
        {
            return { 1.0f, 0.0f, dx, 0.0f, 1.0f, dy };
        }

        [[nodiscard]] static constexpr AffineTransform scale (float sx, float sy) noexcept
        {
            return { sx, 0.0f, 0.0f, 0.0f, sy, 0.0f };
        }

        [[nodiscard]] static AffineTransform rotation (float radians) noexcept
        {
            const float c = std::cos (radians), s = std::sin (radians);
            return { c, -s, 0.0f, s, c, 0.0f };
        }

        [[nodiscard]] constexpr Point<float> transformPoint (Point<float> p) const noexcept
        {
            return { m00 * p.x + m01 * p.y + m02, m10 * p.x + m11 * p.y + m12 };
        }

        [[nodiscard]] constexpr AffineTransform followedBy (const AffineTransform& o) const noexcept
        {
            return {
                o.m00 * m00 + o.m01 * m10,
                o.m00 * m01 + o.m01 * m11,
                o.m00 * m02 + o.m01 * m12 + o.m02,
                o.m10 * m00 + o.m11 * m10,
                o.m10 * m01 + o.m11 * m11,
                o.m10 * m02 + o.m11 * m12 + o.m12
            };
        }
    };

    //==========================================================================
    /** Clean-room 2D vector path (polylines, quadratic & cubic Beziers, rounded rects, ellipses). */
    class Path
    {
    public:
        enum class Cmd : uint8_t { moveTo, lineTo, quadTo, cubicTo, close };

        struct Segment
        {
            Cmd cmd;
            Point<float> p1, p2, p3;
        };

        void clear() noexcept { segs.clear(); }
        [[nodiscard]] bool isEmpty() const noexcept { return segs.empty(); }

        void startNewSubPath (float x, float y) { segs.push_back ({ Cmd::moveTo, { x, y }, {}, {} }); }
        void lineTo (float x, float y)          { segs.push_back ({ Cmd::lineTo, { x, y }, {}, {} }); }
        void quadraticTo (float cx, float cy, float x, float y)
        {
            segs.push_back ({ Cmd::quadTo, { cx, cy }, { x, y }, {} });
        }
        void cubicTo (float c1x, float c1y, float c2x, float c2y, float x, float y)
        {
            segs.push_back ({ Cmd::cubicTo, { c1x, c1y }, { c2x, c2y }, { x, y } });
        }
        void closeSubPath() { segs.push_back ({ Cmd::close, {}, {}, {} }); }

        void addRectangle (Rect<float> r);
        void addRoundedRectangle (Rect<float> r, float cornerRadius);
        void addEllipse (Rect<float> r);

        [[nodiscard]] const std::vector<Segment>& segments() const noexcept { return segs; }

    private:
        std::vector<Segment> segs;
    };

    struct ColourGradient
    {
        struct Stop { float pos; Colour colour; };
        Point<float> p1, p2;
        bool isRadial = false;
        std::vector<Stop> stops;

        [[nodiscard]] Colour sampleAt (float t) const noexcept;
    };

    class FontFace;

    //==========================================================================
    /** Design G1 unified clean-room 2D software renderer (analytic AA, subpixel path fill/stroke,
        gradients, clipping stack, bilinear image blitting, and TrueType glyph rendering). */
    class Canvas
    {
    public:
        explicit Canvas (ImageBuffer& target);

        void saveState();
        void restoreState();
        void reduceClipRegion (Rect<int> rect);
        void addTransform (const AffineTransform& t);

        void setColour (Colour c) noexcept;
        void setGradient (ColourGradient grad);
        void setOpacity (float alpha) noexcept;

        void fillAll (Colour c);
        void fillRect (Rect<float> r);
        void drawRect (Rect<float> r, float lineThickness = 1.0f);
        void fillRoundedRectangle (Rect<float> r, float cornerRadius);
        void drawRoundedRectangle (Rect<float> r, float cornerRadius, float lineThickness = 1.0f);
        void fillEllipse (Rect<float> r);
        void drawEllipse (Rect<float> r, float lineThickness = 1.0f);

        void drawLine (float x1, float y1, float x2, float y2, float thickness = 1.0f);
        void drawHorizontalLine (int y, float left, float right);
        void drawVerticalLine (int x, float top, float bottom);

        void fillPath (const Path& path);
        void strokePath (const Path& path, float thickness = 1.0f);

        void drawImage (const ImageBuffer& src, Rect<float> destRect);
        void drawText (const FontFace& font, float fontSizePx, std::string_view utf8,
                       float baselineX, float baselineY);

        [[nodiscard]] ImageBuffer& target() noexcept { return img; }

    private:
        struct State
        {
            Colour colour { 0xffffffffu };
            bool useGradient = false;
            ColourGradient gradient;
            float opacity = 1.0f;
            Rect<int> clip;
            AffineTransform transform;
        };

        ImageBuffer& img;
        State state;
        std::vector<State> stack;

        void blendPixel (int x, int y, Colour src, uint8_t coverage) noexcept;
        Colour evalBrushAt (float x, float y) const noexcept;
        void rasterizePolygons (const std::vector<std::vector<Point<float>>>& polys);
    };
}
