#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqIo.h"
#include "torq/TorqAudio.h"
#include "tq/Font.h"
#include "tq/Graphics.h"
#include "tq/ImageCodec.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace torq
{
    using tq::AffineTransform;
    using tq::Colour;
    using tq::ColourGradient;
    using tq::Path;

    //==========================================================================
    // Point, Rectangle, Line
    template <typename T>
    struct Point
    {
        T x {};
        T y {};

        constexpr Point() noexcept = default;
        constexpr Point (T px, T py) noexcept : x (px), y (py) {}
        constexpr Point (const tq::Point<T>& p) noexcept : x (p.x), y (p.y) {}
        operator tq::Point<T>() const noexcept { return { x, y }; }

        [[nodiscard]] constexpr T getX() const noexcept { return x; }
        [[nodiscard]] constexpr T getY() const noexcept { return y; }
        [[nodiscard]] constexpr Point withX (T nx) const noexcept { return { nx, y }; }
        [[nodiscard]] constexpr Point withY (T ny) const noexcept { return { x, ny }; }
        [[nodiscard]] constexpr Point translated (T dx, T dy) const noexcept { return { x + dx, y + dy }; }
        [[nodiscard]] constexpr Point<float> toFloat() const noexcept { return { static_cast<float> (x), static_cast<float> (y) }; }
        [[nodiscard]] constexpr Point<int> toInt() const noexcept { return { static_cast<int> (x), static_cast<int> (y) }; }
        [[nodiscard]] constexpr Point<int> roundToInt() const noexcept { return { torq::roundToInt (x), torq::roundToInt (y) }; }
        [[nodiscard]] float getDistanceFrom (Point o) const noexcept
        {
            return std::hypot (static_cast<float> (x - o.x), static_cast<float> (y - o.y));
        }
        [[nodiscard]] Point operator+ (Point o) const noexcept { return { x + o.x, y + o.y }; }
        [[nodiscard]] Point operator- (Point o) const noexcept { return { x - o.x, y - o.y }; }
        [[nodiscard]] Point operator* (T s) const noexcept { return { x * s, y * s }; }
        bool operator== (const Point& o) const noexcept { return x == o.x && y == o.y; }
        bool operator!= (const Point& o) const noexcept { return ! (*this == o); }
    };

    template <typename T>
    class Rectangle
    {
    public:
        constexpr Rectangle() noexcept = default;
        constexpr Rectangle (T x_, T y_, T w_, T h_) noexcept : rx (x_), ry (y_), rw (w_), rh (h_) {}
        constexpr Rectangle (T w_, T h_) noexcept : rx (0), ry (0), rw (w_), rh (h_) {}
        constexpr Rectangle (Point<T> a, Point<T> b) noexcept
            : rx (jmin (a.x, b.x)), ry (jmin (a.y, b.y)),
              rw (jmax (a.x, b.x) - rx), rh (jmax (a.y, b.y) - ry) {}
        constexpr Rectangle (const tq::Rect<T>& r) noexcept : rx (r.x), ry (r.y), rw (r.w), rh (r.h) {}
        operator tq::Rect<T>() const noexcept { return { rx, ry, rw, rh }; }

        static constexpr Rectangle leftTopRightBottom (T l, T t, T r, T b) noexcept { return { l, t, r - l, b - t }; }

        [[nodiscard]] constexpr bool isEmpty() const noexcept { return rw <= 0 || rh <= 0; }
        [[nodiscard]] constexpr T getX() const noexcept { return rx; }
        [[nodiscard]] constexpr T getY() const noexcept { return ry; }
        [[nodiscard]] constexpr T getWidth() const noexcept { return rw; }
        [[nodiscard]] constexpr T getHeight() const noexcept { return rh; }
        [[nodiscard]] constexpr T getRight() const noexcept { return rx + rw; }
        [[nodiscard]] constexpr T getBottom() const noexcept { return ry + rh; }
        [[nodiscard]] constexpr T getCentreX() const noexcept { return rx + rw / 2; }
        [[nodiscard]] constexpr T getCentreY() const noexcept { return ry + rh / 2; }
        [[nodiscard]] constexpr Point<T> getCentre() const noexcept { return { getCentreX(), getCentreY() }; }
        [[nodiscard]] constexpr Point<T> getPosition() const noexcept { return { rx, ry }; }
        [[nodiscard]] constexpr Point<T> getTopLeft() const noexcept { return { rx, ry }; }
        [[nodiscard]] constexpr Point<T> getTopRight() const noexcept { return { rx + rw, ry }; }
        [[nodiscard]] constexpr Point<T> getBottomLeft() const noexcept { return { rx, ry + rh }; }
        [[nodiscard]] constexpr Point<T> getBottomRight() const noexcept { return { rx + rw, ry + rh }; }

        void setX (T v) noexcept { rx = v; }
        void setY (T v) noexcept { ry = v; }
        void setWidth (T v) noexcept { rw = v; }
        void setHeight (T v) noexcept { rh = v; }
        void setPosition (T x_, T y_) noexcept { rx = x_; ry = y_; }
        void setPosition (Point<T> p) noexcept { rx = p.x; ry = p.y; }
        void setSize (T w_, T h_) noexcept { rw = w_; rh = h_; }
        void setCentre (T cx, T cy) noexcept { rx = cx - rw / 2; ry = cy - rh / 2; }
        void setCentre (Point<T> p) noexcept { setCentre (p.x, p.y); }
        void translate (T dx, T dy) noexcept { rx += dx; ry += dy; }
        void reduce (T dx, T dy) noexcept { rx += dx; ry += dy; rw = jmax<T> (0, rw - dx * 2); rh = jmax<T> (0, rh - dy * 2); }
        void expand (T dx, T dy) noexcept { rx -= dx; ry -= dy; rw += dx * 2; rh += dy * 2; }

        [[nodiscard]] constexpr Rectangle withX (T v) const noexcept { return { v, ry, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withY (T v) const noexcept { return { rx, v, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withRightX (T r) const noexcept { return { r - rw, ry, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withBottomY (T b) const noexcept { return { rx, b - rh, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withPosition (T x_, T y_) const noexcept { return { x_, y_, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withPosition (Point<T> p) const noexcept { return { p.x, p.y, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withZeroOrigin() const noexcept { return { 0, 0, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withWidth (T w_) const noexcept { return { rx, ry, w_, rh }; }
        [[nodiscard]] constexpr Rectangle withHeight (T h_) const noexcept { return { rx, ry, rw, h_ }; }
        [[nodiscard]] constexpr Rectangle withSize (T w_, T h_) const noexcept { return { rx, ry, w_, h_ }; }
        [[nodiscard]] constexpr Rectangle withSizeKeepingCentre (T w_, T h_) const noexcept
        {
            return { rx + (rw - w_) / 2, ry + (rh - h_) / 2, w_, h_ };
        }
        [[nodiscard]] constexpr Rectangle withCentre (Point<T> c) const noexcept { return { c.x - rw / 2, c.y - rh / 2, rw, rh }; }
        [[nodiscard]] constexpr Rectangle withLeft (T l) const noexcept { return { l, ry, jmax<T> (0, (rx + rw) - l), rh }; }
        [[nodiscard]] constexpr Rectangle withTop (T t) const noexcept { return { rx, t, rw, jmax<T> (0, (ry + rh) - t) }; }
        [[nodiscard]] constexpr Rectangle withRight (T r) const noexcept { return { rx, ry, jmax<T> (0, r - rx), rh }; }
        [[nodiscard]] constexpr Rectangle withBottom (T b) const noexcept { return { rx, ry, rw, jmax<T> (0, b - ry) }; }
        [[nodiscard]] constexpr Rectangle withTrimmedLeft (T a) const noexcept { return { rx + a, ry, jmax<T> (0, rw - a), rh }; }
        [[nodiscard]] constexpr Rectangle withTrimmedRight (T a) const noexcept { return { rx, ry, jmax<T> (0, rw - a), rh }; }
        [[nodiscard]] constexpr Rectangle withTrimmedTop (T a) const noexcept { return { rx, ry + a, rw, jmax<T> (0, rh - a) }; }
        [[nodiscard]] constexpr Rectangle withTrimmedBottom (T a) const noexcept { return { rx, ry, rw, jmax<T> (0, rh - a) }; }
        [[nodiscard]] constexpr Rectangle translated (T dx, T dy) const noexcept { return { rx + dx, ry + dy, rw, rh }; }
        [[nodiscard]] constexpr Rectangle reduced (T dx, T dy) const noexcept { auto r = *this; r.reduce (dx, dy); return r; }
        [[nodiscard]] constexpr Rectangle reduced (T d) const noexcept { return reduced (d, d); }
        [[nodiscard]] constexpr Rectangle expanded (T dx, T dy) const noexcept { auto r = *this; r.expand (dx, dy); return r; }
        [[nodiscard]] constexpr Rectangle expanded (T d) const noexcept { return expanded (d, d); }

        Rectangle removeFromTop (T amount) noexcept
        {
            const T take = jmin (amount, rh);
            Rectangle r { rx, ry, rw, take };
            ry += take; rh -= take;
            return r;
        }
        Rectangle removeFromBottom (T amount) noexcept
        {
            const T take = jmin (amount, rh);
            rh -= take;
            return { rx, ry + rh, rw, take };
        }
        Rectangle removeFromLeft (T amount) noexcept
        {
            const T take = jmin (amount, rw);
            Rectangle r { rx, ry, take, rh };
            rx += take; rw -= take;
            return r;
        }
        Rectangle removeFromRight (T amount) noexcept
        {
            const T take = jmin (amount, rw);
            rw -= take;
            return { rx + rw, ry, take, rh };
        }

        [[nodiscard]] constexpr bool contains (T px, T py) const noexcept
        {
            return px >= rx && py >= ry && px < rx + rw && py < ry + rh;
        }
        [[nodiscard]] constexpr bool contains (Point<T> p) const noexcept { return contains (p.x, p.y); }
        [[nodiscard]] constexpr bool intersects (const Rectangle& o) const noexcept
        {
            return rx < o.rx + o.rw && rx + rw > o.rx && ry < o.ry + o.rh && ry + rh > o.ry;
        }
        [[nodiscard]] constexpr Rectangle getIntersection (const Rectangle& o) const noexcept
        {
            const T l = jmax (rx, o.rx), t = jmax (ry, o.ry);
            const T r = jmin (rx + rw, o.rx + o.rw), b = jmin (ry + rh, o.ry + o.rh);
            return (r > l && b > t) ? Rectangle (l, t, r - l, b - t) : Rectangle();
        }
        [[nodiscard]] constexpr Rectangle getUnion (const Rectangle& o) const noexcept
        {
            if (isEmpty()) return o;
            if (o.isEmpty()) return *this;
            const T l = jmin (rx, o.rx), t = jmin (ry, o.ry);
            const T r = jmax (rx + rw, o.rx + o.rw), b = jmax (ry + rh, o.ry + o.rh);
            return { l, t, r - l, b - t };
        }

        [[nodiscard]] constexpr Rectangle<float> toFloat() const noexcept
        {
            return { static_cast<float> (rx), static_cast<float> (ry), static_cast<float> (rw), static_cast<float> (rh) };
        }
        [[nodiscard]] constexpr Rectangle<int> toNearestInt() const noexcept
        {
            return { torq::roundToInt (rx), torq::roundToInt (ry), torq::roundToInt (rw), torq::roundToInt (rh) };
        }
        [[nodiscard]] Rectangle<int> getSmallestIntegerContainer() const noexcept
        {
            const int l = static_cast<int> (std::floor (rx));
            const int t = static_cast<int> (std::floor (ry));
            const int r = static_cast<int> (std::ceil (rx + rw));
            const int b = static_cast<int> (std::ceil (ry + rh));
            return { l, t, jmax (0, r - l), jmax (0, b - t) };
        }
        [[nodiscard]] constexpr Rectangle<float> getProportion (Rectangle<float> p) const noexcept
        {
            return { static_cast<float> (rx) + static_cast<float> (rw) * p.getX(),
                     static_cast<float> (ry) + static_cast<float> (rh) * p.getY(),
                     static_cast<float> (rw) * p.getWidth(),
                     static_cast<float> (rh) * p.getHeight() };
        }
        [[nodiscard]] String toString() const
        {
            return String (rx) + " " + String (ry) + " " + String (rw) + " " + String (rh);
        }
        static Rectangle fromString (const String& s)
        {
            const auto t = StringArray::fromTokens (s, " ,", "");
            if (t.size() >= 4) return { static_cast<T> (t[0].getDoubleValue()), static_cast<T> (t[1].getDoubleValue()),
                                        static_cast<T> (t[2].getDoubleValue()), static_cast<T> (t[3].getDoubleValue()) };
            return {};
        }

        bool operator== (const Rectangle& o) const noexcept { return rx == o.rx && ry == o.ry && rw == o.rw && rh == o.rh; }
        bool operator!= (const Rectangle& o) const noexcept { return ! (*this == o); }

    private:
        T rx {}, ry {}, rw {}, rh {};
    };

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
        [[nodiscard]] float getLength() const noexcept { return start.getDistanceFrom (end); }
    };

    //==========================================================================
    // Colours & PixelARGB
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

    struct PixelARGB
    {
        uint8 a = 0, r = 0, g = 0, b = 0;
        constexpr PixelARGB() noexcept = default;
        constexpr PixelARGB (uint8 a_, uint8 r_, uint8 g_, uint8 b_) noexcept : a (a_), r (r_), g (g_), b (b_) {}
        [[nodiscard]] constexpr uint8 getAlpha() const noexcept { return a; }
        [[nodiscard]] constexpr uint8 getRed() const noexcept   { return r; }
        [[nodiscard]] constexpr uint8 getGreen() const noexcept { return g; }
        [[nodiscard]] constexpr uint8 getBlue() const noexcept  { return b; }
        void setARGB (uint8 a_, uint8 r_, uint8 g_, uint8 b_) noexcept { a = a_; r = r_; g = g_; b = b_; }
    };

    struct Justification
    {
        enum Flags
        {
            left = 1, right = 2, horizontallyCentred = 4,
            top = 8, bottom = 16, verticallyCentred = 32,
            horizontallyJustified = 64,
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
        [[nodiscard]] constexpr bool testFlags (int f) const noexcept { return (flags & f) != 0; }
        bool operator== (const Justification& o) const noexcept { return flags == o.flags; }
        bool operator!= (const Justification& o) const noexcept { return flags != o.flags; }
    };

    struct RectanglePlacement
    {
        enum Flags
        {
            xLeft = 1, xRight = 2, xMid = 4, yTop = 8, yBottom = 16, yMid = 32,
            stretchToFit = 64, fillDestination = 128, onlyReduceInSize = 256, onlyIncreaseInSize = 512,
            doNotResize = 1024, centred = xMid | yMid
        };
        int flags = centred;
        constexpr RectanglePlacement (int f = centred) noexcept : flags (f) {}
        [[nodiscard]] constexpr int getFlags() const noexcept { return flags; }
        [[nodiscard]] Rectangle<float> appliedTo (Rectangle<float> src, Rectangle<float> dst) const noexcept
        {
            if (src.isEmpty() || dst.isEmpty()) return dst;
            if ((flags & stretchToFit) != 0) return dst;
            const float sx = dst.getWidth() / src.getWidth();
            const float sy = dst.getHeight() / src.getHeight();
            const float s = (flags & fillDestination) != 0 ? jmax (sx, sy) : jmin (sx, sy);
            const float w = src.getWidth() * s, h = src.getHeight() * s;
            float x = dst.getX() + (dst.getWidth() - w) * 0.5f;
            float y = dst.getY() + (dst.getHeight() - h) * 0.5f;
            if ((flags & xLeft) != 0) x = dst.getX();
            else if ((flags & xRight) != 0) x = dst.getRight() - w;
            if ((flags & yTop) != 0) y = dst.getY();
            else if ((flags & yBottom) != 0) y = dst.getBottom() - h;
            return { x, y, w, h };
        }
    };

    struct PathStrokeType
    {
        enum JointStyle { mitered, curved, beveled };
        enum EndCapStyle { butt, square, rounded };
        float thickness = 1.0f;
        JointStyle joint = mitered;
        EndCapStyle cap = butt;
        constexpr PathStrokeType (float t = 1.0f, JointStyle j = mitered, EndCapStyle c = butt) noexcept
            : thickness (t), joint (j), cap (c) {}
        void createDashedStroke (Path& dest, const Path& src, const float*, int, const AffineTransform& = {}) const { dest = src; }
    };

    //==========================================================================
    // FontOptions, Font, AttributedString, GlyphArrangement, TextLayout
    struct FontOptions
    {
        String name;
        float height = 13.0f;
        bool bold = false;
        bool italic = false;
        float kerning = 0.0f;

        FontOptions() = default;
        explicit FontOptions (float h) noexcept : height (h) {}
        FontOptions (const String& n, float h, int styleFlags = 0)
            : name (n), height (h), bold ((styleFlags & 1) != 0), italic ((styleFlags & 2) != 0) {}

        [[nodiscard]] FontOptions withHeight (float h) const { auto f = *this; f.height = h; return f; }
        [[nodiscard]] FontOptions withPointHeight (float h) const { return withHeight (h); }
        [[nodiscard]] FontOptions withName (const String& n) const { auto f = *this; f.name = n; return f; }
        [[nodiscard]] FontOptions withStyle (const String& s) const
        {
            auto f = *this;
            f.bold = s.containsIgnoreCase ("bold");
            f.italic = s.containsIgnoreCase ("italic");
            return f;
        }
        [[nodiscard]] FontOptions withMetricsKind (int) const { return *this; }
    };

    class Font
    {
    public:
        enum FontStyleFlags { plain = 0, bold = 1, italic = 2, underlined = 4 };

        Font() = default;
        Font (const FontOptions& o) : opts (o) {}
        explicit Font (float height) : opts (height) {}
        Font (float height, int styleFlags) : opts ({}, height, styleFlags) {}
        Font (const String& name, float height, int styleFlags = plain) : opts (name, height, styleFlags) {}

        [[nodiscard]] float getHeight() const noexcept { return opts.height; }
        [[nodiscard]] float getAscent() const noexcept { return opts.height * 0.8f; }
        [[nodiscard]] float getDescent() const noexcept { return opts.height * 0.2f; }
        [[nodiscard]] bool isBold() const noexcept     { return opts.bold; }
        [[nodiscard]] bool isItalic() const noexcept   { return opts.italic; }
        [[nodiscard]] String getTypefaceName() const   { return opts.name; }
        [[nodiscard]] Font withHeight (float h) const  { return Font (opts.withHeight (h)); }
        [[nodiscard]] Font withPointHeight (float h) const { return withHeight (h); }
        [[nodiscard]] Font withStyle (int styleFlags) const
        {
            auto o = opts; o.bold = (styleFlags & bold) != 0; o.italic = (styleFlags & italic) != 0; return Font (o);
        }
        [[nodiscard]] Font boldened() const            { auto o = opts; o.bold = true; return Font (o); }
        [[nodiscard]] Font italicised() const          { auto o = opts; o.italic = true; return Font (o); }
        [[nodiscard]] float getStringWidthFloat (const String& s) const noexcept { return static_cast<float> (s.length()) * opts.height * 0.56f; }
        [[nodiscard]] int getStringWidth (const String& s) const noexcept { return roundToInt (getStringWidthFloat (s)); }

        static String getDefaultSansSerifFontName() { return "Sans"; }
        static String getDefaultMonospacedFontName() { return "Monospace"; }

    private:
        FontOptions opts;
    };

    class AttributedString
    {
    public:
        enum WordWrap { none = 0, byWord, byChar };
        AttributedString() = default;
        explicit AttributedString (const String& s) : fullText (s) {}
        void append (const String& text, const Font& f = {}, Colour c = Colours::white)
        {
            fullText += text; font = f; colour = c;
        }
        void setJustification (Justification j) noexcept { justification = j; }
        void setWordWrap (WordWrap w) noexcept { wordWrap = w; }
        void setLineSpacing (float s) noexcept { lineSpacing = s; }
        void setFont (const Font& f) { font = f; }
        void setColour (Colour c) noexcept { colour = c; }
        [[nodiscard]] const String& getText() const noexcept { return fullText; }
        [[nodiscard]] const Font& getFont() const noexcept { return font; }
        [[nodiscard]] Colour getColour() const noexcept { return colour; }
        [[nodiscard]] Justification getJustification() const noexcept { return justification; }
        [[nodiscard]] float getLineSpacing() const noexcept { return lineSpacing; }
    private:
        String fullText;
        Font font;
        Colour colour = Colours::white;
        Justification justification = Justification::topLeft;
        WordWrap wordWrap = byWord;
        float lineSpacing = 1.0f;
    };

    class Graphics;

    class GlyphArrangement
    {
    public:
        void addLineOfText (const Font& f, const String& text, float x, float y)
        {
            const float w = f.getStringWidthFloat (text);
            bounds = bounds.isEmpty() ? Rectangle<float> (x, y - f.getAscent(), w, f.getHeight())
                                      : bounds.getUnion ({ x, y - f.getAscent(), w, f.getHeight() });
        }
        void addFittedText (const Font& f, const String& text, float x, float y, float w, float h, Justification, int maxLines = 1, float = 0.7f)
        {
            (void) maxLines;
            bounds = { x, y, jmin (w, f.getStringWidthFloat (text)), jmin (h, f.getHeight()) };
        }
        [[nodiscard]] Rectangle<float> getBoundingBox (int, int, bool) const noexcept { return bounds; }
        [[nodiscard]] static float getStringWidth (const Font& f, const String& text) noexcept { return f.getStringWidthFloat (text); }
        void draw (const Graphics&) const {}
    private:
        Rectangle<float> bounds;
    };

    class TextLayout
    {
    public:
        void createLayout (const AttributedString& s, float maxWidth)
        {
            text = s;
            width = jmax (1.0f, maxWidth);
            const float charW = jmax (1.0f, s.getFont().getHeight() * 0.56f);
            const int charsPerLine = jmax (1, static_cast<int> (width / charW));
            int lines = 1;
            int col = 0;
            for (int i = 0; i < s.getText().length(); ++i)
            {
                if (s.getText()[i] == '\n') { ++lines; col = 0; }
                else if (++col >= charsPerLine) { ++lines; col = 0; }
            }
            height = static_cast<float> (lines) * s.getFont().getHeight() * jmax (1.0f, s.getLineSpacing() + 0.25f);
        }
        void createLayoutWithBalancedLineLengths (const AttributedString& s, float maxWidth) { createLayout (s, maxWidth); }
        [[nodiscard]] float getWidth() const noexcept { return width; }
        [[nodiscard]] float getHeight() const noexcept { return height; }
        void draw (Graphics& g, Rectangle<float> area) const;
    private:
        AttributedString text;
        float width = 0.0f, height = 0.0f;
    };

    //==========================================================================
    // Image, ScaledImage, ImageFileFormat, PNGImageFormat, JPEGImageFormat, ImageCache
    struct SoftwareImageType {};

    class Image
    {
    public:
        enum PixelFormat { UnknownFormat = 0, RGB, ARGB, SingleChannel };

        struct BitmapData
        {
            enum ReadWriteMode { readOnly = 0, writeOnly, readWrite };
            BitmapData (const Image& img, ReadWriteMode) : width (img.getWidth()), height (img.getHeight()), lineStride (img.getWidth() * 4), pixelStride (4)
            {
                if (auto* b = const_cast<tq::ImageBuffer*> (img.rawBuffer()))
                    data = b->rgba.data();
            }
            [[nodiscard]] uint8* getLinePointer (int y) const noexcept { return data ? data + static_cast<size_t> (y) * static_cast<size_t> (lineStride) : nullptr; }
            [[nodiscard]] uint8* getPixelPointer (int x, int y) const noexcept { return data ? getLinePointer (y) + static_cast<size_t> (x) * static_cast<size_t> (pixelStride) : nullptr; }
            uint8* data = nullptr;
            int width = 0, height = 0, lineStride = 0, pixelStride = 4;
        };

        Image() = default;
        Image (PixelFormat, int width, int height, bool clearImage)
            : buffer (std::make_shared<tq::ImageBuffer>())
        {
            if (width > 0 && height > 0)
            {
                buffer->width = width;
                buffer->height = height;
                buffer->rgba.assign (static_cast<size_t> (width) * static_cast<size_t> (height) * 4u, 0);
            }
            (void) clearImage;
        }
        Image (PixelFormat fmt, int width, int height, bool clearImage, const SoftwareImageType&)
            : Image (fmt, width, height, clearImage) {}
        explicit Image (std::shared_ptr<tq::ImageBuffer> buf) : buffer (std::move (buf)) {}

        [[nodiscard]] bool isValid() const noexcept { return buffer != nullptr && buffer->isValid(); }
        [[nodiscard]] bool isNull() const noexcept  { return ! isValid(); }
        [[nodiscard]] int getWidth() const noexcept  { return buffer ? buffer->width : 0; }
        [[nodiscard]] int getHeight() const noexcept { return buffer ? buffer->height : 0; }
        [[nodiscard]] Rectangle<int> getBounds() const noexcept { return { 0, 0, getWidth(), getHeight() }; }
        [[nodiscard]] tq::ImageBuffer* rawBuffer() noexcept { return buffer.get(); }
        [[nodiscard]] const tq::ImageBuffer* rawBuffer() const noexcept { return buffer.get(); }

        void clear (Rectangle<int> area, Colour c = Colours::transparentBlack)
        {
            if (! isValid()) return;
            const auto clip = area.getIntersection (getBounds());
            for (int y = clip.getY(); y < clip.getBottom(); ++y)
                for (int x = clip.getX(); x < clip.getRight(); ++x)
                    setPixelAt (x, y, c);
        }
        [[nodiscard]] Colour getPixelAt (int x, int y) const noexcept
        {
            if (! isValid() || x < 0 || y < 0 || x >= buffer->width || y >= buffer->height) return Colours::transparentBlack;
            const size_t off = static_cast<size_t> (y * buffer->width + x) * 4u;
            return Colour (buffer->rgba[off], buffer->rgba[off + 1], buffer->rgba[off + 2], buffer->rgba[off + 3]);
        }
        void setPixelAt (int x, int y, Colour c) noexcept
        {
            if (! isValid() || x < 0 || y < 0 || x >= buffer->width || y >= buffer->height) return;
            const size_t off = static_cast<size_t> (y * buffer->width + x) * 4u;
            buffer->rgba[off + 0] = c.getRed();
            buffer->rgba[off + 1] = c.getGreen();
            buffer->rgba[off + 2] = c.getBlue();
            buffer->rgba[off + 3] = c.getAlpha();
        }
        [[nodiscard]] Image createCopy() const
        {
            if (! isValid()) return {};
            auto copy = std::make_shared<tq::ImageBuffer> (*buffer);
            return Image (std::move (copy));
        }
        [[nodiscard]] Image rescaled (int newW, int newH) const
        {
            if (! isValid() || newW <= 0 || newH <= 0) return {};
            Image out (ARGB, newW, newH, true);
            for (int y = 0; y < newH; ++y)
            {
                const int sy = jlimit (0, buffer->height - 1, (y * buffer->height) / newH);
                for (int x = 0; x < newW; ++x)
                {
                    const int sx = jlimit (0, buffer->width - 1, (x * buffer->width) / newW);
                    out.setPixelAt (x, y, getPixelAt (sx, sy));
                }
            }
            return out;
        }

        static Image loadFromData (const void* data, size_t size)
        {
            if (! data || size == 0) return {};
            const auto span = std::span<const uint8_t> (static_cast<const uint8_t*> (data), size);
            auto dec = tq::decodePng (span);
            if (! dec || ! dec->isValid()) dec = tq::decodeJpeg (span);
            if (! dec || ! dec->isValid()) return {};
            return Image (std::make_shared<tq::ImageBuffer> (std::move (*dec)));
        }
        static Image loadFromFile (const File& f)
        {
            const auto bytes = f.rawFile().loadFileAsBytes();
            return loadFromData (bytes.data(), bytes.size());
        }

    private:
        std::shared_ptr<tq::ImageBuffer> buffer;
    };

    class ScaledImage
    {
    public:
        ScaledImage() = default;
        ScaledImage (const Image& img, double scaleFactor = 1.0) : image (img), scale (scaleFactor) {}
        [[nodiscard]] const Image& getImage() const noexcept { return image; }
        [[nodiscard]] double getScale() const noexcept { return scale; }
        [[nodiscard]] bool isValid() const noexcept { return image.isValid(); }
    private:
        Image image;
        double scale = 1.0;
    };

    class ImageFileFormat
    {
    public:
        virtual ~ImageFileFormat() = default;
        virtual Image decodeImage (InputStream& in) = 0;
        virtual bool writeImageToStream (const Image& img, OutputStream& out) = 0;
        static Image loadFrom (const void* data, size_t size) { return Image::loadFromData (data, size); }
        static Image loadFrom (const File& f) { return Image::loadFromFile (f); }
    };

    class PNGImageFormat final : public ImageFileFormat
    {
    public:
        Image decodeImage (InputStream& in) override
        {
            MemoryBlock mb; in.readIntoMemoryBlock (mb);
            auto dec = tq::decodePng (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize()));
            return (dec && dec->isValid()) ? Image (std::make_shared<tq::ImageBuffer> (std::move (*dec))) : Image();
        }
        bool writeImageToStream (const Image& img, OutputStream& out) override
        {
            if (! img.isValid()) return false;
            const auto png = tq::encodePng (*img.rawBuffer());
            return ! png.empty() && out.write (png.data(), png.size());
        }
    };

    class JPEGImageFormat final : public ImageFileFormat
    {
    public:
        void setQuality (float) {}
        Image decodeImage (InputStream& in) override
        {
            MemoryBlock mb; in.readIntoMemoryBlock (mb);
            auto dec = tq::decodeJpeg (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize()));
            return (dec && dec->isValid()) ? Image (std::make_shared<tq::ImageBuffer> (std::move (*dec))) : Image();
        }
        bool writeImageToStream (const Image& img, OutputStream& out) override
        {
            // Clean-room fallback: write PNG if requested
            PNGImageFormat png;
            return png.writeImageToStream (img, out);
        }
    };

    namespace ImageCache
    {
        inline Image getFromMemory (const void* data, int size) { return Image::loadFromData (data, static_cast<size_t> (jmax (0, size))); }
        inline Image getFromFile (const File& f) { return Image::loadFromFile (f); }
        inline void releaseUnusedImages() {}
    }

    //==========================================================================
    // Design G1 Graphics context wrapping tq::Canvas
    class Graphics
    {
    public:
        struct ScopedSaveState
        {
            Graphics& g;
            explicit ScopedSaveState (Graphics& gfx) : g (gfx) { g.saveState(); }
            ~ScopedSaveState() { g.restoreState(); }
        };

        explicit Graphics (Image& img)
            : ownedCanvas (img.rawBuffer() ? std::make_unique<tq::Canvas> (*img.rawBuffer()) : nullptr) {}
        explicit Graphics (tq::Canvas& existing) : externalCanvas (&existing) {}

        void setColour (Colour c) { currentColour = c; if (auto* g = active()) g->setColour (c); }
        void setOpacity (float a) { if (auto* g = active()) g->setOpacity (a); }
        void setGradientFill (const ColourGradient& grad) { if (auto* g = active()) g->setGradient (grad); }
        void setFont (const Font& f) { currentFont = f; }
        void setFont (const FontOptions& o) { currentFont = Font (o); }
        void setFont (float height) { currentFont = Font (height); }
        [[nodiscard]] const Font& getCurrentFont() const noexcept { return currentFont; }

        void fillAll() { if (auto* g = active()) g->fillRect ({ 0.0f, 0.0f, 1e6f, 1e6f }); }
        void fillAll (Colour c) { setColour (c); fillAll(); }
        void fillRect (Rectangle<int> r)   { if (auto* g = active()) g->fillRect (r.toFloat()); }
        void fillRect (Rectangle<float> r) { if (auto* g = active()) g->fillRect (r); }
        void fillRect (int x, int y, int w, int h) { fillRect (Rectangle<float> (static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h))); }
        void fillRect (float x, float y, float w, float h) { fillRect (Rectangle<float> (x, y, w, h)); }
        void drawRect (Rectangle<int> r, int t = 1) { drawRect (r.toFloat(), static_cast<float> (t)); }
        void drawRect (Rectangle<float> r, float t = 1.0f) { if (auto* g = active()) g->drawRoundedRectangle (r, 0.0f, t); }
        void drawRect (int x, int y, int w, int h, int t = 1) { drawRect (Rectangle<float> (static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h)), static_cast<float> (t)); }
        void drawRect (float x, float y, float w, float h, float t = 1.0f) { drawRect (Rectangle<float> (x, y, w, h), t); }
        void fillRoundedRectangle (Rectangle<float> r, float rad) { if (auto* g = active()) g->fillRoundedRectangle (r, rad); }
        void fillRoundedRectangle (float x, float y, float w, float h, float rad) { fillRoundedRectangle ({ x, y, w, h }, rad); }
        void drawRoundedRectangle (Rectangle<float> r, float rad, float t) { if (auto* g = active()) g->drawRoundedRectangle (r, rad, t); }
        void drawRoundedRectangle (float x, float y, float w, float h, float rad, float t) { drawRoundedRectangle ({ x, y, w, h }, rad, t); }
        void fillEllipse (Rectangle<float> r) { if (auto* g = active()) g->fillEllipse (r); }
        void fillEllipse (float x, float y, float w, float h) { fillEllipse ({ x, y, w, h }); }
        void drawEllipse (Rectangle<float> r, float t) { if (auto* g = active()) g->drawEllipse (r, t); }
        void drawEllipse (float x, float y, float w, float h, float t) { drawEllipse ({ x, y, w, h }, t); }
        void drawLine (float x1, float y1, float x2, float y2, float t = 1.0f) { if (auto* g = active()) g->drawLine (x1, y1, x2, y2, t); }
        void drawLine (const Line<float>& l, float t = 1.0f) { drawLine (l.start.x, l.start.y, l.end.x, l.end.y, t); }
        void drawHorizontalLine (int y, float left, float right) { drawLine (left, static_cast<float> (y) + 0.5f, right, static_cast<float> (y) + 0.5f, 1.0f); }
        void drawVerticalLine (int x, float top, float bottom) { drawLine (static_cast<float> (x) + 0.5f, top, static_cast<float> (x) + 0.5f, bottom, 1.0f); }
        void drawDashedLine (const Line<float>& l, const float*, int, float t = 1.0f, int = 0) { drawLine (l, t); }
        void fillPath (const Path& p, const AffineTransform& = {}) { if (auto* g = active()) g->fillPath (p); }
        void strokePath (const Path& p, const PathStrokeType& s, const AffineTransform& = {}) { if (auto* g = active()) g->strokePath (p, s.thickness); }

        void drawText (const String& text, Rectangle<int> area, Justification j = Justification::centredLeft, bool useEllipsis = true)
        {
            drawText (text, area.toFloat(), j, useEllipsis);
        }
        void drawText (const String& text, Rectangle<float> area, Justification j = Justification::centredLeft, bool = true)
        {
            if (text.isEmpty() || ! active()) return;
            // Design G1 text rendering via cached system TrueType font if available
            const auto* face = defaultFontFace();
            if (! face) return;
            const float px = jmax (8.0f, currentFont.getHeight());
            const float tw = face->measureTextWidth (text.toStdString(), px);
            float x = area.getX();
            if (j.testFlags (Justification::horizontallyCentred)) x = area.getX() + (area.getWidth() - tw) * 0.5f;
            else if (j.testFlags (Justification::right)) x = area.getRight() - tw;
            float y = area.getY() + px * 0.85f;
            if (j.testFlags (Justification::verticallyCentred)) y = area.getCentreY() + px * 0.32f;
            else if (j.testFlags (Justification::bottom)) y = area.getBottom() - px * 0.15f;
            active()->drawText (*face, px, text.toStdString(), x, y);
        }
        void drawText (const String& text, int x, int y, int w, int h, Justification j = Justification::centredLeft, bool ell = true)
        {
            drawText (text, Rectangle<float> (static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h)), j, ell);
        }
        void drawSingleLineText (const String& text, int x, int baselineY, Justification j = Justification::left)
        {
            drawText (text, Rectangle<float> (static_cast<float> (x), static_cast<float> (baselineY) - currentFont.getHeight(), 1000.0f, currentFont.getHeight() * 1.2f), j);
        }
        void drawFittedText (const String& text, Rectangle<int> area, Justification j, int, float = 0.7f)
        {
            drawText (text, area, j, true);
        }
        void drawFittedText (const String& text, int x, int y, int w, int h, Justification j, int maxLines, float minScale = 0.7f)
        {
            drawFittedText (text, Rectangle<int> (x, y, w, h), j, maxLines, minScale);
        }
        void drawMultiLineText (const String& text, int x, int baselineY, int maxWidth, Justification j = Justification::left, float = 0.0f)
        {
            drawText (text, Rectangle<int> (x, baselineY - roundToInt (currentFont.getHeight()), maxWidth, roundToInt (currentFont.getHeight() * 4.0f)), j);
        }

        void drawImageAt (const Image& img, int x, int y, bool = false)
        {
            if (img.isValid()) drawImage (img, x, y, img.getWidth(), img.getHeight(), 0, 0, img.getWidth(), img.getHeight());
        }
        void drawImageWithin (const Image& img, int dx, int dy, int dw, int dh, RectanglePlacement placement, bool = false)
        {
            if (! img.isValid()) return;
            const auto r = placement.appliedTo (img.getBounds().toFloat(), { static_cast<float> (dx), static_cast<float> (dy), static_cast<float> (dw), static_cast<float> (dh) });
            drawImage (img, roundToInt (r.getX()), roundToInt (r.getY()), roundToInt (r.getWidth()), roundToInt (r.getHeight()), 0, 0, img.getWidth(), img.getHeight());
        }
        void drawImage (const Image& img, Rectangle<float> dest, RectanglePlacement placement = RectanglePlacement::stretchToFit, bool = false)
        {
            drawImageWithin (img, roundToInt (dest.getX()), roundToInt (dest.getY()), roundToInt (dest.getWidth()), roundToInt (dest.getHeight()), placement);
        }
        void drawImage (const Image& img, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, bool = false)
        {
            if (! img.isValid() || ! active() || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
            auto* dst = &active()->target();
            for (int y = 0; y < dh; ++y)
            {
                const int py = dy + y;
                if (py < 0 || py >= dst->height) continue;
                const int srcY = jlimit (0, img.getHeight() - 1, sy + (y * sh) / dh);
                for (int x = 0; x < dw; ++x)
                {
                    const int px = dx + x;
                    if (px < 0 || px >= dst->width) continue;
                    const int srcX = jlimit (0, img.getWidth() - 1, sx + (x * sw) / dw);
                    const Colour c = img.getPixelAt (srcX, srcY);
                    if (c.getAlpha() == 0) continue;
                    const size_t off = static_cast<size_t> (py * dst->width + px) * 4u;
                    const float a = static_cast<float> (c.getAlpha()) / 255.0f;
                    const float inv = 1.0f - a;
                    dst->rgba[off + 0] = static_cast<uint8> (c.getRed() * a + dst->rgba[off + 0] * inv);
                    dst->rgba[off + 1] = static_cast<uint8> (c.getGreen() * a + dst->rgba[off + 1] * inv);
                    dst->rgba[off + 2] = static_cast<uint8> (c.getBlue() * a + dst->rgba[off + 2] * inv);
                    dst->rgba[off + 3] = static_cast<uint8> (jmin (255, static_cast<int> (c.getAlpha()) + static_cast<int> (dst->rgba[off + 3] * inv)));
                }
            }
        }

        void saveState() { if (auto* g = active()) g->saveState(); }
        void restoreState() { if (auto* g = active()) g->restoreState(); }
        void reduceClipRegion (Rectangle<int> r) { if (auto* g = active()) g->reduceClipRegion (r); }
        void reduceClipRegion (int x, int y, int w, int h) { reduceClipRegion ({ x, y, w, h }); }
        void addTransform (const AffineTransform& t) { if (auto* g = active()) g->addTransform (t); }
        void setOrigin (int x, int y) { addTransform (AffineTransform::translation (static_cast<float> (x), static_cast<float> (y))); }
        void setOrigin (Point<int> p) { setOrigin (p.x, p.y); }
        [[nodiscard]] Rectangle<int> getClipBounds() const noexcept
        {
            if (auto* g = const_cast<Graphics*> (this)->active())
                return { 0, 0, g->target().width, g->target().height };
            return {};
        }

        static const tq::FontFace* defaultFontFace();

    private:
        tq::Canvas* active() noexcept { return externalCanvas ? externalCanvas : ownedCanvas.get(); }
        std::unique_ptr<tq::Canvas> ownedCanvas;
        tq::Canvas* externalCanvas = nullptr;
        Font currentFont;
        Colour currentColour = Colours::white;
    };

    inline void TextLayout::draw (Graphics& g, Rectangle<float> area) const
    {
        g.setColour (text.getColour());
        g.setFont (text.getFont());
        g.drawText (text.getText(), area, text.getJustification());
    }

    inline void AudioThumbnail::drawChannels (Graphics& g, const Rectangle<int>& area, double startTime, double endTime, float vZoom) const
    {
        if (peaks.empty() || totalLengthSec <= 0.0 || area.isEmpty()) return;
        const double span = jmax (1e-6, endTime - startTime);
        const float midY = area.toFloat().getCentreY();
        const float halfH = area.toFloat().getHeight() * 0.5f * vZoom;
        for (int x = 0; x < area.getWidth(); ++x)
        {
            const double t0 = startTime + (static_cast<double> (x) / area.getWidth()) * span;
            const double t1 = startTime + (static_cast<double> (x + 1) / area.getWidth()) * span;
            const size_t i0 = static_cast<size_t> (jlimit<int64> (0, static_cast<int64> (peaks.size()) - 1, static_cast<int64> ((t0 / totalLengthSec) * static_cast<double> (peaks.size()))));
            const size_t i1 = static_cast<size_t> (jlimit<int64> (0, static_cast<int64> (peaks.size()) - 1, static_cast<int64> ((t1 / totalLengthSec) * static_cast<double> (peaks.size()))));
            float lo = 0.0f, hi = 0.0f;
            for (size_t i = i0; i <= i1; ++i) { lo = jmin (lo, peaks[i].first); hi = jmax (hi, peaks[i].second); }
            g.drawVerticalLine (area.getX() + x, midY - hi * halfH, midY - lo * halfH);
        }
    }

    inline void AudioThumbnail::drawChannel (Graphics& g, const Rectangle<int>& area, double startTime, double endTime, int, float vZoom) const
    {
        drawChannels (g, area, startTime, endTime, vZoom);
    }
}
