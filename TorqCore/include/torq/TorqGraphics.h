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
        [[nodiscard]] float getDistanceFromOrigin() const noexcept
        {
            return std::hypot (static_cast<float> (x), static_cast<float> (y));
        }
        [[nodiscard]] Point<float> getPointOnCircumference (float radius, float angle) const noexcept
        {
            return { static_cast<float> (x) + radius * std::sin (angle),
                     static_cast<float> (y) - radius * std::cos (angle) };
        }
        [[nodiscard]] Point<float> getPointOnCircumference (float rx, float ry, float angle) const noexcept
        {
            return { static_cast<float> (x) + rx * std::sin (angle),
                     static_cast<float> (y) - ry * std::cos (angle) };
        }
        [[nodiscard]] Point operator+ (Point o) const noexcept { return { x + o.x, y + o.y }; }
        [[nodiscard]] Point operator- (Point o) const noexcept { return { x - o.x, y - o.y }; }
        [[nodiscard]] Point operator* (T s) const noexcept { return { x * s, y * s }; }
        [[nodiscard]] Point operator/ (T s) const noexcept { return { x / s, y / s }; }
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
        void setLeft (T newLeft) noexcept { rw = jmax<T> (0, (rx + rw) - newLeft); rx = newLeft; }
        void setTop (T newTop) noexcept   { rh = jmax<T> (0, (ry + rh) - newTop); ry = newTop; }
        void setRight (T newRight) noexcept   { rw = jmax<T> (0, newRight - rx); }
        void setBottom (T newBottom) noexcept { rh = jmax<T> (0, newBottom - ry); }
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
        [[nodiscard]] constexpr bool contains (const Rectangle& o) const noexcept
        {
            return o.rx >= rx && o.ry >= ry && o.getRight() <= getRight() && o.getBottom() <= getBottom();
        }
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

        [[nodiscard]] Rectangle<float> transformedBy (const AffineTransform& t) const noexcept
        {
            const auto p0 = t.transformPoint ({ static_cast<float> (rx), static_cast<float> (ry) });
            const auto p1 = t.transformPoint ({ static_cast<float> (rx + rw), static_cast<float> (ry) });
            const auto p2 = t.transformPoint ({ static_cast<float> (rx), static_cast<float> (ry + rh) });
            const auto p3 = t.transformPoint ({ static_cast<float> (rx + rw), static_cast<float> (ry + rh) });
            const float minX = jmin (p0.x, p1.x, p2.x, p3.x);
            const float maxX = jmax (p0.x, p1.x, p2.x, p3.x);
            const float minY = jmin (p0.y, p1.y, p2.y, p3.y);
            const float maxY = jmax (p0.y, p1.y, p2.y, p3.y);
            return { minX, minY, maxX - minX, maxY - minY };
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
        [[nodiscard]] constexpr Rectangle operator+ (Point<T> d) const noexcept { return { rx + d.x, ry + d.y, rw, rh }; }
        [[nodiscard]] constexpr Rectangle operator- (Point<T> d) const noexcept { return { rx - d.x, ry - d.y, rw, rh }; }
        [[nodiscard]] constexpr Rectangle constrainedWithin (Rectangle area) const noexcept
        {
            T nx = rx, ny = ry;
            if (nx + rw > area.getRight()) nx = area.getRight() - rw;
            if (ny + rh > area.getBottom()) ny = area.getBottom() - rh;
            if (nx < area.getX()) nx = area.getX();
            if (ny < area.getY()) ny = area.getY();
            return { nx, ny, rw, rh };
        }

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
        inline constexpr Colour darkblue         { 0xff00008bu };
        inline constexpr Colour yellow           { 0xffffff00u };
        inline constexpr Colour cyan             { 0xff00ffffu };
        inline constexpr Colour magenta          { 0xffff00ffu };
        inline constexpr Colour orange           { 0xffff5c1fu };
        inline constexpr Colour grey             { 0xff808080u };
        inline constexpr Colour darkgrey         { 0xff404040u };
        inline constexpr Colour lightgrey        { 0xffc0c0c0u };
    }

    using tq::PixelARGB;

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
        [[nodiscard]] AffineTransform getTransformToFit (Rectangle<float> src, Rectangle<float> dst) const noexcept
        {
            const auto fitted = appliedTo (src, dst);
            if (src.isEmpty()) return {};
            const float sx = fitted.getWidth() / src.getWidth();
            const float sy = fitted.getHeight() / src.getHeight();
            return AffineTransform::translation (-src.getX(), -src.getY())
                .followedBy (AffineTransform::scale (sx, sy))
                .followedBy (AffineTransform::translation (fitted.getX(), fitted.getY()));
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
        void createDashedStroke (Path& dest, const Path& src, const float* dashLengths, int numDashLengths,
                                 const AffineTransform& transform = {}) const
        {
            dest.clear();
            const float half = jmax (1.0e-4f, thickness * 0.5f);
            auto emitQuad = [&] (Point<float> a, Point<float> b, float ux, float uy)
            {
                const float nx = -uy * half, ny = ux * half;
                Point<float> p0 = transform.transformPoint ({ a.x + nx, a.y + ny });
                Point<float> p1 = transform.transformPoint ({ b.x + nx, b.y + ny });
                Point<float> p2 = transform.transformPoint ({ b.x - nx, b.y - ny });
                Point<float> p3 = transform.transformPoint ({ a.x - nx, a.y - ny });
                dest.startNewSubPath (p0.x, p0.y);
                dest.lineTo (p1.x, p1.y);
                dest.lineTo (p2.x, p2.y);
                dest.lineTo (p3.x, p3.y);
                dest.closeSubPath();
            };

            const bool dashed = (dashLengths != nullptr && numDashLengths >= 2);
            auto emitJoin = [&] (Point<float> pt)
            {
                if (half <= 1.0e-4f) return;
                for (int k = 0; k < 8; ++k)
                {
                    const float ang = static_cast<float> (tq::twoPi * k / 8.0);
                    const Point<float> q = transform.transformPoint ({ pt.x + std::cos (ang) * half, pt.y + std::sin (ang) * half });
                    if (k == 0) dest.startNewSubPath (q.x, q.y);
                    else        dest.lineTo (q.x, q.y);
                }
                dest.closeSubPath();
            };
            auto emitPolyline = [&] (const std::vector<Point<float>>& pts)
            {
                if (pts.size() < 2) return;
                int dashIdx = 0;
                bool drawing = true;
                float rem = dashed ? jmax (0.1f, dashLengths[0]) : 1.0e9f;
                for (size_t i = 1; i < pts.size(); ++i)
                {
                    Point<float> a = pts[i - 1];
                    const Point<float> b = pts[i];
                    const float dx = b.x - a.x, dy = b.y - a.y;
                    float segLen = std::hypot (dx, dy);
                    if (segLen <= 1.0e-5f) continue;
                    const float ux = dx / segLen, uy = dy / segLen;
                    if (! dashed)
                    {
                        emitQuad (a, b, ux, uy);
                        if (i + 1 < pts.size())
                            emitJoin (b);
                        continue;
                    }
                    while (segLen > 1.0e-5f)
                    {
                        const float step = jmin (segLen, rem);
                        const Point<float> next { a.x + ux * step, a.y + uy * step };
                        if (drawing)
                            emitQuad (a, next, ux, uy);
                        a = next;
                        segLen -= step;
                        rem -= step;
                        if (rem <= 1.0e-5f)
                        {
                            dashIdx = (dashIdx + 1) % numDashLengths;
                            drawing = (dashIdx % 2) == 0;
                            rem = jmax (0.1f, dashLengths[dashIdx]);
                        }
                    }
                }
            };

            std::vector<Point<float>> poly;
            Point<float> subStart {}, cur {};
            bool hasSub = false;
            for (const auto& s : src.segments())
            {
                switch (s.cmd)
                {
                    case tq::Path::Cmd::moveTo:
                        emitPolyline (poly);
                        poly.clear();
                        subStart = cur = s.p1;
                        hasSub = true;
                        poly.push_back (cur);
                        break;
                    case tq::Path::Cmd::lineTo:
                        if (! hasSub) { subStart = cur = s.p1; hasSub = true; poly.push_back (cur); }
                        else { cur = s.p1; poly.push_back (cur); }
                        break;
                    case tq::Path::Cmd::quadTo:
                        for (int k = 1; k <= 8; ++k)
                        {
                            const float t = static_cast<float> (k) / 8.0f, it = 1.0f - t;
                            poly.push_back ({ it * it * cur.x + 2.0f * it * t * s.p1.x + t * t * s.p2.x,
                                              it * it * cur.y + 2.0f * it * t * s.p1.y + t * t * s.p2.y });
                        }
                        cur = s.p2;
                        break;
                    case tq::Path::Cmd::cubicTo:
                        for (int k = 1; k <= 12; ++k)
                        {
                            const float t = static_cast<float> (k) / 12.0f, it = 1.0f - t;
                            poly.push_back ({ it * it * it * cur.x + 3.0f * it * it * t * s.p1.x + 3.0f * it * t * t * s.p2.x + t * t * t * s.p3.x,
                                              it * it * it * cur.y + 3.0f * it * it * t * s.p1.y + 3.0f * it * t * t * s.p2.y + t * t * t * s.p3.y });
                        }
                        cur = s.p3;
                        break;
                    case tq::Path::Cmd::close:
                        if (hasSub) poly.push_back (subStart);
                        emitPolyline (poly);
                        poly.clear();
                        hasSub = false;
                        break;
                }
            }
            emitPolyline (poly);
        }
        void createStrokedPath (Path& dest, const Path& src, const AffineTransform& transform = {}, float = 1.0f) const
        {
            createDashedStroke (dest, src, nullptr, 0, transform);
        }
    };

    //==========================================================================
    // FontOptions, Font, AttributedString, GlyphArrangement, TextLayout
    struct FontOptions
    {
        String name;
        float height = 13.0f;
        bool bold = false;
        bool italic = false;
        bool underlined = false;
        float kerning = 0.0f;

        FontOptions() = default;
        explicit FontOptions (float h) noexcept : height (h) {}
        FontOptions (float h, int styleFlags) noexcept : height (h), bold ((styleFlags & 1) != 0), italic ((styleFlags & 2) != 0), underlined ((styleFlags & 4) != 0) {}
        FontOptions (const String& n, float h, int styleFlags = 0)
            : name (n), height (h), bold ((styleFlags & 1) != 0), italic ((styleFlags & 2) != 0), underlined ((styleFlags & 4) != 0) {}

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
        [[nodiscard]] bool isBold() const noexcept       { return opts.bold; }
        [[nodiscard]] bool isItalic() const noexcept     { return opts.italic; }
        [[nodiscard]] bool isUnderlined() const noexcept { return opts.underlined; }
        [[nodiscard]] String getTypefaceName() const   { return opts.name; }
        [[nodiscard]] Font withHeight (float h) const  { return Font (opts.withHeight (h)); }
        [[nodiscard]] Font withPointHeight (float h) const { return withHeight (h); }
        [[nodiscard]] Font withStyle (int styleFlags) const
        {
            auto o = opts; o.bold = (styleFlags & bold) != 0; o.italic = (styleFlags & italic) != 0; o.underlined = (styleFlags & underlined) != 0; return Font (o);
        }
        [[nodiscard]] Font boldened() const            { auto o = opts; o.bold = true; return Font (o); }
        [[nodiscard]] Font italicised() const          { auto o = opts; o.italic = true; return Font (o); }
        [[nodiscard]] Font withExtraKerningFactor (float k) const { auto o = opts; o.kerning = k; return Font (o); }
        [[nodiscard]] float getExtraKerningFactor() const noexcept { return opts.kerning; }
        void setUnderline (bool u) noexcept { opts.underlined = u; }
        [[nodiscard]] float getStringWidthFloat (const String& s) const noexcept;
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
        struct Attribute
        {
            Range<int> range;
            Font font;
            Colour colour = Colours::white;
        };
        AttributedString() = default;
        explicit AttributedString (const String& s) : fullText (s)
        {
            if (fullText.isNotEmpty())
                attributes.push_back ({ { 0, fullText.length() }, font, colour });
        }
        void append (const String& text, const Font& f = {}, Colour c = Colours::white)
        {
            if (text.isEmpty()) return;
            const int start = fullText.length();
            fullText += text;
            font = f; colour = c;
            attributes.push_back ({ { start, fullText.length() }, f, c });
        }
        void setJustification (Justification j) noexcept { justification = j; }
        void setWordWrap (WordWrap w) noexcept { wordWrap = w; }
        void setLineSpacing (float s) noexcept { lineSpacing = s; }
        void setFont (const Font& f) { font = f; for (auto& a : attributes) a.font = f; }
        void setColour (Colour c) noexcept { colour = c; for (auto& a : attributes) a.colour = c; }
        [[nodiscard]] const String& getText() const noexcept { return fullText; }
        [[nodiscard]] const Font& getFont() const noexcept { return font; }
        [[nodiscard]] Colour getColour() const noexcept { return colour; }
        [[nodiscard]] Justification getJustification() const noexcept { return justification; }
        [[nodiscard]] WordWrap getWordWrap() const noexcept { return wordWrap; }
        [[nodiscard]] float getLineSpacing() const noexcept { return lineSpacing; }
        [[nodiscard]] const std::vector<Attribute>& getAttributes() const noexcept { return attributes; }
    private:
        String fullText;
        Font font;
        Colour colour = Colours::white;
        Justification justification = Justification::topLeft;
        WordWrap wordWrap = byWord;
        float lineSpacing = 0.0f;
        std::vector<Attribute> attributes;
    };

    class Graphics;

    class GlyphArrangement
    {
    public:
        struct Run
        {
            Font font;
            String text;
            float x = 0.0f, y = 0.0f;
            Rectangle<float> fitBox;
            Justification fitJust = Justification::centredLeft;
            int maxLines = 1;
            bool fitted = false;
        };

        void addLineOfText (const Font& f, const String& text, float x, float y)
        {
            const float w = f.getStringWidthFloat (text);
            const Rectangle<float> r (x, y - f.getAscent(), w, f.getHeight());
            bounds = bounds.isEmpty() ? r : bounds.getUnion (r);
            runs.push_back ({ f, text, x, y, {}, Justification::left, 1, false });
        }
        void addFittedText (const Font& f, const String& text, float x, float y, float w, float h, Justification j, int maxLines = 1, float = 0.7f)
        {
            const Rectangle<float> r (x, y, jmin (w, f.getStringWidthFloat (text)), jmin (h, f.getHeight()));
            bounds = bounds.isEmpty() ? r : bounds.getUnion (r);
            runs.push_back ({ f, text, x, y, { x, y, w, h }, j, maxLines, true });
        }
        [[nodiscard]] Rectangle<float> getBoundingBox (int, int, bool) const noexcept { return bounds; }
        [[nodiscard]] static float getStringWidth (const Font& f, const String& text) noexcept { return f.getStringWidthFloat (text); }
        [[nodiscard]] static int getStringWidthInt (const Font& f, const String& text) noexcept { return roundToInt (f.getStringWidthFloat (text)); }
        void draw (const Graphics& g) const;
    private:
        Rectangle<float> bounds;
        std::vector<Run> runs;
    };

    class TextLayout
    {
    public:
        struct Glyph
        {
            int glyphCode = 0;
            Point<float> anchor;
            float width = 0.0f;
        };
        struct Run
        {
            Range<int> stringRange;
            Font font;
            Colour colour = Colours::white;
            Array<Glyph> glyphs;
        };
        struct Line
        {
            Point<float> lineOrigin;
            float ascent = 0.0f;
            float descent = 0.0f;
            float leading = 0.0f;
            Range<int> stringRange;
            OwnedArray<Run> runs;

            Line() = default;
            Line (const Line& o)
                : lineOrigin (o.lineOrigin), ascent (o.ascent), descent (o.descent), leading (o.leading), stringRange (o.stringRange)
            {
                for (auto* r : o.runs) runs.add (new Run (*r));
            }
            Line& operator= (const Line& o)
            {
                if (this != &o)
                {
                    lineOrigin = o.lineOrigin; ascent = o.ascent; descent = o.descent; leading = o.leading; stringRange = o.stringRange;
                    runs.clear();
                    for (auto* r : o.runs) runs.add (new Run (*r));
                }
                return *this;
            }
            Line (Line&&) noexcept = default;
            Line& operator= (Line&&) noexcept = default;

            [[nodiscard]] Range<float> getLineBoundsX() const noexcept
            {
                float maxX = lineOrigin.x;
                for (auto* r : runs)
                    for (const auto& g : r->glyphs)
                        maxX = jmax (maxX, lineOrigin.x + g.anchor.x + g.width);
                return { lineOrigin.x, maxX };
            }
        };

        void createLayout (const AttributedString& s, float maxWidth);
        void createLayoutWithBalancedLineLengths (const AttributedString& s, float maxWidth) { createLayout (s, maxWidth); }
        [[nodiscard]] float getWidth() const noexcept { return width; }
        [[nodiscard]] float getHeight() const noexcept { return height; }
        [[nodiscard]] int getNumLines() const noexcept { return static_cast<int> (lines.size()); }
        [[nodiscard]] const Line& getLine (int idx) const noexcept { return lines[static_cast<size_t> (idx)]; }
        auto begin() noexcept       { return lines.begin(); }
        auto end() noexcept         { return lines.end(); }
        auto begin() const noexcept { return lines.begin(); }
        auto end() const noexcept   { return lines.end(); }
        void draw (Graphics& g, Rectangle<float> area) const;
    private:
        AttributedString text;
        std::vector<Line> lines;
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
            void setPixelColour (int x, int y, Colour c) const noexcept
            {
                if (! data || x < 0 || y < 0 || x >= width || y >= height) return;
                uint8* p = getPixelPointer (x, y);
                p[0] = c.getRed(); p[1] = c.getGreen(); p[2] = c.getBlue(); p[3] = c.getAlpha();
            }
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
        [[nodiscard]] bool hasAlphaChannel() const noexcept { return isValid(); }
        void multiplyAllAlphas (float amount) noexcept
        {
            if (! isValid()) return;
            const float f = jlimit (0.0f, 1.0f, amount);
            for (size_t i = 3; i < buffer->rgba.size(); i += 4)
                buffer->rgba[i] = static_cast<uint8> (roundToInt (buffer->rgba[i] * f));
        }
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
            const int sw = buffer->width;
            const int sh = buffer->height;
            const uint8* src = buffer->rgba.data();
            uint8* dst = out.rawBuffer()->rgba.data();
            for (int y = 0; y < newH; ++y)
            {
                const float fy = ((static_cast<float> (y) + 0.5f) * static_cast<float> (sh) / static_cast<float> (newH)) - 0.5f;
                const int y0 = jlimit (0, sh - 1, static_cast<int> (std::floor (fy)));
                const int y1 = jlimit (0, sh - 1, y0 + 1);
                const float ty = jlimit (0.0f, 1.0f, fy - static_cast<float> (y0));
                const float ity = 1.0f - ty;
                for (int x = 0; x < newW; ++x)
                {
                    const float fx = ((static_cast<float> (x) + 0.5f) * static_cast<float> (sw) / static_cast<float> (newW)) - 0.5f;
                    const int x0 = jlimit (0, sw - 1, static_cast<int> (std::floor (fx)));
                    const int x1 = jlimit (0, sw - 1, x0 + 1);
                    const float tx = jlimit (0.0f, 1.0f, fx - static_cast<float> (x0));
                    const float itx = 1.0f - tx;

                    const uint8* p00 = src + static_cast<size_t> (y0 * sw + x0) * 4u;
                    const uint8* p10 = src + static_cast<size_t> (y0 * sw + x1) * 4u;
                    const uint8* p01 = src + static_cast<size_t> (y1 * sw + x0) * 4u;
                    const uint8* p11 = src + static_cast<size_t> (y1 * sw + x1) * 4u;
                    uint8* dp = dst + static_cast<size_t> (y * newW + x) * 4u;
                    for (int c = 0; c < 4; ++c)
                    {
                        const float top = static_cast<float> (p00[c]) * itx + static_cast<float> (p10[c]) * tx;
                        const float bot = static_cast<float> (p01[c]) * itx + static_cast<float> (p11[c]) * tx;
                        dp[c] = static_cast<uint8> (jlimit (0, 255, roundToInt (top * ity + bot * ty)));
                    }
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
        void setQuality (float q) { quality = jlimit (0.0f, 1.0f, q); }
        Image decodeImage (InputStream& in) override
        {
            MemoryBlock mb; in.readIntoMemoryBlock (mb);
            auto dec = tq::decodeJpeg (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize()));
            return (dec && dec->isValid()) ? Image (std::make_shared<tq::ImageBuffer> (std::move (*dec))) : Image();
        }
        bool writeImageToStream (const Image& img, OutputStream& out) override
        {
            if (! img.isValid()) return false;
           #if TORQ_APPLE
            if (encodeJpegMac (img, quality, out))
                return true;
           #endif
            PNGImageFormat png;
            return png.writeImageToStream (img, out);
        }
       #if TORQ_APPLE
        static bool encodeJpegMac (const Image& img, float quality, OutputStream& out);
       #endif
    private:
        float quality = 0.85f;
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

        enum ResamplingQuality { lowResamplingQuality = 0, mediumResamplingQuality, highResamplingQuality };
        void setImageResamplingQuality (ResamplingQuality) noexcept {}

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
        void drawHorizontalLine (int y, float left, float right) { if (auto* g = active()) g->drawHorizontalLine (y, left, right); }
        void drawVerticalLine (int x, float top, float bottom) { if (auto* g = active()) g->drawVerticalLine (x, top, bottom); }
        void drawDashedLine (const Line<float>& l, const float* dashLengths, int numDashLengths, float t = 1.0f, int = 0)
        {
            Path src, dashed;
            src.startNewSubPath (l.start.x, l.start.y);
            src.lineTo (l.end.x, l.end.y);
            PathStrokeType (t).createDashedStroke (dashed, src, dashLengths, numDashLengths);
            fillPath (dashed);
        }
        void fillPath (const Path& p, const AffineTransform& t = {})
        {
            if (auto* g = active())
            {
                if (t.m00 == 1.0f && t.m11 == 1.0f && t.m01 == 0.0f && t.m10 == 0.0f && t.m02 == 0.0f && t.m12 == 0.0f)
                {
                    g->fillPath (p);
                }
                else
                {
                    Path transformed = p;
                    transformed.applyTransform (t);
                    g->fillPath (transformed);
                }
            }
        }
        void strokePath (const Path& p, const PathStrokeType& s, const AffineTransform& t = {})
        {
            if (auto* g = active())
            {
                if (t.m00 == 1.0f && t.m11 == 1.0f && t.m01 == 0.0f && t.m10 == 0.0f && t.m02 == 0.0f && t.m12 == 0.0f)
                {
                    g->strokePath (p, s.thickness);
                }
                else
                {
                    Path transformed = p;
                    transformed.applyTransform (t);
                    g->strokePath (transformed, s.thickness);
                }
            }
        }

        void drawText (const String& text, Rectangle<int> area, Justification j = Justification::centredLeft, bool useEllipsis = true)
        {
            drawText (text, area.toFloat(), j, useEllipsis);
        }
        void drawText (const String& text, Rectangle<float> area, Justification j = Justification::centredLeft, bool useEllipsis = true)
        {
            if (text.isEmpty() || area.isEmpty() || ! active()) return;
            const float px = jmax (8.0f, currentFont.getHeight());
           #if TORQ_APPLE
            {
                bool hasEmoji = false;
                for (unsigned char c : text.toStdString())
                    if (c >= 0xf0u) { hasEmoji = true; break; }
                if (hasEmoji)
                {
                    Image rendered = renderEmojiTextMac (text, roundToInt (jmax (1.0f, area.getWidth())),
                                                         roundToInt (jmax (1.0f, area.getHeight())), px, currentColour, j);
                    if (rendered.isValid())
                    {
                        ScopedSaveState ss (*this);
                        reduceClipRegion (area.getSmallestIntegerContainer());
                        drawImageAt (rendered, roundToInt (area.getX()), roundToInt (area.getY()));
                        return;
                    }
                }
            }
           #endif
            // Design G1 text rendering via cached system TrueType font if available
            const auto* face = fontFaceFor (currentFont);
            if (! face) return;
            const float emPx = emSizeForHeight (*face, px);
            const float extraKern = currentFont.getExtraKerningFactor() * emPx;
            auto measureStr = [&] (const std::string& s) -> float
            {
                float w = face->measureTextWidth (s, emPx);
                if (std::abs (extraKern) > 1.0e-4f)
                {
                    int cpCount = 0;
                    for (unsigned char c : s)
                        if ((c & 0xc0u) != 0x80u) ++cpCount;
                    if (cpCount > 1) w += extraKern * static_cast<float> (cpCount - 1);
                }
                return w;
            };

            std::string shown = text.toStdString();
            float tw = measureStr (shown);
            if (useEllipsis && tw > area.getWidth() && area.getWidth() > 0.0f)
            {
                const std::string ell = "...";
                const float ellW = measureStr (ell);
                if (ellW >= area.getWidth())
                {
                    shown = ell;
                    tw = ellW;
                }
                else
                {
                    size_t lo = 0, hi = shown.size();
                    while (lo < hi)
                    {
                        size_t mid = (lo + hi + 1) / 2;
                        while (mid > lo && (static_cast<unsigned char> (shown[mid]) & 0xc0u) == 0x80u)
                            --mid;
                        if (mid == lo)
                        {
                            // Advance past the current multi-byte UTF-8 character
                            size_t next = lo + 1;
                            while (next < hi && (static_cast<unsigned char> (shown[next]) & 0xc0u) == 0x80u)
                                ++next;
                            if (measureStr (shown.substr (0, next)) + ellW <= area.getWidth())
                                lo = next;
                            else
                                break;
                            continue;
                        }
                        if (measureStr (shown.substr (0, mid)) + ellW <= area.getWidth())
                            lo = mid;
                        else
                            hi = mid - 1;
                    }
                    while (lo > 0 && shown[lo - 1] == ' ')
                        --lo;
                    shown = shown.substr (0, lo) + ell;
                    tw = measureStr (shown);
                }
            }
            float x = area.getX();
            if (j.testFlags (Justification::horizontallyCentred)) x = area.getX() + (area.getWidth() - tw) * 0.5f;
            else if (j.testFlags (Justification::right)) x = area.getRight() - tw;
            float y = area.getY() + px * 0.80f;
            if (j.testFlags (Justification::verticallyCentred)) y = area.getCentreY() + px * 0.28f;
            else if (j.testFlags (Justification::bottom)) y = area.getBottom() - px * 0.18f;

            ScopedSaveState ss (*this);
            reduceClipRegion (area.getSmallestIntegerContainer());
            if (std::abs (extraKern) > 1.0e-4f)
            {
                float cx = x;
                size_t p = 0;
                while (p < shown.size())
                {
                    size_t n = p + 1;
                    while (n < shown.size() && (static_cast<unsigned char> (shown[n]) & 0xc0u) == 0x80u) ++n;
                    const std::string_view ch (shown.data() + p, n - p);
                    active()->drawText (*face, emPx, ch, cx, y);
                    cx += face->measureTextWidth (ch, emPx) + extraKern;
                    p = n;
                }
            }
            else
            {
                active()->drawText (*face, emPx, shown, x, y);
            }
            if (currentFont.isUnderlined())
                fillRect (Rectangle<float> (x, y + jmax (1.0f, px * 0.12f), tw, jmax (1.0f, px * 0.07f)));
        }
        void drawText (const String& text, int x, int y, int w, int h, Justification j = Justification::centredLeft, bool ell = true)
        {
            drawText (text, Rectangle<float> (static_cast<float> (x), static_cast<float> (y), static_cast<float> (w), static_cast<float> (h)), j, ell);
        }
        void drawSingleLineText (const String& text, int x, int baselineY, Justification j = Justification::left)
        {
            const float px = jmax (8.0f, currentFont.getHeight());
            const float boxW = 2000.0f;
            float boxX = static_cast<float> (x);
            if (j.testFlags (Justification::horizontallyCentred)) boxX -= boxW * 0.5f;
            else if (j.testFlags (Justification::right))          boxX -= boxW;
            drawText (text, Rectangle<float> (boxX, static_cast<float> (baselineY) - px * 0.80f, boxW, px * 1.3f), j, false);
        }
        void drawFittedText (const String& text, Rectangle<int> area, Justification j, int maxLines, float minHorizontalScale = 0.7f)
        {
            if (text.isEmpty() || area.isEmpty() || ! active()) return;
            const int limit = jmax (1, maxLines);
            const float px = jmax (8.0f, currentFont.getHeight());
            const float lineH = px * 1.25f;
            const float maxW = static_cast<float> (area.getWidth());
            const float clampedMinScale = jlimit (0.1f, 1.0f, minHorizontalScale);

            StringArray wrapped;
            StringArray paras;
            paras.addLines (text);
            for (const auto& para : paras)
            {
                if (wrapped.size() >= limit) break;
                if (para.isEmpty()) { wrapped.add ({}); continue; }
                if (limit == 1 || currentFont.getStringWidthFloat (para) <= maxW)
                {
                    wrapped.add (para);
                    continue;
                }
                StringArray words = StringArray::fromTokens (para, " \t", "");
                String cur;
                for (const auto& w : words)
                {
                    String cand = cur.isEmpty() ? w : (cur + " " + w);
                    if (! cur.isEmpty() && currentFont.getStringWidthFloat (cand) > maxW)
                    {
                        wrapped.add (cur);
                        if (wrapped.size() >= limit) { cur = {}; break; }
                        cur = w;
                    }
                    else
                    {
                        cur = cand;
                    }
                }
                if (cur.isNotEmpty() && wrapped.size() < limit)
                    wrapped.add (cur);
            }
            if (wrapped.isEmpty()) return;

            const float totalH = static_cast<float> (wrapped.size()) * lineH;
            float y = static_cast<float> (area.getY());
            if (j.testFlags (Justification::verticallyCentred))
                y = static_cast<float> (area.getY()) + (static_cast<float> (area.getHeight()) - totalH) * 0.5f;
            else if (j.testFlags (Justification::bottom))
                y = static_cast<float> (area.getBottom()) - totalH;

            saveState();
            reduceClipRegion (area);
            const int horizFlags = j.getFlags() & (Justification::left | Justification::right | Justification::horizontallyCentred);
            const Justification lineJust ((horizFlags != 0 ? horizFlags : Justification::left) | Justification::verticallyCentred);
            const float ax = static_cast<float> (area.getX());
            for (int i = 0; i < wrapped.size(); ++i)
            {
                const float lineY = y + static_cast<float> (i) * lineH;
                const float lineW = currentFont.getStringWidthFloat (wrapped[i]);
                if (lineW > maxW && clampedMinScale < 0.999f)
                {
                    const float sx = jlimit (clampedMinScale, 1.0f, maxW / lineW);
                    ScopedSaveState lineSave (*this);
                    addTransform (AffineTransform::translation (-ax, 0.0f)
                                      .followedBy (AffineTransform::scale (sx, 1.0f))
                                      .followedBy (AffineTransform::translation (ax, 0.0f)));
                    drawText (wrapped[i], Rectangle<float> (ax, lineY, maxW / sx, lineH), lineJust, true);
                }
                else
                {
                    drawText (wrapped[i], Rectangle<float> (ax, lineY, maxW, lineH), lineJust, true);
                }
            }
            restoreState();
        }
        void drawFittedText (const String& text, int x, int y, int w, int h, Justification j, int maxLines, float minScale = 0.7f)
        {
            drawFittedText (text, Rectangle<int> (x, y, w, h), j, maxLines, minScale);
        }
        void drawMultiLineText (const String& text, int x, int baselineY, int maxWidth, Justification j = Justification::left, float = 0.0f)
        {
            const int topY = baselineY - roundToInt (currentFont.getAscent());
            drawFittedText (text, Rectangle<int> (x, topY, jmax (1, maxWidth), roundToInt (currentFont.getHeight() * 12.0f)),
                            Justification ((j.getFlags() & (Justification::left | Justification::right | Justification::horizontallyCentred)) | Justification::top), 10);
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
            if (sx == 0 && sy == 0 && sw == img.getWidth() && sh == img.getHeight() && img.rawBuffer() != nullptr)
            {
                active()->drawImage (*img.rawBuffer(), { static_cast<float> (dx), static_cast<float> (dy),
                                                         static_cast<float> (dw), static_cast<float> (dh) });
                return;
            }
            tq::ImageBuffer sub (sw, sh);
            for (int y = 0; y < sh; ++y)
                for (int x = 0; x < sw; ++x)
                {
                    const Colour c = img.getPixelAt (jlimit (0, img.getWidth() - 1, sx + x),
                                                     jlimit (0, img.getHeight() - 1, sy + y));
                    const size_t off = static_cast<size_t> (y * sw + x) * 4u;
                    sub.rgba[off + 0] = c.getRed();
                    sub.rgba[off + 1] = c.getGreen();
                    sub.rgba[off + 2] = c.getBlue();
                    sub.rgba[off + 3] = c.getAlpha();
                }
            active()->drawImage (sub, { static_cast<float> (dx), static_cast<float> (dy),
                                        static_cast<float> (dw), static_cast<float> (dh) });
        }

        void saveState() { if (auto* g = active()) g->saveState(); }
        void restoreState() { if (auto* g = active()) g->restoreState(); }
        void beginTransparencyLayer (float layerOpacity)
        {
            if (auto* parent = active())
            {
                const auto clip = parent->clipBounds();
                if (! clip.isEmpty() && clip.w <= 4096 && clip.h <= 4096)
                {
                    Layer layer;
                    layer.buf = std::make_unique<tq::ImageBuffer>();
                    layer.buf->width = clip.w;
                    layer.buf->height = clip.h;
                    layer.buf->rgba.assign (static_cast<size_t> (clip.w) * static_cast<size_t> (clip.h) * 4u, 0u);
                    layer.canvas = std::make_unique<tq::Canvas> (*layer.buf);
                    layer.canvas->addTransform (parent->currentTransform().followedBy (
                        AffineTransform::translation (static_cast<float> (-clip.x), static_cast<float> (-clip.y))));
                    layer.canvas->setColour (currentColour);
                    layer.physClip = clip;
                    layer.opacity = jlimit (0.0f, 1.0f, layerOpacity);
                    layer.offscreen = true;
                    layerStack.push_back (std::move (layer));
                    return;
                }
                Layer fallback;
                fallback.offscreen = false;
                layerStack.push_back (std::move (fallback));
                saveState();
                setOpacity (parent->currentOpacity() * jlimit (0.0f, 1.0f, layerOpacity));
            }
        }
        void endTransparencyLayer()
        {
            if (layerStack.empty()) return;
            Layer layer = std::move (layerStack.back());
            layerStack.pop_back();
            if (layer.offscreen)
            {
                if (auto* parent = active(); parent != nullptr && layer.buf != nullptr)
                    parent->compositeLayer (*layer.buf, layer.physClip.x, layer.physClip.y, layer.opacity);
            }
            else
            {
                restoreState();
            }
        }
        struct InternalContext
        {
            float scale = 1.0f;
            [[nodiscard]] float getPhysicalPixelScaleFactor() const noexcept { return scale; }
        };
        [[nodiscard]] InternalContext getInternalContext() const noexcept
        {
            if (auto* g = const_cast<Graphics*> (this)->active())
            {
                const auto& xf = g->currentTransform();
                const float s = std::hypot (xf.m00, xf.m10);
                return { s > 1.0e-3f ? s : 1.0f };
            }
            return { 1.0f };
        }
        void reduceClipRegion (Rectangle<int> r) { if (auto* g = active()) g->reduceClipRegion (r); }
        void reduceClipRegion (int x, int y, int w, int h) { reduceClipRegion ({ x, y, w, h }); }
        void reduceClipRegion (const Path& p, const AffineTransform& t = {})
        {
            if (auto* g = active()) g->reduceClipRegion (p, t);
        }
        void addTransform (const AffineTransform& t) { if (auto* g = active()) g->addTransform (t); }
        void setOrigin (int x, int y) { addTransform (AffineTransform::translation (static_cast<float> (x), static_cast<float> (y))); }
        void setOrigin (Point<int> p) { setOrigin (p.x, p.y); }
        [[nodiscard]] bool clipRegionIntersects (Rectangle<int> r) const noexcept
        {
            if (auto* g = const_cast<Graphics*> (this)->active())
                return g->clipIntersects (r);
            return false;
        }
        [[nodiscard]] Rectangle<int> getClipBounds() const noexcept
        {
            if (auto* g = const_cast<Graphics*> (this)->active())
            {
                const auto c = g->clipBounds();
                if (c.isEmpty()) return {};
                const auto& xf = g->currentTransform();
                if (std::abs (xf.m00) > 1e-5f && std::abs (xf.m11) > 1e-5f && std::abs (xf.m01) < 1e-5f && std::abs (xf.m10) < 1e-5f)
                {
                    const int x0 = static_cast<int> (std::floor ((static_cast<float> (c.x) - xf.m02) / xf.m00));
                    const int y0 = static_cast<int> (std::floor ((static_cast<float> (c.y) - xf.m12) / xf.m11));
                    const int x1 = static_cast<int> (std::ceil ((static_cast<float> (c.getRight()) - xf.m02) / xf.m00));
                    const int y1 = static_cast<int> (std::ceil ((static_cast<float> (c.getBottom()) - xf.m12) / xf.m11));
                    return { x0, y0, jmax (0, x1 - x0), jmax (0, y1 - y0) };
                }
                return { 0, 0, g->target().width, g->target().height };
            }
            return {};
        }

        static const tq::FontFace* defaultFontFace();
        static const tq::FontFace* fontFaceFor (const Font& f);
        /** Converts a line-height font size (ascent + descent) to TrueType em-size in pixels. */
        static float emSizeForHeight (const tq::FontFace& face, float heightPx) noexcept
        {
            const auto m = face.metrics();
            const float span = static_cast<float> (m.ascent - m.descent);
            if (span > 1.0f && m.unitsPerEm > 0)
                return heightPx * (static_cast<float> (m.unitsPerEm) / span);
            return heightPx;
        }
       #if TORQ_APPLE
        static Image renderEmojiTextMac (const String& text, int w, int h, float px, Colour colour, Justification j);
       #endif
       #if TORQ_IOS
        static float measureEmojiTextWidthIos (const String& text, float px) noexcept;
       #endif

    private:
        struct Layer
        {
            std::unique_ptr<tq::ImageBuffer> buf;
            std::unique_ptr<tq::Canvas> canvas;
            tq::Rect<int> physClip;
            float opacity = 1.0f;
            bool offscreen = false;
        };
        tq::Canvas* active() noexcept
        {
            for (auto it = layerStack.rbegin(); it != layerStack.rend(); ++it)
                if (it->offscreen && it->canvas != nullptr)
                    return it->canvas.get();
            return externalCanvas ? externalCanvas : ownedCanvas.get();
        }
        std::unique_ptr<tq::Canvas> ownedCanvas;
        tq::Canvas* externalCanvas = nullptr;
        std::vector<Layer> layerStack;
        Font currentFont;
        Colour currentColour = Colours::white;
    };

    inline float Font::getStringWidthFloat (const String& s) const noexcept
    {
        if (s.isEmpty()) return 0.0f;
        const float px = jmax (8.0f, opts.height);
       #if TORQ_IOS
        for (unsigned char c : s.toStdString())
            if (c >= 0xf0u)
                return Graphics::measureEmojiTextWidthIos (s, px);
       #endif
        float w = 0.0f;
        float emPx = px;
        if (const auto* face = Graphics::fontFaceFor (*this))
        {
            emPx = Graphics::emSizeForHeight (*face, px);
            w = face->measureTextWidth (s.toStdString(), emPx);
        }
        else
        {
            w = static_cast<float> (s.length()) * px * 0.50f;
        }
        if (opts.kerning != 0.0f && s.length() > 1)
            w += opts.kerning * emPx * static_cast<float> (s.length() - 1);
        return w;
    }

    inline void GlyphArrangement::draw (const Graphics& gConst) const
    {
        auto& g = const_cast<Graphics&> (gConst);
        const Font savedFont = g.getCurrentFont();
        for (const auto& run : runs)
        {
            g.setFont (run.font);
            if (run.fitted)
            {
                g.drawFittedText (run.text, run.fitBox.toNearestInt(), run.fitJust, run.maxLines);
            }
            else if (std::abs (run.font.getExtraKerningFactor()) > 1.0e-4f && run.text.length() > 1)
            {
                float cx = run.x;
                const float extra = run.font.getExtraKerningFactor() * run.font.getHeight();
                const auto singleFont = run.font.withExtraKerningFactor (0.0f);
                g.setFont (singleFont);
                for (int i = 0; i < run.text.length(); ++i)
                {
                    const String ch = run.text.substring (i, i + 1);
                    g.drawSingleLineText (ch, roundToInt (cx), roundToInt (run.y), Justification::left);
                    cx += singleFont.getStringWidthFloat (ch) + extra;
                }
            }
            else
            {
                g.drawSingleLineText (run.text, roundToInt (run.x), roundToInt (run.y), Justification::left);
            }
        }
        g.setFont (savedFont);
    }

    inline void TextLayout::createLayout (const AttributedString& s, float maxWidth)
    {
        text = s;
        lines.clear();
        const float limitW = jmax (1.0f, maxWidth);
        const auto& full = s.getText();
        const int len = full.length();
        const auto& attrs = s.getAttributes();

        auto styleAt = [&] (int idx) -> std::pair<Font, Colour>
        {
            for (const auto& a : attrs)
                if (a.range.contains (idx))
                    return { a.font, a.colour };
            return { s.getFont(), s.getColour() };
        };

        auto charWidth = [&] (int idx, const Font& f) -> float
        {
            const String ch = full.substring (idx, idx + 1);
            return f.getStringWidthFloat (ch);
        };

        auto attrIndexAt = [&] (int idx) -> int
        {
            for (size_t k = 0; k < attrs.size(); ++k)
                if (attrs[k].range.contains (idx))
                    return static_cast<int> (k);
            return -1;
        };

        const bool wrapWords = (s.getWordWrap() == AttributedString::byWord);
        const bool wrapChars = (s.getWordWrap() == AttributedString::byChar);
        const float extraLeading = jmax (0.0f, s.getLineSpacing());

        float yCursor = 0.0f;
        float maxLineW = 0.0f;

        auto emitLine = [&] (int lineStart, int lineEnd)
        {
            Line line;
            line.stringRange = { lineStart, lineEnd };
            float maxAsc = jmax (8.0f, s.getFont().getHeight()) * 0.8f;
            float maxDesc = jmax (8.0f, s.getFont().getHeight()) * 0.2f;

            // Group contiguous indices sharing the same Attribute span into distinct Runs
            float penX = 0.0f;
            int i = lineStart;
            while (i < lineEnd)
            {
                const int aIdx = attrIndexAt (i);
                const auto [f, c] = styleAt (i);
                maxAsc  = jmax (maxAsc,  jmax (8.0f, f.getHeight()) * 0.8f);
                maxDesc = jmax (maxDesc, jmax (8.0f, f.getHeight()) * 0.2f);
                int j = i + 1;
                while (j < lineEnd && attrIndexAt (j) == aIdx)
                    ++j;

                auto* run = new Run();
                run->stringRange = { i, j };
                run->font = f;
                run->colour = c;
                for (int k = i; k < j; ++k)
                {
                    const float cw = charWidth (k, f);
                    run->glyphs.add ({ static_cast<int> (full[k]), { penX, 0.0f }, cw });
                    penX += cw;
                }
                line.runs.add (run);
                i = j;
            }
            if (line.runs.isEmpty())
            {
                auto* run = new Run();
                run->stringRange = { lineStart, lineEnd };
                run->font = s.getFont();
                run->colour = s.getColour();
                line.runs.add (run);
            }
            line.ascent = maxAsc;
            line.descent = maxDesc;
            line.leading = extraLeading;
            line.lineOrigin = { 0.0f, yCursor + maxAsc };
            maxLineW = jmax (maxLineW, penX);
            yCursor += maxAsc + maxDesc + extraLeading;
            lines.push_back (std::move (line));
        };

        int pos = 0;
        while (pos <= len)
        {
            int paraEnd = pos;
            while (paraEnd < len && full[paraEnd] != '\n') ++paraEnd;

            if (pos == paraEnd)
            {
                emitLine (pos, pos);
            }
            else if (! wrapWords && ! wrapChars)
            {
                emitLine (pos, paraEnd);
            }
            else
            {
                int lineStart = pos;
                while (lineStart < paraEnd)
                {
                    float curW = 0.0f;
                    int lastBreak = -1;
                    int p = lineStart;
                    while (p < paraEnd)
                    {
                        const auto [f, c] = styleAt (p);
                        const float cw = charWidth (p, f);
                        if (curW + cw > limitW && p > lineStart)
                        {
                            if (wrapWords && lastBreak > lineStart)
                                p = lastBreak;
                            break;
                        }
                        curW += cw;
                        if (full[p] == ' ' || full[p] == '\t')
                            lastBreak = p + 1;
                        ++p;
                    }
                    int lineEnd = p;
                    while (lineEnd > lineStart && (full[lineEnd - 1] == ' ' || full[lineEnd - 1] == '\t') && p < paraEnd)
                        --lineEnd;
                    emitLine (lineStart, lineEnd);
                    lineStart = p;
                    while (wrapWords && lineStart < paraEnd && (full[lineStart] == ' ' || full[lineStart] == '\t'))
                        ++lineStart;
                }
            }

            if (paraEnd >= len) break;
            pos = paraEnd + 1;
        }

        width = maxLineW;
        height = jmax (0.0f, yCursor - (lines.empty() ? 0.0f : extraLeading));
    }

    inline void TextLayout::draw (Graphics& g, Rectangle<float> area) const
    {
        if (lines.empty() || area.isEmpty()) return;
        const auto just = text.getJustification();
        const auto& full = text.getText();

        float yOffset = area.getY();
        if (just.testFlags (Justification::verticallyCentred))
            yOffset = area.getY() + (area.getHeight() - height) * 0.5f;
        else if (just.testFlags (Justification::bottom))
            yOffset = area.getBottom() - height;

        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (area.getSmallestIntegerContainer());

        for (const auto& line : lines)
        {
            const float lineW = line.getLineBoundsX().getLength();
            float lineX = area.getX();
            if (just.testFlags (Justification::horizontallyCentred))
                lineX = area.getX() + (area.getWidth() - lineW) * 0.5f;
            else if (just.testFlags (Justification::right))
                lineX = area.getRight() - lineW;

            const float baseY = yOffset + line.lineOrigin.y;
            for (const auto* run : line.runs)
            {
                if (! run || run->stringRange.isEmpty()) continue;
                const String sub = full.substring (run->stringRange.getStart(), run->stringRange.getEnd());
                if (sub.isEmpty()) continue;
                const float runX = lineX + (run->glyphs.isEmpty() ? 0.0f : run->glyphs.getReference (0).anchor.x);
                g.setFont (run->font);
                g.setColour (run->colour);
                g.drawSingleLineText (sub, roundToInt (runX), roundToInt (baseY), Justification::left);
            }
        }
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
