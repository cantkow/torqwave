#pragma once

#include "tq/ImageCodec.h"
#include "tq/Math.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace tq
{
    struct PixelARGB
    {
        uint8_t r = 0, g = 0, b = 0, a = 0;
        constexpr PixelARGB() noexcept = default;
        constexpr PixelARGB (uint8_t a_, uint8_t r_, uint8_t g_, uint8_t b_) noexcept : r (r_), g (g_), b (b_), a (a_) {}
        [[nodiscard]] constexpr uint8_t getAlpha() const noexcept { return a; }
        [[nodiscard]] constexpr uint8_t getRed() const noexcept   { return r; }
        [[nodiscard]] constexpr uint8_t getGreen() const noexcept { return g; }
        [[nodiscard]] constexpr uint8_t getBlue() const noexcept  { return b; }
        void setARGB (uint8_t a_, uint8_t r_, uint8_t g_, uint8_t b_) noexcept { a = a_; r = r_; g = g_; b = b_; }
    };

    /** Clean-room 32-bit ARGB colour (0xAARRGGBB). */
    struct Colour
    {
        uint32_t argb = 0x00000000u;

        constexpr Colour() noexcept = default;
        constexpr explicit Colour (uint32_t argbValue) noexcept : argb (argbValue) {}
        constexpr Colour (PixelARGB p) noexcept : Colour (p.r, p.g, p.b, p.a) {}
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

        [[nodiscard]] constexpr bool isTransparent() const noexcept { return getAlpha() == 0; }
        [[nodiscard]] constexpr bool isOpaque() const noexcept      { return getAlpha() == 255; }

        [[nodiscard]] Colour brighter (float amount = 0.4f) const noexcept
        {
            const float a = clamp (0.0f, 1.0f, 1.0f / (1.0f + max (0.0f, amount)));
            auto up = [a] (uint8_t c) noexcept -> uint8_t {
                return static_cast<uint8_t> (clamp (0, 255, roundToInt (255.0f - (255.0f - c) * a)));
            };
            return Colour (up (getRed()), up (getGreen()), up (getBlue()), getAlpha());
        }

        [[nodiscard]] Colour darker (float amount = 0.4f) const noexcept
        {
            const float a = clamp (0.0f, 1.0f, 1.0f / (1.0f + max (0.0f, amount)));
            auto dn = [a] (uint8_t c) noexcept -> uint8_t {
                return static_cast<uint8_t> (clamp (0, 255, roundToInt (c * a)));
            };
            return Colour (dn (getRed()), dn (getGreen()), dn (getBlue()), getAlpha());
        }

        [[nodiscard]] Colour contrasting (float amount = 1.0f) const noexcept
        {
            const float lum = (0.299f * getRed() + 0.587f * getGreen() + 0.114f * getBlue()) / 255.0f;
            return interpolatedWith (lum > 0.5f ? Colour (0xff000000u) : Colour (0xffffffffu), clamp (0.0f, 1.0f, amount));
        }

        [[nodiscard]] std::string toString() const
        {
            static constexpr char kHex[] = "0123456789abcdef";
            std::string s (8, '0');
            for (int i = 0; i < 8; ++i) s[static_cast<size_t> (7 - i)] = kHex[(argb >> (i * 4)) & 0xfu];
            return s;
        }
        [[nodiscard]] std::string toDisplayString (bool includeAlphaValue) const
        {
            const std::string full = toString();
            return includeAlphaValue ? full : full.substr (2);
        }
        [[nodiscard]] constexpr float getBrightness() const noexcept
        {
            return static_cast<float> (max (getRed(), max (getGreen(), getBlue()))) / 255.0f;
        }
        [[nodiscard]] Colour overlaidWith (Colour src) const noexcept
        {
            const float sa = src.getFloatAlpha();
            if (sa <= 0.0f) return *this;
            if (sa >= 1.0f) return src;
            const float da = getFloatAlpha();
            const float oa = sa + da * (1.0f - sa);
            if (oa <= 0.0f) return Colour (0u);
            auto blend = [sa, da, oa] (uint8_t sc, uint8_t dc) noexcept -> uint8_t {
                const float v = (sc * sa + dc * da * (1.0f - sa)) / oa;
                return static_cast<uint8_t> (clamp (0, 255, roundToInt (v)));
            };
            return Colour (blend (src.getRed(), getRed()),
                           blend (src.getGreen(), getGreen()),
                           blend (src.getBlue(), getBlue()),
                           static_cast<uint8_t> (clamp (0, 255, roundToInt (oa * 255.0f))));
        }

        [[nodiscard]] static Colour fromString (std::string_view hex) noexcept
        {
            uint32_t v = 0;
            for (char c : hex)
            {
                uint32_t d = 0;
                if (c >= '0' && c <= '9') d = static_cast<uint32_t> (c - '0');
                else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t> (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t> (c - 'A' + 10);
                else continue;
                v = (v << 4) | d;
            }
            return Colour (v);
        }
        template <typename S, typename = decltype (std::declval<const S&>().view())>
        [[nodiscard]] static Colour fromString (const S& s) noexcept
        {
            return fromString (std::string_view (s.view()));
        }

        [[nodiscard]] constexpr Colour withAlpha (float a) const noexcept
        {
            const uint8_t ua = static_cast<uint8_t> (clamp (0, 255, static_cast<int> (a * 255.0f + 0.5f)));
            return Colour ((argb & 0x00ffffffu) | (static_cast<uint32_t> (ua) << 24));
        }

        [[nodiscard]] constexpr Colour withMultipliedAlpha (float factor) const noexcept
        {
            return withAlpha (getFloatAlpha() * factor);
        }

        [[nodiscard]] constexpr Colour withMultipliedBrightness (float factor) const noexcept
        {
            const float f = max (0.0f, factor);
            return Colour (static_cast<uint8_t> (clamp (0, 255, static_cast<int> (getRed() * f + 0.5f))),
                           static_cast<uint8_t> (clamp (0, 255, static_cast<int> (getGreen() * f + 0.5f))),
                           static_cast<uint8_t> (clamp (0, 255, static_cast<int> (getBlue() * f + 0.5f))),
                           getAlpha());
        }

        [[nodiscard]] constexpr PixelARGB getPixelARGB() const noexcept
        {
            return PixelARGB (getAlpha(), getRed(), getGreen(), getBlue());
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

        [[nodiscard]] static Colour fromHSV (float hue, float saturation, float brightness, float alpha) noexcept
        {
            const float h = hue - std::floor (hue);
            const float s = clamp (0.0f, 1.0f, saturation);
            const float v = clamp (0.0f, 1.0f, brightness);
            const float a = clamp (0.0f, 1.0f, alpha);
            float r = v, g = v, b = v;
            if (s > 0.0f)
            {
                const float sector = h * 6.0f;
                const int idx = static_cast<int> (std::floor (sector)) % 6;
                const float f = sector - std::floor (sector);
                const float p = v * (1.0f - s);
                const float q = v * (1.0f - s * f);
                const float t = v * (1.0f - s * (1.0f - f));
                switch (idx)
                {
                    case 0: r = v; g = t; b = p; break;
                    case 1: r = q; g = v; b = p; break;
                    case 2: r = p; g = v; b = t; break;
                    case 3: r = p; g = q; b = v; break;
                    case 4: r = t; g = p; b = v; break;
                    default: r = v; g = p; b = q; break;
                }
            }
            return Colour (static_cast<uint8_t> (clamp (0, 255, static_cast<int> (r * 255.0f + 0.5f))),
                           static_cast<uint8_t> (clamp (0, 255, static_cast<int> (g * 255.0f + 0.5f))),
                           static_cast<uint8_t> (clamp (0, 255, static_cast<int> (b * 255.0f + 0.5f))),
                           static_cast<uint8_t> (clamp (0, 255, static_cast<int> (a * 255.0f + 0.5f))));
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
        constexpr Point operator/ (T s) const noexcept     { return { x / s, y / s }; }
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

        [[nodiscard]] static constexpr AffineTransform scale (float factor) noexcept
        {
            return { factor, 0.0f, 0.0f, 0.0f, factor, 0.0f };
        }

        [[nodiscard]] static AffineTransform rotation (float radians) noexcept
        {
            const float c = std::cos (radians), s = std::sin (radians);
            return { c, -s, 0.0f, s, c, 0.0f };
        }

        [[nodiscard]] static AffineTransform rotation (float radians, float pivotX, float pivotY) noexcept
        {
            return translation (-pivotX, -pivotY).followedBy (rotation (radians)).followedBy (translation (pivotX, pivotY));
        }

        [[nodiscard]] constexpr Point<float> transformPoint (Point<float> p) const noexcept
        {
            return { m00 * p.x + m01 * p.y + m02, m10 * p.x + m11 * p.y + m12 };
        }

        [[nodiscard]] constexpr AffineTransform translated (float dx, float dy) const noexcept
        {
            return followedBy (translation (dx, dy));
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

        [[nodiscard]] constexpr bool isIdentity() const noexcept
        {
            return m00 == 1.0f && m01 == 0.0f && m02 == 0.0f
                && m10 == 0.0f && m11 == 1.0f && m12 == 0.0f;
        }

        [[nodiscard]] AffineTransform inverted() const noexcept
        {
            const float det = m00 * m11 - m01 * m10;
            if (std::abs (det) < 1.0e-12f)
                return {};
            const float inv = 1.0f / det;
            const float im00 =  m11 * inv;
            const float im01 = -m01 * inv;
            const float im10 = -m10 * inv;
            const float im11 =  m00 * inv;
            return {
                im00, im01, -(im00 * m02 + im01 * m12),
                im10, im11, -(im10 * m02 + im11 * m12)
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
        void startNewSubPath (Point<float> p)   { startNewSubPath (p.x, p.y); }
        void lineTo (float x, float y)          { segs.push_back ({ Cmd::lineTo, { x, y }, {}, {} }); }
        void lineTo (Point<float> p)            { lineTo (p.x, p.y); }
        void quadraticTo (float cx, float cy, float x, float y)
        {
            segs.push_back ({ Cmd::quadTo, { cx, cy }, { x, y }, {} });
        }
        void quadraticTo (Point<float> c, Point<float> p) { quadraticTo (c.x, c.y, p.x, p.y); }
        void cubicTo (float c1x, float c1y, float c2x, float c2y, float x, float y)
        {
            segs.push_back ({ Cmd::cubicTo, { c1x, c1y }, { c2x, c2y }, { x, y } });
        }
        void cubicTo (Point<float> c1, Point<float> c2, Point<float> p) { cubicTo (c1.x, c1.y, c2.x, c2.y, p.x, p.y); }
        void closeSubPath() { segs.push_back ({ Cmd::close, {}, {}, {} }); }

        void addRectangle (Rect<float> r);
        void addRectangle (float x, float y, float w, float h) { addRectangle ({ x, y, w, h }); }
        void addRoundedRectangle (Rect<float> r, float cornerRadius);
        void addRoundedRectangle (float x, float y, float w, float h, float r) { addRoundedRectangle ({ x, y, w, h }, r); }
        void addEllipse (Rect<float> r);
        void addEllipse (float x, float y, float w, float h) { addEllipse ({ x, y, w, h }); }
        void addTriangle (float x1, float y1, float x2, float y2, float x3, float y3)
        {
            startNewSubPath (x1, y1); lineTo (x2, y2); lineTo (x3, y3); closeSubPath();
        }
        void addTriangle (Point<float> a, Point<float> b, Point<float> c) { addTriangle (a.x, a.y, b.x, b.y, c.x, c.y); }
        void addCentredArc (float cx, float cy, float rx, float ry, float rot, float fromAngle, float toAngle, bool startAsNewSubPath = false)
        {
            constexpr int steps = 24;
            const float ca = std::cos (rot), sa = std::sin (rot);
            for (int i = 0; i <= steps; ++i)
            {
                const float ang = fromAngle + (toAngle - fromAngle) * (static_cast<float> (i) / steps);
                const float lx = std::sin (ang) * rx;
                const float ly = -std::cos (ang) * ry;
                const float px = cx + lx * ca - ly * sa;
                const float py = cy + lx * sa + ly * ca;
                if (i == 0 && (startAsNewSubPath || segs.empty())) startNewSubPath (px, py);
                else lineTo (px, py);
            }
        }
        void addPieSegment (float x, float y, float w, float h, float fromAngle, float toAngle, float innerFrac)
        {
            const float cx = x + w * 0.5f, cy = y + h * 0.5f;
            const float rx = w * 0.5f, ry = h * 0.5f;
            addCentredArc (cx, cy, rx, ry, 0.0f, fromAngle, toAngle, true);
            if (innerFrac > 0.001f)
                addCentredArc (cx, cy, rx * innerFrac, ry * innerFrac, 0.0f, toAngle, fromAngle, false);
            else
                lineTo (cx, cy);
            closeSubPath();
        }
        void addPieSegment (Rect<float> r, float fromAngle, float toAngle, float innerFrac)
        {
            addPieSegment (r.x, r.y, r.w, r.h, fromAngle, toAngle, innerFrac);
        }
        void applyTransform (const AffineTransform& t) noexcept
        {
            for (auto& s : segs)
            {
                s.p1 = t.transformPoint (s.p1);
                s.p2 = t.transformPoint (s.p2);
                s.p3 = t.transformPoint (s.p3);
            }
        }
        void addPath (const Path& other, const AffineTransform& t = {})
        {
            for (auto s : other.segs)
            {
                s.p1 = t.transformPoint (s.p1);
                s.p2 = t.transformPoint (s.p2);
                s.p3 = t.transformPoint (s.p3);
                segs.push_back (s);
            }
        }
        void addPolygon (Point<float> centre, int numSides, float radius, float startAngle = 0.0f)
        {
            if (numSides < 3) return;
            for (int i = 0; i < numSides; ++i)
            {
                const float ang = startAngle + (static_cast<float> (i) * static_cast<float> (twoPi)) / static_cast<float> (numSides);
                const float x = centre.x + radius * std::sin (ang);
                const float y = centre.y - radius * std::cos (ang);
                if (i == 0) startNewSubPath (x, y);
                else lineTo (x, y);
            }
            closeSubPath();
        }
        void addStar (Point<float> centre, int numPoints, float innerRadius, float outerRadius, float startAngle = 0.0f)
        {
            if (numPoints < 2) return;
            const int total = numPoints * 2;
            for (int i = 0; i < total; ++i)
            {
                const float r = (i % 2 == 0) ? outerRadius : innerRadius;
                const float ang = startAngle + (static_cast<float> (i) * static_cast<float> (twoPi)) / static_cast<float> (total);
                const float x = centre.x + r * std::sin (ang);
                const float y = centre.y - r * std::cos (ang);
                if (i == 0) startNewSubPath (x, y);
                else lineTo (x, y);
            }
            closeSubPath();
        }
        void setUsingNonZeroWinding (bool useNonZero) noexcept { nonZeroWinding = useNonZero; }
        [[nodiscard]] bool isUsingNonZeroWinding() const noexcept { return nonZeroWinding; }
        [[nodiscard]] Point<float> getCurrentPosition() const noexcept
        {
            for (auto it = segs.rbegin(); it != segs.rend(); ++it)
            {
                if (it->cmd == Cmd::moveTo || it->cmd == Cmd::lineTo) return it->p1;
                if (it->cmd == Cmd::quadTo) return it->p2;
                if (it->cmd == Cmd::cubicTo) return it->p3;
            }
            return {};
        }
        [[nodiscard]] Rect<float> getBounds() const noexcept
        {
            bool any = false;
            float minX = 0, minY = 0, maxX = 0, maxY = 0;
            auto addPt = [&] (Point<float> p) {
                if (! any) { minX = maxX = p.x; minY = maxY = p.y; any = true; }
                else { minX = min (minX, p.x); maxX = max (maxX, p.x); minY = min (minY, p.y); maxY = max (maxY, p.y); }
            };
            for (const auto& s : segs)
            {
                if (s.cmd == Cmd::moveTo || s.cmd == Cmd::lineTo) addPt (s.p1);
                else if (s.cmd == Cmd::quadTo) { addPt (s.p1); addPt (s.p2); }
                else if (s.cmd == Cmd::cubicTo) { addPt (s.p1); addPt (s.p2); addPt (s.p3); }
            }
            return any ? Rect<float> { minX, minY, maxX - minX, maxY - minY } : Rect<float> {};
        }

        [[nodiscard]] const std::vector<Segment>& segments() const noexcept { return segs; }

    private:
        std::vector<Segment> segs;
        bool nonZeroWinding = true;
    };

    struct ColourGradient
    {
        struct Stop { float pos; Colour colour; };
        Point<float> p1, p2;
        bool isRadial = false;
        std::vector<Stop> stops;

        ColourGradient() = default;
        ColourGradient (Colour c1, float x1, float y1, Colour c2, float x2, float y2, bool radial = false)
            : p1 (x1, y1), p2 (x2, y2), isRadial (radial), stops { { 0.0f, c1 }, { 1.0f, c2 } } {}
        ColourGradient (Colour c1, Point<float> pt1, Colour c2, Point<float> pt2, bool radial = false)
            : p1 (pt1), p2 (pt2), isRadial (radial), stops { { 0.0f, c1 }, { 1.0f, c2 } } {}

        static ColourGradient horizontal (Colour c1, float x1, Colour c2, float x2)
        {
            return ColourGradient (c1, x1, 0.0f, c2, x2, 0.0f, false);
        }
        static ColourGradient vertical (Colour c1, float y1, Colour c2, float y2)
        {
            return ColourGradient (c1, 0.0f, y1, c2, 0.0f, y2, false);
        }

        int addColour (double proportionAlongGradient, Colour colour)
        {
            const float p = clamp (0.0f, 1.0f, static_cast<float> (proportionAlongGradient));
            auto it = stops.begin();
            while (it != stops.end() && it->pos < p) ++it;
            const int idx = static_cast<int> (it - stops.begin());
            stops.insert (it, { p, colour });
            return idx;
        }

        [[nodiscard]] Colour sampleAt (float t) const noexcept;
        [[nodiscard]] Colour getColourAtPosition (double pos) const noexcept { return sampleAt (static_cast<float> (pos)); }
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
        void reduceClipRegion (const Path& path, const AffineTransform& extra = {});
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
        void compositeLayer (const ImageBuffer& layer, int dstX, int dstY, float layerOpacity);
        void drawText (const FontFace& font, float fontSizePx, std::string_view utf8,
                       float baselineX, float baselineY);
        void blitAlphaMask (int dstX, int dstY, int maskW, int maskH, const uint8_t* alphaMask) noexcept;

        [[nodiscard]] bool clipIntersects (Rect<int> localRect) const noexcept;
        [[nodiscard]] Rect<int> clipBounds() const noexcept { return state.clip; }
        [[nodiscard]] const AffineTransform& currentTransform() const noexcept { return state.transform; }
        [[nodiscard]] float currentOpacity() const noexcept { return state.opacity; }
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
            std::shared_ptr<ImageBuffer> clipMask;
            Rect<int> clipMaskBounds;
        };

        ImageBuffer& img;
        State state;
        std::vector<State> stack;

        void blendPixel (int x, int y, Colour src, uint8_t coverage) noexcept;
        Colour evalBrushAt (float x, float y) const noexcept;
        void rasterizePolygons (const std::vector<std::vector<Point<float>>>& polys, bool nonZeroWinding = true);
    };
}
