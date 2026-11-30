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

            outPolys.push_back ({
                { a.x + nx, a.y + ny },
                { b.x + nx, b.y + ny },
                { b.x - nx, b.y - ny },
                { a.x - nx, a.y - ny }
            });

            // Add small 8-gon round cap/join at joint vertices for crisp corners
            if (halfW >= 0.75f)
            {
                std::vector<Point<float>> cap;
                cap.reserve (8);
                for (int k = 0; k < 8; ++k)
                {
                    const float ang = static_cast<float> (twoPi * k / 8.0);
                    cap.push_back ({ b.x + std::cos (ang) * halfW, b.y + std::sin (ang) * halfW });
                }
                outPolys.push_back (std::move (cap));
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
    const float dx = g.p2.x - g.p1.x;
    const float dy = g.p2.y - g.p1.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1e-6f)
        return g.sampleAt (0.0f);

    float t = 0.0f;
    if (g.isRadial)
        t = std::hypot (x - g.p1.x, y - g.p1.y) / std::sqrt (len2);
    else
        t = ((x - g.p1.x) * dx + (y - g.p1.y) * dy) / len2;

    return g.sampleAt (clamp (0.0f, 1.0f, t));
}

void Canvas::blendPixel (int x, int y, Colour src, uint8_t coverage) noexcept
{
    if (! state.clip.contains (x, y) || coverage == 0)
        return;

    const uint32_t sa = (static_cast<uint32_t> (src.getAlpha()) * static_cast<uint32_t> (coverage)
                         * static_cast<uint32_t> (roundToInt (state.opacity * 255.0f)) + 32512u) / 65025u;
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
    dst[0] = static_cast<uint8_t> ((src.getRed()   * sa + dst[0] * invA + 127u) / 255u);
    dst[1] = static_cast<uint8_t> ((src.getGreen() * sa + dst[1] * invA + 127u) / 255u);
    dst[2] = static_cast<uint8_t> ((src.getBlue()  * sa + dst[2] * invA + 127u) / 255u);
    dst[3] = static_cast<uint8_t> (sa + (dst[3] * invA + 127u) / 255u);
}

void Canvas::fillAll (Colour c)
{
    if (! img.isValid() || state.clip.isEmpty())
        return;

    const int x0 = state.clip.getX(), x1 = state.clip.getRight();
    const int y0 = state.clip.getY(), y1 = state.clip.getBottom();

    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            blendPixel (x, y, c, 255u);
}

