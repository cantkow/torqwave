#include "tq/Graphics.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tq
{
void Path::addRectangle (Rect<float> r)
{
    if (r.isEmpty()) return;
    startNewSubPath (r.x, r.y);
    lineTo (r.getRight(), r.y);
    lineTo (r.getRight(), r.getBottom());
    lineTo (r.x, r.getBottom());
    closeSubPath();
}

void Path::addRoundedRectangle (Rect<float> r, float cornerRadius)
{
    if (r.isEmpty()) return;
    const float rad = min (cornerRadius, min (r.w, r.h) * 0.5f);
    if (rad <= 0.01f)
    {
        addRectangle (r);
        return;
    }

    // Standard cubic Bezier quarter-circle constant k = 4*(sqrt(2)-1)/3
    constexpr float k = 0.5522847498f;
    const float c = rad * k;
    const float x0 = r.x, x1 = r.getRight();
    const float y0 = r.y, y1 = r.getBottom();

    startNewSubPath (x0 + rad, y0);
    lineTo (x1 - rad, y0);
    cubicTo (x1 - rad + c, y0, x1, y0 + rad - c, x1, y0 + rad);
    lineTo (x1, y1 - rad);
    cubicTo (x1, y1 - rad + c, x1 - rad + c, y1, x1 - rad, y1);
    lineTo (x0 + rad, y1);
    cubicTo (x0 + rad - c, y1, x0, y1 - rad + c, x0, y1 - rad);
    lineTo (x0, y0 + rad);
    cubicTo (x0, y0 + rad - c, x0 + rad - c, y0, x0 + rad, y0);
    closeSubPath();
}

void Path::addEllipse (Rect<float> r)
{
    if (r.isEmpty()) return;
    constexpr float k = 0.5522847498f;
    const float rx = r.w * 0.5f, ry = r.h * 0.5f;
    const float cx = r.x + rx, cy = r.y + ry;
    const float kx = rx * k, ky = ry * k;

    startNewSubPath (cx, cy - ry);
    cubicTo (cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
    cubicTo (cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
    cubicTo (cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
    cubicTo (cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
    closeSubPath();
}

Colour ColourGradient::sampleAt (float t) const noexcept
{
    if (stops.empty()) return Colour (0xff000000u);
    if (stops.size() == 1 || t <= stops.front().pos) return stops.front().colour;
    if (t >= stops.back().pos) return stops.back().colour;

    for (size_t i = 0; i + 1 < stops.size(); ++i)
    {
        if (t >= stops[i].pos && t <= stops[i + 1].pos)
        {
            const float span = max (1e-6f, stops[i + 1].pos - stops[i].pos);
            return stops[i].colour.interpolatedWith (stops[i + 1].colour, (t - stops[i].pos) / span);
        }
    }
    return stops.back().colour;
}

//==============================================================================
namespace
{
    void flattenQuadratic (Point<float> p0, Point<float> p1, Point<float> p2,
                           std::vector<Point<float>>& out, int depth = 0)
    {
        const float dx = p2.x - p0.x, dy = p2.y - p0.y;
        const float d = std::abs ((p1.x - p2.x) * dy - (p1.y - p2.y) * dx);
        const float len2 = dx * dx + dy * dy;
        if (depth >= 10 || d * d <= 0.0625f * max (1.0f, len2))
        {
            out.push_back (p2);
            return;
        }
        const Point<float> p01 = (p0 + p1) * 0.5f;
        const Point<float> p12 = (p1 + p2) * 0.5f;
        const Point<float> p012 = (p01 + p12) * 0.5f;
        flattenQuadratic (p0, p01, p012, out, depth + 1);
        flattenQuadratic (p012, p12, p2, out, depth + 1);
    }

    void flattenCubic (Point<float> p0, Point<float> p1, Point<float> p2, Point<float> p3,
                       std::vector<Point<float>>& out, int depth = 0)
    {
        const float dx = p3.x - p0.x, dy = p3.y - p0.y;
        const float d1 = std::abs ((p1.x - p3.x) * dy - (p1.y - p3.y) * dx);
        const float d2 = std::abs ((p2.x - p3.x) * dy - (p2.y - p3.y) * dx);
        const float len2 = dx * dx + dy * dy;
        if (depth >= 10 || (d1 + d2) * (d1 + d2) <= 0.0625f * max (1.0f, len2))
        {
            out.push_back (p3);
            return;
        }
        const Point<float> p01 = (p0 + p1) * 0.5f;
        const Point<float> p12 = (p1 + p2) * 0.5f;
        const Point<float> p23 = (p2 + p3) * 0.5f;
        const Point<float> p012 = (p01 + p12) * 0.5f;
        const Point<float> p123 = (p12 + p23) * 0.5f;
        const Point<float> p0123 = (p012 + p123) * 0.5f;
        flattenCubic (p0, p01, p012, p0123, out, depth + 1);
        flattenCubic (p0123, p123, p23, p3, out, depth + 1);
    }

    struct FlattenedSubPath
    {
        std::vector<Point<float>> pts;
        bool closed = false;
    };

    std::vector<FlattenedSubPath> flattenPath (const Path& path, const AffineTransform& xf)
    {
        std::vector<FlattenedSubPath> result;
        Point<float> cur {};

        for (const auto& s : path.segments())
        {
            switch (s.cmd)
            {
                case Path::Cmd::moveTo:
                {
                    cur = xf.transformPoint (s.p1);
                    result.push_back ({ { cur }, false });
                    break;
                }
                case Path::Cmd::lineTo:
                {
                    if (result.empty()) result.push_back ({ { cur }, false });
                    cur = xf.transformPoint (s.p1);
                    result.back().pts.push_back (cur);
                    break;
                }
                case Path::Cmd::quadTo:
                {
                    if (result.empty()) result.push_back ({ { cur }, false });
                    const auto c1 = xf.transformPoint (s.p1);
                    const auto p2 = xf.transformPoint (s.p2);
                    flattenQuadratic (cur, c1, p2, result.back().pts);
                    cur = p2;
                    break;
                }
                case Path::Cmd::cubicTo:
                {
                    if (result.empty()) result.push_back ({ { cur }, false });
                    const auto c1 = xf.transformPoint (s.p1);
                    const auto c2 = xf.transformPoint (s.p2);
                    const auto p3 = xf.transformPoint (s.p3);
                    flattenCubic (cur, c1, c2, p3, result.back().pts);
                    cur = p3;
                    break;
                }
                case Path::Cmd::close:
                {
                    if (! result.empty())
                        result.back().closed = true;
                    break;
                }
            }
        }
        return result;
    }

    // Expands a polyline into a thick quad ribbon + round join/cap polygons
    void addStrokeRibbon (const std::vector<Point<float>>& pts, bool closed, float halfW,
                          std::vector<std::vector<Point<float>>>& outPolys)
    {
        if (pts.size() < 2 || halfW <= 0.0f)
            return;

        auto pushCap = [&] (Point<float> pt)
        {
            if (halfW < 0.25f) return;
            std::vector<Point<float>> cap;
            cap.reserve (8);
            for (int k = 0; k < 8; ++k)
            {
                const float ang = static_cast<float> (twoPi * k / 8.0);
                cap.push_back ({ pt.x + std::cos (ang) * halfW, pt.y + std::sin (ang) * halfW });
            }
            outPolys.push_back (std::move (cap));
        };

        if (! closed)
            pushCap (pts.front());

        const size_t segCount = closed ? pts.size() : (pts.size() - 1);
        for (size_t i = 0; i < segCount; ++i)
        {
            const Point<float> a = pts[i];
            const Point<float> b = pts[(i + 1) % pts.size()];
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float len = std::hypot (dx, dy);
            if (len < 1e-5f)
                continue;
            const float nx = (-dy / len) * halfW;
            const float ny = ( dx / len) * halfW;

            // Clockwise in Y-down screen coordinates so winding matches the round join/cap 8-gons (+1)
            // and overlapping joints accumulate cleanly under non-zero winding instead of cancelling out.
            outPolys.push_back ({
                { a.x - nx, a.y - ny },
                { b.x - nx, b.y - ny },
                { b.x + nx, b.y + ny },
                { a.x + nx, a.y + ny }
            });

            // Add small 8-gon round cap/join at joint vertices for crisp corners
            pushCap (b);
        }
    }
    inline uint32_t div255 (uint32_t x) noexcept
    {
        const uint32_t t = x + 128u;
        return (t + (t >> 8)) >> 8;
    }

    inline uint32_t packRgba (uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
    {
        return static_cast<uint32_t> (r)
             | (static_cast<uint32_t> (g) << 8)
             | (static_cast<uint32_t> (b) << 16)
             | (static_cast<uint32_t> (a) << 24);
    }

    void fillSolidPixels (ImageBuffer& img, int x0, int y0, int x1, int y1, Colour src, uint32_t op255) noexcept
    {
        if (x0 >= x1 || y0 >= y1) return;
        const uint32_t sa = div255 (static_cast<uint32_t> (src.getAlpha()) * op255);
        if (sa == 0) return;

        const uint8_t sr = src.getRed(), sg = src.getGreen(), sb = src.getBlue();
        const int stride = img.width;
        const int count = x1 - x0;

        if (sa >= 255u)
        {
            const uint32_t px = packRgba (sr, sg, sb, 255u);
            for (int y = y0; y < y1; ++y)
            {
                uint32_t* row = reinterpret_cast<uint32_t*> (img.rgba.data()) + static_cast<size_t> (y) * static_cast<size_t> (stride) + static_cast<size_t> (x0);
                for (int i = 0; i < count; ++i)
                    row[i] = px;
            }
            return;
        }

        const uint32_t invA = 255u - sa;
        const uint32_t srA = static_cast<uint32_t> (sr) * sa;
        const uint32_t sgA = static_cast<uint32_t> (sg) * sa;
        const uint32_t sbA = static_cast<uint32_t> (sb) * sa;
        for (int y = y0; y < y1; ++y)
        {
            uint8_t* dst = img.rgba.data() + (static_cast<size_t> (y) * static_cast<size_t> (stride) + static_cast<size_t> (x0)) * 4u;
            for (int i = 0; i < count; ++i, dst += 4)
            {
                dst[0] = static_cast<uint8_t> (div255 (srA + dst[0] * invA));
                dst[1] = static_cast<uint8_t> (div255 (sgA + dst[1] * invA));
                dst[2] = static_cast<uint8_t> (div255 (sbA + dst[2] * invA));
                dst[3] = static_cast<uint8_t> (sa + div255 (dst[3] * invA));
            }
        }
    }
}

Canvas::Canvas (ImageBuffer& target)
    : img (target)
{
    state.clip = { 0, 0, target.width, target.height };
}

void Canvas::saveState()
{
    stack.push_back (state);
}

void Canvas::restoreState()
{
    if (! stack.empty())
    {
        state = stack.back();
        stack.pop_back();
    }
}

void Canvas::reduceClipRegion (Rect<int> rect)
{
    const auto p0 = state.transform.transformPoint ({ static_cast<float> (rect.x), static_cast<float> (rect.y) });
    const auto p1 = state.transform.transformPoint ({ static_cast<float> (rect.getRight()), static_cast<float> (rect.getBottom()) });
    const Rect<int> mapped {
        static_cast<int> (std::floor (min (p0.x, p1.x))),
        static_cast<int> (std::floor (min (p0.y, p1.y))),
        static_cast<int> (std::ceil (std::abs (p1.x - p0.x))),
        static_cast<int> (std::ceil (std::abs (p1.y - p0.y)))
    };
    state.clip = state.clip.getIntersection (mapped);
}

void Canvas::reduceClipRegion (const Path& path, const AffineTransform& extra)
{
    if (state.clip.isEmpty() || path.isEmpty())
    {
        state.clip = {};
        return;
    }
    const auto combined = extra.followedBy (state.transform);
    const auto b = path.getBounds();
    const auto p0 = combined.transformPoint ({ b.x, b.y });
    const auto p1 = combined.transformPoint ({ b.getRight(), b.y });
    const auto p2 = combined.transformPoint ({ b.x, b.getBottom() });
    const auto p3 = combined.transformPoint ({ b.getRight(), b.getBottom() });
    const float minX = min (min (p0.x, p1.x), min (p2.x, p3.x));
    const float minY = min (min (p0.y, p1.y), min (p2.y, p3.y));
    const float maxX = max (max (p0.x, p1.x), max (p2.x, p3.x));
    const float maxY = max (max (p0.y, p1.y), max (p2.y, p3.y));
    const Rect<int> mapped {
        static_cast<int> (std::floor (minX)),
        static_cast<int> (std::floor (minY)),
        static_cast<int> (std::ceil (maxX)) - static_cast<int> (std::floor (minX)),
        static_cast<int> (std::ceil (maxY)) - static_cast<int> (std::floor (minY))
    };
    const auto newClip = state.clip.getIntersection (mapped);
    if (newClip.isEmpty())
    {
        state.clip = {};
        state.clipMask.reset();
        return;
    }

    auto maskBuf = std::make_shared<ImageBuffer>();
    maskBuf->width = newClip.w;
    maskBuf->height = newClip.h;
    maskBuf->rgba.assign (static_cast<size_t> (newClip.w) * static_cast<size_t> (newClip.h) * 4u, 0u);
    {
        Canvas mc (*maskBuf);
        mc.addTransform (combined.followedBy (AffineTransform::translation (static_cast<float> (-newClip.x), static_cast<float> (-newClip.y))));
        mc.setColour (Colour (0xffffffffu));
        mc.fillPath (path);
    }
    if (state.clipMask != nullptr && state.clipMask->isValid())
    {
        const auto& prev = *state.clipMask;
        const auto& pb = state.clipMaskBounds;
        for (int y = 0; y < newClip.h; ++y)
        {
            const int py = newClip.y + y - pb.y;
            for (int x = 0; x < newClip.w; ++x)
            {
                const int px = newClip.x + x - pb.x;
                uint8_t prevA = 0;
                if (px >= 0 && px < prev.width && py >= 0 && py < prev.height)
                    prevA = prev.rgba[static_cast<size_t> (py * prev.width + px) * 4u + 3u];
                uint8_t& dstA = maskBuf->rgba[static_cast<size_t> (y * newClip.w + x) * 4u + 3u];
                dstA = static_cast<uint8_t> (div255 (static_cast<uint32_t> (dstA) * static_cast<uint32_t> (prevA)));
            }
        }
    }
    state.clip = newClip;
    state.clipMask = std::move (maskBuf);
    state.clipMaskBounds = newClip;
}

bool Canvas::clipIntersects (Rect<int> rect) const noexcept
{
    if (state.clip.isEmpty() || rect.isEmpty()) return false;
    const auto p0 = state.transform.transformPoint ({ static_cast<float> (rect.x), static_cast<float> (rect.y) });
    const auto p1 = state.transform.transformPoint ({ static_cast<float> (rect.getRight()), static_cast<float> (rect.getBottom()) });
    const int x0 = static_cast<int> (std::floor (min (p0.x, p1.x)));
    const int y0 = static_cast<int> (std::floor (min (p0.y, p1.y)));
    const int x1 = static_cast<int> (std::ceil (max (p0.x, p1.x)));
    const int y1 = static_cast<int> (std::ceil (max (p0.y, p1.y)));
    return x0 < state.clip.getRight() && x1 > state.clip.getX()
        && y0 < state.clip.getBottom() && y1 > state.clip.getY();
}

void Canvas::addTransform (const AffineTransform& t)
{
    state.transform = t.followedBy (state.transform);
}

void Canvas::setColour (Colour c) noexcept
{
    state.colour = c;
    state.useGradient = false;
}

void Canvas::setGradient (ColourGradient grad)
{
    state.gradient = std::move (grad);
    state.useGradient = true;
}

void Canvas::setOpacity (float alpha) noexcept
{
    state.opacity = clamp (0.0f, 1.0f, alpha);
}

Colour Canvas::evalBrushAt (float x, float y) const noexcept
{
    if (! state.useGradient)
        return state.colour;

    const auto& g = state.gradient;
    const auto tp1 = state.transform.transformPoint (g.p1);
    const auto tp2 = state.transform.transformPoint (g.p2);
    const float dx = tp2.x - tp1.x;
    const float dy = tp2.y - tp1.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1e-6f)
        return g.sampleAt (0.0f);

    float t = 0.0f;
    if (g.isRadial)
        t = std::hypot (x - tp1.x, y - tp1.y) / std::sqrt (len2);
    else
        t = ((x - tp1.x) * dx + (y - tp1.y) * dy) / len2;

    return g.sampleAt (clamp (0.0f, 1.0f, t));
}

void Canvas::blendPixel (int x, int y, Colour src, uint8_t coverage) noexcept
{
    if (! state.clip.contains (x, y) || coverage == 0)
        return;

    if (state.clipMask != nullptr && state.clipMask->isValid())
    {
        const int mx = x - state.clipMaskBounds.x;
        const int my = y - state.clipMaskBounds.y;
        if (mx < 0 || mx >= state.clipMask->width || my < 0 || my >= state.clipMask->height)
            return;
        const uint8_t maskA = state.clipMask->rgba[static_cast<size_t> (my * state.clipMask->width + mx) * 4u + 3u];
        if (maskA == 0)
            return;
        if (maskA < 255u)
            coverage = static_cast<uint8_t> (div255 (static_cast<uint32_t> (coverage) * static_cast<uint32_t> (maskA)));
        if (coverage == 0)
            return;
    }

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
    const uint32_t sa = div255 (div255 (static_cast<uint32_t> (src.getAlpha()) * static_cast<uint32_t> (coverage)) * op255);
    if (sa == 0)
        return;

    uint8_t* dst = img.rgba.data() + static_cast<size_t> (y * img.width + x) * 4u;
    if (sa >= 255u)
    {
        dst[0] = src.getRed();
        dst[1] = src.getGreen();
        dst[2] = src.getBlue();
        dst[3] = 255u;
        return;
    }

    const uint32_t invA = 255u - sa;
    dst[0] = static_cast<uint8_t> (div255 (src.getRed()   * sa + dst[0] * invA));
    dst[1] = static_cast<uint8_t> (div255 (src.getGreen() * sa + dst[1] * invA));
    dst[2] = static_cast<uint8_t> (div255 (src.getBlue()  * sa + dst[2] * invA));
    dst[3] = static_cast<uint8_t> (sa + div255 (dst[3] * invA));
}

void Canvas::blitAlphaMask (int dstX, int dstY, int maskW, int maskH, const uint8_t* alphaMask) noexcept
{
    if (! img.isValid() || ! alphaMask || maskW <= 0 || maskH <= 0 || state.clip.isEmpty())
        return;

    const int x0 = max (dstX, state.clip.getX());
    const int y0 = max (dstY, state.clip.getY());
    const int x1 = min (dstX + maskW, state.clip.getRight());
    const int y1 = min (dstY + maskH, state.clip.getBottom());
    if (x0 >= x1 || y0 >= y1) return;

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
    if (op255 == 0) return;

    const bool solid = ! state.useGradient && state.clipMask == nullptr;
    const uint32_t baseA = solid ? div255 (static_cast<uint32_t> (state.colour.getAlpha()) * op255) : op255;
    if (solid && baseA == 0) return;
    const uint8_t sr = state.colour.getRed(), sg = state.colour.getGreen(), sb = state.colour.getBlue();

    for (int y = y0; y < y1; ++y)
    {
        const uint8_t* mrow = alphaMask + static_cast<size_t> (y - dstY) * static_cast<size_t> (maskW) + static_cast<size_t> (x0 - dstX);
        uint8_t* dst = img.rgba.data() + (static_cast<size_t> (y) * static_cast<size_t> (img.width) + static_cast<size_t> (x0)) * 4u;
        const int n = x1 - x0;
        if (solid)
        {
            for (int i = 0; i < n; ++i, dst += 4)
            {
                const uint32_t cov = mrow[i];
                if (cov == 0) continue;
                const uint32_t sa = div255 (baseA * cov);
                if (sa == 0) continue;
                if (sa >= 255u)
                {
                    dst[0] = sr; dst[1] = sg; dst[2] = sb; dst[3] = 255u;
                }
                else
                {
                    const uint32_t invA = 255u - sa;
                    dst[0] = static_cast<uint8_t> (div255 (sr * sa + dst[0] * invA));
                    dst[1] = static_cast<uint8_t> (div255 (sg * sa + dst[1] * invA));
                    dst[2] = static_cast<uint8_t> (div255 (sb * sa + dst[2] * invA));
                    dst[3] = static_cast<uint8_t> (sa + div255 (dst[3] * invA));
                }
            }
        }
        else
        {
            for (int i = 0; i < n; ++i)
            {
                const uint8_t cov = mrow[i];
                if (cov == 0) continue;
                blendPixel (x0 + i, y, evalBrushAt (static_cast<float> (x0 + i) + 0.5f, static_cast<float> (y) + 0.5f), cov);
            }
        }
    }
}

void Canvas::fillAll (Colour c)
{
    if (! img.isValid() || state.clip.isEmpty())
        return;

    if (state.clipMask != nullptr)
    {
        for (int y = state.clip.getY(); y < state.clip.getBottom(); ++y)
            for (int x = state.clip.getX(); x < state.clip.getRight(); ++x)
                blendPixel (x, y, c, 255u);
        return;
    }

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
    fillSolidPixels (img, state.clip.getX(), state.clip.getY(), state.clip.getRight(), state.clip.getBottom(), c, op255);
}

void Canvas::rasterizePolygons (const std::vector<std::vector<Point<float>>>& polys, bool nonZeroWinding)
{
    if (! img.isValid() || state.clip.isEmpty() || polys.empty())
        return;

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
    if (op255 == 0) return;
    const bool solid = ! state.useGradient && state.clipMask == nullptr;
    const uint32_t solidBaseA = solid ? div255 (static_cast<uint32_t> (state.colour.getAlpha()) * op255) : op255;
    if (solid && solidBaseA == 0) return;

    struct Edge
    {
        float x0, y0, x1, y1, invDy;
        int dir;
    };

    std::vector<Edge> edges;
    float minX = static_cast<float> (state.clip.getRight());
    float maxX = static_cast<float> (state.clip.getX());
    float minY = static_cast<float> (state.clip.getBottom());
    float maxY = static_cast<float> (state.clip.getY());

    for (const auto& poly : polys)
    {
        if (poly.size() < 3) continue;
        for (size_t i = 0; i < poly.size(); ++i)
        {
            Point<float> a = poly[i];
            Point<float> b = poly[(i + 1) % poly.size()];
            minX = min (minX, min (a.x, b.x));
            maxX = max (maxX, max (a.x, b.x));
            if (std::abs (a.y - b.y) < 1e-6f) continue;

            int dir = 1;
            if (a.y > b.y) { std::swap (a, b); dir = -1; }
            minY = min (minY, a.y);
            maxY = max (maxY, b.y);
            edges.push_back ({ a.x, a.y, b.x, b.y, (b.x - a.x) / (b.y - a.y), dir });
        }
    }

    if (edges.empty())
        return;

    const int yStart = clamp (state.clip.getY(), state.clip.getBottom(), static_cast<int> (std::floor (minY)));
    const int yEnd   = clamp (state.clip.getY(), state.clip.getBottom(), static_cast<int> (std::ceil (maxY)));
    const int xStart = clamp (state.clip.getX(), state.clip.getRight(), static_cast<int> (std::floor (minX)));
    const int xEnd   = clamp (state.clip.getX(), state.clip.getRight(), static_cast<int> (std::ceil (maxX)));
    const int spanW  = xEnd - xStart;
    if (spanW <= 0 || yStart >= yEnd)
        return;

    // 4x vertical supersampling + analytic horizontal coverage per scanline (tightly bounded to [xStart, xEnd))
    constexpr int kSubY = 4;
    std::vector<float> cov (static_cast<size_t> (spanW), 0.0f);

    struct Hit { float x; int dir; };
    std::vector<Hit> hits;
    hits.reserve (edges.size());

    const uint8_t sr = state.colour.getRed(), sg = state.colour.getGreen(), sb = state.colour.getBlue();
    const float fxStart = static_cast<float> (xStart);
    const float fxEnd   = static_cast<float> (xEnd);

    for (int y = yStart; y < yEnd; ++y)
    {
        std::fill (cov.begin(), cov.end(), 0.0f);

        for (int sy = 0; sy < kSubY; ++sy)
        {
            const float sampleY = static_cast<float> (y) + (static_cast<float> (sy) + 0.5f) / static_cast<float> (kSubY);
            hits.clear();

            for (const auto& e : edges)
                if (sampleY >= e.y0 && sampleY < e.y1)
                    hits.push_back ({ e.x0 + (sampleY - e.y0) * e.invDy, e.dir });

            if (hits.size() < 2)
                continue;

            std::sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.x < b.x; });

            int winding = 0;
            for (size_t i = 0; i + 1 < hits.size(); ++i)
            {
                winding += hits[i].dir;
                const bool inside = nonZeroWinding ? (winding != 0) : ((winding & 1) != 0);
                if (inside)
                {
                    const float xL = clamp (fxStart, fxEnd, hits[i].x);
                    const float xR = clamp (fxStart, fxEnd, hits[i + 1].x);
                    if (xR <= xL) continue;

                    const int ix0 = static_cast<int> (std::floor (xL));
                    const int ix1 = static_cast<int> (std::floor (xR));

                    if (ix0 == ix1)
                    {
                        if (ix0 >= xStart && ix0 < xEnd)
                            cov[static_cast<size_t> (ix0 - xStart)] += (xR - xL);
                    }
                    else
                    {
                        if (ix0 >= xStart && ix0 < xEnd)
                            cov[static_cast<size_t> (ix0 - xStart)] += (static_cast<float> (ix0 + 1) - xL);
                        const int f0 = max (xStart, ix0 + 1) - xStart;
                        const int f1 = min (xEnd, ix1) - xStart;
                        for (int k = f0; k < f1; ++k)
                            cov[static_cast<size_t> (k)] += 1.0f;
                        if (ix1 >= xStart && ix1 < xEnd)
                            cov[static_cast<size_t> (ix1 - xStart)] += (xR - static_cast<float> (ix1));
                    }
                }
            }
        }

        constexpr float invSub = 255.0f / static_cast<float> (kSubY);
        if (solid)
        {
            uint8_t* dst = img.rgba.data() + (static_cast<size_t> (y) * static_cast<size_t> (img.width) + static_cast<size_t> (xStart)) * 4u;
            for (int i = 0; i < spanW; ++i, dst += 4)
            {
                const float c = cov[static_cast<size_t> (i)];
                if (c <= 0.0f) continue;
                const uint32_t alpha = static_cast<uint32_t> (clamp (0, 255, static_cast<int> (c * invSub + 0.5f)));
                const uint32_t sa = div255 (solidBaseA * alpha);
                if (sa == 0) continue;
                if (sa >= 255u)
                {
                    dst[0] = sr; dst[1] = sg; dst[2] = sb; dst[3] = 255u;
                }
                else
                {
                    const uint32_t invA = 255u - sa;
                    dst[0] = static_cast<uint8_t> (div255 (sr * sa + dst[0] * invA));
                    dst[1] = static_cast<uint8_t> (div255 (sg * sa + dst[1] * invA));
                    dst[2] = static_cast<uint8_t> (div255 (sb * sa + dst[2] * invA));
                    dst[3] = static_cast<uint8_t> (sa + div255 (dst[3] * invA));
                }
            }
        }
        else
        {
            for (int i = 0; i < spanW; ++i)
            {
                const float c = cov[static_cast<size_t> (i)];
                if (c > 0.0f)
                {
                    const int px = xStart + i;
                    const uint8_t alpha = static_cast<uint8_t> (clamp (0, 255, static_cast<int> (c * invSub + 0.5f)));
                    blendPixel (px, y, evalBrushAt (static_cast<float> (px) + 0.5f, static_cast<float> (y) + 0.5f), alpha);
                }
            }
        }
    }
}

void Canvas::fillPath (const Path& path)
{
    const auto subs = flattenPath (path, state.transform);
    std::vector<std::vector<Point<float>>> polys;
    polys.reserve (subs.size());
    for (const auto& s : subs)
        if (s.pts.size() >= 3)
            polys.push_back (s.pts);
    rasterizePolygons (polys, path.isUsingNonZeroWinding());
}

void Canvas::strokePath (const Path& path, float thickness)
{
    if (thickness <= 0.0f) return;
    const float sx = std::hypot (state.transform.m00, state.transform.m10);
    const float sy = std::hypot (state.transform.m01, state.transform.m11);
    const float scale = max (0.01f, 0.5f * (sx + sy));
    const auto subs = flattenPath (path, state.transform);
    std::vector<std::vector<Point<float>>> polys;
    for (const auto& s : subs)
        addStrokeRibbon (s.pts, s.closed, thickness * scale * 0.5f, polys);
    rasterizePolygons (polys, true);
}

void Canvas::fillRect (Rect<float> r)
{
    if (! img.isValid() || state.clip.isEmpty() || r.isEmpty())
        return;

    // Fast path for axis-aligned solid rectangles (eliminates 4x scanline polygon overhead)
    const auto& xf = state.transform;
    if (! state.useGradient && state.clipMask == nullptr && std::abs (xf.m01) < 1e-6f && std::abs (xf.m10) < 1e-6f)
    {
        const auto p0 = xf.transformPoint ({ r.x, r.y });
        const auto p1 = xf.transformPoint ({ r.getRight(), r.getBottom() });
        const float fx0 = min (p0.x, p1.x), fx1 = max (p0.x, p1.x);
        const float fy0 = min (p0.y, p1.y), fy1 = max (p0.y, p1.y);
        const int ix0 = max (state.clip.getX(), static_cast<int> (std::floor (fx0 + 0.001f)));
        const int iy0 = max (state.clip.getY(), static_cast<int> (std::floor (fy0 + 0.001f)));
        const int ix1 = min (state.clip.getRight(), static_cast<int> (std::ceil (fx1 - 0.001f)));
        const int iy1 = min (state.clip.getBottom(), static_cast<int> (std::ceil (fy1 - 0.001f)));
        if (ix0 < ix1 && iy0 < iy1)
        {
            const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
            fillSolidPixels (img, ix0, iy0, ix1, iy1, state.colour, op255);
        }
        return;
    }

    Path p;
    p.addRectangle (r);
    fillPath (p);
}

void Canvas::drawRect (Rect<float> r, float lineThickness)
{
    if (r.isEmpty() || lineThickness <= 0.0f) return;
    const auto& xf = state.transform;
    if (! state.useGradient && std::abs (xf.m01) < 1e-6f && std::abs (xf.m10) < 1e-6f)
    {
        const float t = min (lineThickness, min (r.w, r.h) * 0.5f);
        fillRect ({ r.x, r.y, r.w, t });
        fillRect ({ r.x, r.getBottom() - t, r.w, t });
        if (r.h > 2.0f * t)
        {
            fillRect ({ r.x, r.y + t, t, r.h - 2.0f * t });
            fillRect ({ r.getRight() - t, r.y + t, t, r.h - 2.0f * t });
        }
        return;
    }
    Path p;
    p.addRectangle (r.reduced (lineThickness * 0.5f));
    strokePath (p, lineThickness);
}

void Canvas::fillRoundedRectangle (Rect<float> r, float cornerRadius)
{
    if (cornerRadius <= 0.05f)
    {
        fillRect (r);
        return;
    }
    Path p;
    p.addRoundedRectangle (r, cornerRadius);
    fillPath (p);
}

void Canvas::drawRoundedRectangle (Rect<float> r, float cornerRadius, float lineThickness)
{
    if (cornerRadius <= 0.05f)
    {
        drawRect (r, lineThickness);
        return;
    }
    Path p;
    p.addRoundedRectangle (r.reduced (lineThickness * 0.5f), max (0.0f, cornerRadius - lineThickness * 0.5f));
    strokePath (p, lineThickness);
}

void Canvas::fillEllipse (Rect<float> r)
{
    Path p;
    p.addEllipse (r);
    fillPath (p);
}

void Canvas::drawEllipse (Rect<float> r, float lineThickness)
{
    Path p;
    p.addEllipse (r.reduced (lineThickness * 0.5f));
    strokePath (p, lineThickness);
}

void Canvas::drawLine (float x1, float y1, float x2, float y2, float thickness)
{
    if (thickness <= 0.0f) return;
    if (std::abs (y1 - y2) < 1e-4f)
    {
        fillRect ({ min (x1, x2), y1 - thickness * 0.5f, std::abs (x2 - x1), thickness });
        return;
    }
    if (std::abs (x1 - x2) < 1e-4f)
    {
        fillRect ({ x1 - thickness * 0.5f, min (y1, y2), thickness, std::abs (y2 - y1) });
        return;
    }
    Path p;
    p.startNewSubPath (x1, y1);
    p.lineTo (x2, y2);
    strokePath (p, thickness);
}

void Canvas::drawHorizontalLine (int y, float left, float right)
{
    fillRect ({ left, static_cast<float> (y), max (0.0f, right - left), 1.0f });
}

void Canvas::drawVerticalLine (int x, float top, float bottom)
{
    fillRect ({ static_cast<float> (x), top, 1.0f, max (0.0f, bottom - top) });
}

void Canvas::drawImage (const ImageBuffer& src, Rect<float> destRect)
{
    if (! src.isValid() || ! img.isValid() || destRect.isEmpty() || state.clip.isEmpty())
        return;

    const auto p0 = state.transform.transformPoint ({ destRect.x, destRect.y });
    const auto p1 = state.transform.transformPoint ({ destRect.getRight(), destRect.getBottom() });
    const Rect<float> mapped {
        min (p0.x, p1.x), min (p0.y, p1.y),
        std::abs (p1.x - p0.x), std::abs (p1.y - p0.y)
    };
    if (mapped.isEmpty())
        return;

    const int x0 = max (state.clip.getX(), static_cast<int> (std::floor (mapped.x)));
    const int y0 = max (state.clip.getY(), static_cast<int> (std::floor (mapped.y)));
    const int x1 = min (state.clip.getRight(), static_cast<int> (std::ceil (mapped.getRight())));
    const int y1 = min (state.clip.getBottom(), static_cast<int> (std::ceil (mapped.getBottom())));
    if (x0 >= x1 || y0 >= y1) return;

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (state.opacity * 255.0f));
    if (op255 == 0) return;

    // Fast fixed-point 16.16 nearest-step blit (exact 1:1 when unscaled)
    const int64_t stepX = static_cast<int64_t> ((static_cast<double> (src.width) / static_cast<double> (mapped.w)) * 65536.0);
    const int64_t stepY = static_cast<int64_t> ((static_cast<double> (src.height) / static_cast<double> (mapped.h)) * 65536.0);
    const int64_t startU = static_cast<int64_t> (((static_cast<double> (x0) + 0.5 - static_cast<double> (mapped.x)) / static_cast<double> (mapped.w)) * static_cast<double> (src.width) * 65536.0);
    const int64_t startV = static_cast<int64_t> (((static_cast<double> (y0) + 0.5 - static_cast<double> (mapped.y)) / static_cast<double> (mapped.h)) * static_cast<double> (src.height) * 65536.0);
    const int maxSx = src.width - 1;
    const int maxSy = src.height - 1;

    int64_t v = startV;
    for (int y = y0; y < y1; ++y, v += stepY)
    {
        const int sy = clamp (0, maxSy, static_cast<int> (v >> 16));
        const uint8_t* srcRow = src.rgba.data() + static_cast<size_t> (sy) * static_cast<size_t> (src.width) * 4u;
        uint8_t* dst = img.rgba.data() + (static_cast<size_t> (y) * static_cast<size_t> (img.width) + static_cast<size_t> (x0)) * 4u;
        int64_t u = startU;
        for (int x = x0; x < x1; ++x, u += stepX, dst += 4)
        {
            const int sx = clamp (0, maxSx, static_cast<int> (u >> 16));
            const uint8_t* sp = srcRow + static_cast<size_t> (sx) * 4u;
            const uint32_t sa = (op255 >= 255u) ? static_cast<uint32_t> (sp[3]) : div255 (static_cast<uint32_t> (sp[3]) * op255);
            if (sa == 0) continue;
            if (sa >= 255u)
            {
                dst[0] = sp[0]; dst[1] = sp[1]; dst[2] = sp[2]; dst[3] = 255u;
            }
            else
            {
                const uint32_t invA = 255u - sa;
                dst[0] = static_cast<uint8_t> (div255 (sp[0] * sa + dst[0] * invA));
                dst[1] = static_cast<uint8_t> (div255 (sp[1] * sa + dst[1] * invA));
                dst[2] = static_cast<uint8_t> (div255 (sp[2] * sa + dst[2] * invA));
                dst[3] = static_cast<uint8_t> (sa + div255 (dst[3] * invA));
            }
        }
    }
}

void Canvas::compositeLayer (const ImageBuffer& layer, int dstX, int dstY, float layerOpacity)
{
    if (! layer.isValid() || ! img.isValid() || state.clip.isEmpty())
        return;

    const uint32_t op255 = static_cast<uint32_t> (roundToInt (clamp (0.0f, 1.0f, layerOpacity) * state.opacity * 255.0f));
    if (op255 == 0) return;

    const int x0 = max (state.clip.getX(), dstX);
    const int y0 = max (state.clip.getY(), dstY);
    const int x1 = min (state.clip.getRight(), dstX + layer.width);
    const int y1 = min (state.clip.getBottom(), dstY + layer.height);
    if (x0 >= x1 || y0 >= y1) return;

    for (int y = y0; y < y1; ++y)
    {
        const uint8_t* sp = layer.rgba.data() + (static_cast<size_t> (y - dstY) * static_cast<size_t> (layer.width) + static_cast<size_t> (x0 - dstX)) * 4u;
        uint8_t* dst = img.rgba.data() + (static_cast<size_t> (y) * static_cast<size_t> (img.width) + static_cast<size_t> (x0)) * 4u;
        for (int x = x0; x < x1; ++x, sp += 4, dst += 4)
        {
            if (sp[3] == 0) continue;
            // Offscreen layer pixels accumulated on a zeroed RGBA buffer are premultiplied by sp[3].
            const uint32_t sa = (op255 >= 255u) ? static_cast<uint32_t> (sp[3]) : div255 (static_cast<uint32_t> (sp[3]) * op255);
            if (sa == 0) continue;
            if (sa >= 255u)
            {
                dst[0] = sp[0]; dst[1] = sp[1]; dst[2] = sp[2]; dst[3] = 255u;
            }
            else
            {
                const uint32_t sr = (op255 >= 255u) ? static_cast<uint32_t> (sp[0]) : div255 (static_cast<uint32_t> (sp[0]) * op255);
                const uint32_t sg = (op255 >= 255u) ? static_cast<uint32_t> (sp[1]) : div255 (static_cast<uint32_t> (sp[1]) * op255);
                const uint32_t sb = (op255 >= 255u) ? static_cast<uint32_t> (sp[2]) : div255 (static_cast<uint32_t> (sp[2]) * op255);
                const uint32_t invA = 255u - sa;
                dst[0] = static_cast<uint8_t> (min (255u, sr + div255 (dst[0] * invA)));
                dst[1] = static_cast<uint8_t> (min (255u, sg + div255 (dst[1] * invA)));
                dst[2] = static_cast<uint8_t> (min (255u, sb + div255 (dst[2] * invA)));
                dst[3] = static_cast<uint8_t> (min (255u, sa + div255 (dst[3] * invA)));
            }
        }
    }
}
}