void Canvas::rasterizePolygons (const std::vector<std::vector<Point<float>>>& polys)
{
    if (! img.isValid() || state.clip.isEmpty() || polys.empty())
        return;

    struct Edge
    {
        float x0, y0, x1, y1;
        int dir;
    };

    std::vector<Edge> edges;
    float minY = static_cast<float> (state.clip.getBottom());
    float maxY = static_cast<float> (state.clip.getY());

    for (const auto& poly : polys)
    {
        if (poly.size() < 3) continue;
        for (size_t i = 0; i < poly.size(); ++i)
        {
            Point<float> a = poly[i];
            Point<float> b = poly[(i + 1) % poly.size()];
            if (std::abs (a.y - b.y) < 1e-6f) continue;

            int dir = 1;
            if (a.y > b.y) { std::swap (a, b); dir = -1; }
            minY = min (minY, a.y);
            maxY = max (maxY, b.y);
            edges.push_back ({ a.x, a.y, b.x, b.y, dir });
        }
    }

    if (edges.empty())
        return;

    const int yStart = clamp (state.clip.getY(), state.clip.getBottom(), static_cast<int> (std::floor (minY)));
    const int yEnd   = clamp (state.clip.getY(), state.clip.getBottom(), static_cast<int> (std::ceil (maxY)));
    const int xStart = state.clip.getX();
    const int xEnd   = state.clip.getRight();
    const int spanW  = xEnd - xStart;
    if (spanW <= 0 || yStart >= yEnd)
        return;

    // 4x vertical supersampling + analytic horizontal coverage per scanline
    constexpr int kSubY = 4;
    std::vector<float> cov (static_cast<size_t> (spanW), 0.0f);

    struct Hit { float x; int dir; };
    std::vector<Hit> hits;

    for (int y = yStart; y < yEnd; ++y)
    {
        std::fill (cov.begin(), cov.end(), 0.0f);

        for (int sy = 0; sy < kSubY; ++sy)
        {
            const float sampleY = static_cast<float> (y) + (static_cast<float> (sy) + 0.5f) / static_cast<float> (kSubY);
            hits.clear();

            for (const auto& e : edges)
            {
                if (sampleY >= e.y0 && sampleY < e.y1)
                {
                    const float t = (sampleY - e.y0) / (e.y1 - e.y0);
                    hits.push_back ({ e.x0 + t * (e.x1 - e.x0), e.dir });
                }
            }

            if (hits.size() < 2)
                continue;

            std::sort (hits.begin(), hits.end(), [] (const Hit& a, const Hit& b) { return a.x < b.x; });

            int winding = 0;
            for (size_t i = 0; i + 1 < hits.size(); ++i)
            {
                winding += hits[i].dir;
                if (winding != 0)
                {
                    const float xL = clamp (static_cast<float> (xStart), static_cast<float> (xEnd), hits[i].x);
                    const float xR = clamp (static_cast<float> (xStart), static_cast<float> (xEnd), hits[i + 1].x);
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
                        for (int ix = max (xStart, ix0 + 1); ix < min (xEnd, ix1); ++ix)
                            cov[static_cast<size_t> (ix - xStart)] += 1.0f;
                        if (ix1 >= xStart && ix1 < xEnd)
                            cov[static_cast<size_t> (ix1 - xStart)] += (xR - static_cast<float> (ix1));
                    }
                }
            }
        }

        constexpr float invSub = 255.0f / static_cast<float> (kSubY);
        for (int i = 0; i < spanW; ++i)
        {
            if (cov[static_cast<size_t> (i)] > 0.0f)
            {
                const int px = xStart + i;
                const uint8_t alpha = static_cast<uint8_t> (clamp (0, 255, roundToInt (cov[static_cast<size_t> (i)] * invSub)));
                blendPixel (px, y, evalBrushAt (static_cast<float> (px) + 0.5f, static_cast<float> (y) + 0.5f), alpha);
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
    rasterizePolygons (polys);
}

void Canvas::strokePath (const Path& path, float thickness)
{
    if (thickness <= 0.0f) return;
    const auto subs = flattenPath (path, state.transform);
    std::vector<std::vector<Point<float>>> polys;
    for (const auto& s : subs)
        addStrokeRibbon (s.pts, s.closed, thickness * 0.5f, polys);
    rasterizePolygons (polys);
}

void Canvas::fillRect (Rect<float> r)
{
    Path p;
    p.addRectangle (r);
    fillPath (p);
}

void Canvas::drawRect (Rect<float> r, float lineThickness)
{
    Path p;
    p.addRectangle (r.reduced (lineThickness * 0.5f));
    strokePath (p, lineThickness);
}

void Canvas::fillRoundedRectangle (Rect<float> r, float cornerRadius)
{
    Path p;
    p.addRoundedRectangle (r, cornerRadius);
    fillPath (p);
}

void Canvas::drawRoundedRectangle (Rect<float> r, float cornerRadius, float lineThickness)
{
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
    if (! src.isValid() || ! img.isValid() || destRect.isEmpty())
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

    for (int y = y0; y < y1; ++y)
    {
        const float v = ((static_cast<float> (y) + 0.5f - mapped.y) / mapped.h) * static_cast<float> (src.height) - 0.5f;
        const int sy0 = clamp (0, src.height - 1, static_cast<int> (std::floor (v)));
        const int sy1 = clamp (0, src.height - 1, sy0 + 1);
        const float fy = clamp (0.0f, 1.0f, v - static_cast<float> (sy0));

        for (int x = x0; x < x1; ++x)
        {
            const float u = ((static_cast<float> (x) + 0.5f - mapped.x) / mapped.w) * static_cast<float> (src.width) - 0.5f;
            const int sx0 = clamp (0, src.width - 1, static_cast<int> (std::floor (u)));
            const int sx1 = clamp (0, src.width - 1, sx0 + 1);
            const float fx = clamp (0.0f, 1.0f, u - static_cast<float> (sx0));

            const uint8_t* p00 = src.rgba.data() + static_cast<size_t> (sy0 * src.width + sx0) * 4u;
            const uint8_t* p10 = src.rgba.data() + static_cast<size_t> (sy0 * src.width + sx1) * 4u;
            const uint8_t* p01 = src.rgba.data() + static_cast<size_t> (sy1 * src.width + sx0) * 4u;
            const uint8_t* p11 = src.rgba.data() + static_cast<size_t> (sy1 * src.width + sx1) * 4u;

            uint8_t ch[4] {};
            for (int c = 0; c < 4; ++c)
            {
                const float top = p00[c] + (p10[c] - p00[c]) * fx;
                const float bot = p01[c] + (p11[c] - p01[c]) * fx;
                ch[c] = static_cast<uint8_t> (clamp (0, 255, roundToInt (top + (bot - top) * fy)));
            }
            blendPixel (x, y, Colour (ch[0], ch[1], ch[2], ch[3]), 255u);
        }
    }
}
}
