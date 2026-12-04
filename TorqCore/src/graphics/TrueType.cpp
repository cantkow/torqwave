#include "tq/Font.h"
#include "tq/Math.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace tq
{
namespace
{
    uint32_t nextUtf8Codepoint (std::string_view s, size_t& pos) noexcept
    {
        if (pos >= s.size()) return 0;
        const uint8_t c0 = static_cast<uint8_t> (s[pos++]);
        if (c0 < 0x80u) return c0;
        if ((c0 & 0xe0u) == 0xc0u && pos < s.size())
        {
            const uint8_t c1 = static_cast<uint8_t> (s[pos++]);
            return ((c0 & 0x1fu) << 6) | (c1 & 0x3fu);
        }
        if ((c0 & 0xf0u) == 0xe0u && pos + 1 < s.size())
        {
            const uint8_t c1 = static_cast<uint8_t> (s[pos++]);
            const uint8_t c2 = static_cast<uint8_t> (s[pos++]);
            return ((c0 & 0x0fu) << 12) | ((c1 & 0x3fu) << 6) | (c2 & 0x3fu);
        }
        if ((c0 & 0xf8u) == 0xf0u && pos + 2 < s.size())
        {
            const uint8_t c1 = static_cast<uint8_t> (s[pos++]);
            const uint8_t c2 = static_cast<uint8_t> (s[pos++]);
            const uint8_t c3 = static_cast<uint8_t> (s[pos++]);
            return ((c0 & 0x07u) << 18) | ((c1 & 0x3fu) << 12) | ((c2 & 0x3fu) << 6) | (c3 & 0x3fu);
        }
        return 0xfffdu;
    }

    struct TableRef
    {
        uint32_t offset = 0;
        uint32_t length = 0;
        [[nodiscard]] bool valid() const noexcept { return offset > 0 && length > 0; }
    };
}

struct FontFace::Impl
{
    std::vector<uint8_t> data;
    bool ok = false;

    TableRef cmap, head, hhea, hmtx, maxp, loca, glyf;
    Metrics m;
    int numGlyphs = 0;
    int numHMetrics = 0;
    int indexToLocFormat = 0;

    uint32_t cmapSubOffset = 0;
    uint16_t cmapFormat = 0;
    std::array<uint16_t, 128> asciiGid {};
    std::array<uint16_t, 128> asciiAdv {};
    bool asciiReady = false;
    std::vector<const FontFace*> fallbacks;

    bool hasRange (uint32_t off, uint32_t len) const noexcept
    {
        return static_cast<uint64_t> (off) + len <= data.size();
    }

    uint16_t u16 (uint32_t off) const noexcept { return ByteOrder::readBE16 (data.data() + off); }
    int16_t  s16 (uint32_t off) const noexcept { return static_cast<int16_t> (ByteOrder::readBE16 (data.data() + off)); }
    uint32_t u32 (uint32_t off) const noexcept { return ByteOrder::readBE32 (data.data() + off); }

    bool parse (std::span<const uint8_t> bytes, int faceIndex)
    {
        data.assign (bytes.begin(), bytes.end());
        ok = false;
        if (data.size() < 12)
            return false;

        uint32_t sfntOffset = 0;
        if (std::memcmp (data.data(), "ttcf", 4) == 0)
        {
            const uint32_t numFonts = u32 (8);
            if (faceIndex < 0 || static_cast<uint32_t> (faceIndex) >= numFonts)
                return false;
            const uint32_t idxOff = 12u + static_cast<uint32_t> (faceIndex) * 4u;
            if (! hasRange (idxOff, 4))
                return false;
            sfntOffset = u32 (idxOff);
        }

        if (! hasRange (sfntOffset, 12))
            return false;

        const uint16_t numTables = u16 (sfntOffset + 4);
        if (! hasRange (sfntOffset + 12, static_cast<uint32_t> (numTables) * 16u))
            return false;

        auto matchTag = [&] (uint32_t off, const char tag[4]) noexcept {
            return std::memcmp (data.data() + off, tag, 4) == 0;
        };

        for (uint16_t i = 0; i < numTables; ++i)
        {
            const uint32_t rec = sfntOffset + 12u + static_cast<uint32_t> (i) * 16u;
            const TableRef ref { u32 (rec + 8), u32 (rec + 12) };
            if (! hasRange (ref.offset, ref.length)) continue;

            if (matchTag (rec, "cmap"))      cmap = ref;
            else if (matchTag (rec, "head")) head = ref;
            else if (matchTag (rec, "hhea")) hhea = ref;
            else if (matchTag (rec, "hmtx")) hmtx = ref;
            else if (matchTag (rec, "maxp")) maxp = ref;
            else if (matchTag (rec, "loca")) loca = ref;
            else if (matchTag (rec, "glyf")) glyf = ref;
        }

        if (! cmap.valid() || ! head.valid() || ! hhea.valid() || ! hmtx.valid()
            || ! maxp.valid() || ! loca.valid() || ! glyf.valid())
            return false;

        if (head.length < 54 || hhea.length < 36 || maxp.length < 6)
            return false;

        m.unitsPerEm     = u16 (head.offset + 18);
        indexToLocFormat = s16 (head.offset + 50);
        m.ascent         = s16 (hhea.offset + 4);
        m.descent        = s16 (hhea.offset + 6);
        m.lineGap        = s16 (hhea.offset + 8);
        numHMetrics      = u16 (hhea.offset + 34);
        numGlyphs        = u16 (maxp.offset + 4);

        if (m.unitsPerEm <= 0 || numGlyphs <= 0)
            return false;

        // Pick best Unicode cmap subtable (prefer format 12, then format 4)
        if (cmap.length < 4)
            return false;
        const uint16_t numSub = u16 (cmap.offset + 2);
        if (! hasRange (cmap.offset + 4, static_cast<uint32_t> (numSub) * 8u))
            return false;

        for (uint16_t i = 0; i < numSub; ++i)
        {
            const uint32_t rec = cmap.offset + 4u + static_cast<uint32_t> (i) * 8u;
            const uint16_t platform = u16 (rec);
            const uint16_t encoding = u16 (rec + 2);
            const uint32_t subOff   = cmap.offset + u32 (rec + 4);
            if (! hasRange (subOff, 4)) continue;

            const uint16_t fmt = u16 (subOff);
            const bool isUnicode = (platform == 0) || (platform == 3 && (encoding == 1 || encoding == 10));
            if (! isUnicode) continue;

            if (fmt == 12)
            {
                cmapSubOffset = subOff;
                cmapFormat = 12;
                break;
            }
            if (fmt == 4 && cmapFormat == 0)
            {
                cmapSubOffset = subOff;
                cmapFormat = 4;
            }
        }

        ok = (cmapFormat == 4 || cmapFormat == 12);
        return ok;
    }

    uint16_t lookupGlyph (uint32_t cp) const noexcept
    {
        if (! ok) return 0;

        if (cmapFormat == 12)
        {
            if (! hasRange (cmapSubOffset, 16)) return 0;
            const uint32_t nGroups = u32 (cmapSubOffset + 12);
            uint32_t lo = 0, hi = nGroups;
            while (lo < hi)
            {
                const uint32_t mid = lo + ((hi - lo) >> 1);
                const uint32_t rec = cmapSubOffset + 16u + mid * 12u;
                if (! hasRange (rec, 12)) return 0;
                const uint32_t start = u32 (rec);
                const uint32_t end   = u32 (rec + 4);
                if (cp < start)      hi = mid;
                else if (cp > end)   lo = mid + 1;
                else                 return static_cast<uint16_t> (u32 (rec + 8) + (cp - start));
            }
            return 0;
        }

        if (cmapFormat == 4 && cp <= 0xffffu)
        {
            if (! hasRange (cmapSubOffset, 14)) return 0;
            const uint16_t segCount = u16 (cmapSubOffset + 6) / 2;
            const uint32_t endCodesOff   = cmapSubOffset + 14u;
            const uint32_t startCodesOff = endCodesOff + segCount * 2u + 2u;
            const uint32_t idDeltaOff    = startCodesOff + segCount * 2u;
            const uint32_t idRangeOff    = idDeltaOff + segCount * 2u;
            if (! hasRange (idRangeOff, segCount * 2u)) return 0;

            for (uint16_t i = 0; i < segCount; ++i)
            {
                const uint16_t endCode = u16 (endCodesOff + i * 2u);
                if (cp <= endCode)
                {
                    const uint16_t startCode = u16 (startCodesOff + i * 2u);
                    if (cp < startCode) return 0;
                    const int16_t idDelta    = s16 (idDeltaOff + i * 2u);
                    const uint16_t rangeOff  = u16 (idRangeOff + i * 2u);
                    if (rangeOff == 0)
                        return static_cast<uint16_t> ((cp + idDelta) & 0xffffu);

                    const uint32_t addr = idRangeOff + i * 2u + rangeOff + (cp - startCode) * 2u;
                    if (! hasRange (addr, 2)) return 0;
                    const uint16_t gid = u16 (addr);
                    return gid == 0 ? 0 : static_cast<uint16_t> ((gid + idDelta) & 0xffffu);
                }
            }
        }
        return 0;
    }

    uint32_t glyphOffset (uint16_t gid, uint32_t& lengthOut) const noexcept
    {
        if (gid >= numGlyphs) { lengthOut = 0; return 0; }
        uint32_t o0 = 0, o1 = 0;
        if (indexToLocFormat == 0)
        {
            if (! hasRange (loca.offset + static_cast<uint32_t> (gid + 1) * 2u, 2)) { lengthOut = 0; return 0; }
            o0 = static_cast<uint32_t> (u16 (loca.offset + gid * 2u)) * 2u;
            o1 = static_cast<uint32_t> (u16 (loca.offset + (gid + 1u) * 2u)) * 2u;
        }
        else
        {
            if (! hasRange (loca.offset + static_cast<uint32_t> (gid + 1) * 4u, 4)) { lengthOut = 0; return 0; }
            o0 = u32 (loca.offset + gid * 4u);
            o1 = u32 (loca.offset + (gid + 1u) * 4u);
        }
        if (o1 <= o0 || o1 > glyf.length) { lengthOut = 0; return 0; }
        lengthOut = o1 - o0;
        return glyf.offset + o0;
    }

    void appendGlyph (uint16_t gid, const AffineTransform& xf, Path& outPath, int depth,
                      int& componentBudget, int& pointBudget) const
    {
        if (! ok || depth > 8 || componentBudget <= 0 || pointBudget <= 0) return;
        --componentBudget;
        uint32_t len = 0;
        const uint32_t off = glyphOffset (gid, len);
        if (len < 10 || ! hasRange (off, len)) return;

        const int16_t numContours = s16 (off);
        if (numContours >= 0)
        {
            // Simple glyph
            if (numContours == 0) return;
            const uint32_t endsOff = off + 10u;
            if (! hasRange (endsOff, static_cast<uint32_t> (numContours) * 2u + 2u)) return;

            std::vector<uint16_t> endPts (static_cast<size_t> (numContours));
            for (int i = 0; i < numContours; ++i)
            {
                endPts[static_cast<size_t> (i)] = u16 (endsOff + static_cast<uint32_t> (i) * 2u);
                if (i > 0 && endPts[static_cast<size_t> (i)] < endPts[static_cast<size_t> (i - 1)])
                    return;
            }

            const int numPts = static_cast<int> (endPts.back()) + 1;
            if (numPts <= 0 || numPts > 65536 || numPts > pointBudget) return;
            pointBudget -= numPts;
            const uint16_t instrLen = u16 (endsOff + static_cast<uint32_t> (numContours) * 2u);
            uint32_t p = endsOff + static_cast<uint32_t> (numContours) * 2u + 2u + instrLen;
            if (p > off + len) return;

            std::vector<uint8_t> flags (static_cast<size_t> (numPts));
            for (int i = 0; i < numPts; )
            {
                if (p >= off + len) return;
                const uint8_t f = data[p++];
                flags[static_cast<size_t> (i++)] = f;
                if (f & 8u) // repeat flag
                {
                    if (p >= off + len) return;
                    const uint8_t rep = data[p++];
                    for (int r = 0; r < rep && i < numPts; ++r)
                        flags[static_cast<size_t> (i++)] = f;
                }
            }

            std::vector<float> xs (static_cast<size_t> (numPts)), ys (static_cast<size_t> (numPts));
            int curX = 0;
            for (int i = 0; i < numPts; ++i)
            {
                const uint8_t f = flags[static_cast<size_t> (i)];
                if (f & 2u) // 1-byte x
                {
                    if (p >= off + len) return;
                    const int d = data[p++];
                    curX += (f & 16u) ? d : -d;
                }
                else if (! (f & 16u)) // 2-byte signed x
                {
                    if (p + 2 > off + len) return;
                    curX += s16 (p);
                    p += 2;
                }
                xs[static_cast<size_t> (i)] = static_cast<float> (curX);
            }

            int curY = 0;
            for (int i = 0; i < numPts; ++i)
            {
                const uint8_t f = flags[static_cast<size_t> (i)];
                if (f & 4u) // 1-byte y
                {
                    if (p >= off + len) return;
                    const int d = data[p++];
                    curY += (f & 32u) ? d : -d;
                }
                else if (! (f & 32u)) // 2-byte signed y
                {
                    if (p + 2 > off + len) return;
                    curY += s16 (p);
                    p += 2;
                }
                ys[static_cast<size_t> (i)] = static_cast<float> (curY);
            }

            int contourStart = 0;
            for (int c = 0; c < numContours; ++c)
            {
                const int contourEnd = endPts[static_cast<size_t> (c)];
                const int cnt = contourEnd - contourStart + 1;
                if (cnt < 2) { contourStart = contourEnd + 1; continue; }

                auto pt = [&] (int idx) -> Point<float> {
                    const size_t k = static_cast<size_t> (contourStart + ((idx % cnt) + cnt) % cnt);
                    return xf.transformPoint ({ xs[k], ys[k] });
                };
                auto onCurve = [&] (int idx) -> bool {
                    const size_t k = static_cast<size_t> (contourStart + ((idx % cnt) + cnt) % cnt);
                    return (flags[k] & 1u) != 0;
                };

                // Find start point (first on-curve point, or midpoint of first two off-curve points)
                int startIdx = 0;
                Point<float> startPt {};
                if (onCurve (0))
                {
                    startPt = pt (0);
                    startIdx = 1;
                }
                else if (onCurve (cnt - 1))
                {
                    startPt = pt (cnt - 1);
                    startIdx = 0;
                }
                else
                {
                    startPt = (pt (cnt - 1) + pt (0)) * 0.5f;
                    startIdx = 0;
                }

                outPath.startNewSubPath (startPt.x, startPt.y);

                int i = startIdx;
                const int steps = onCurve (0) ? (cnt - 1) : cnt;
                for (int s = 0; s < steps; )
                {
                    if (onCurve (i))
                    {
                        const auto p1 = pt (i);
                        outPath.lineTo (p1.x, p1.y);
                        ++i; ++s;
                    }
                    else
                    {
                        const auto ctrl = pt (i);
                        if (s + 1 < steps && ! onCurve (i + 1))
                        {
                            const auto mid = (ctrl + pt (i + 1)) * 0.5f;
                            outPath.quadraticTo (ctrl.x, ctrl.y, mid.x, mid.y);
                            ++i; ++s;
                        }
                        else if (s + 1 < steps)
                        {
                            const auto endP = pt (i + 1);
                            outPath.quadraticTo (ctrl.x, ctrl.y, endP.x, endP.y);
                            i += 2; s += 2;
                        }
                        else
                        {
                            outPath.quadraticTo (ctrl.x, ctrl.y, startPt.x, startPt.y);
                            ++i; ++s;
                        }
                    }
                }
                outPath.closeSubPath();
                contourStart = contourEnd + 1;
            }
        }
        else
        {
            // Compound glyph
            uint32_t p = off + 10u;
            while (p + 4 <= off + len)
            {
                const uint16_t flags = u16 (p);
                const uint16_t subGid = u16 (p + 2);
                p += 4;

                float dx = 0.0f, dy = 0.0f;
                if (flags & 0x0001u) // ARG_1_AND_2_ARE_WORDS
                {
                    if (p + 4 > off + len) break;
                    if (flags & 0x0002u) { dx = static_cast<float> (s16 (p)); dy = static_cast<float> (s16 (p + 2)); }
                    p += 4;
                }
                else
                {
                    if (p + 2 > off + len) break;
                    if (flags & 0x0002u)
                    {
                        dx = static_cast<float> (static_cast<int8_t> (data[p]));
                        dy = static_cast<float> (static_cast<int8_t> (data[p + 1]));
                    }
                    p += 2;
                }

                AffineTransform subXf { 1.0f, 0.0f, dx, 0.0f, 1.0f, dy };
                if (flags & 0x0008u) // WE_HAVE_A_SCALE
                {
                    if (p + 2 > off + len) break;
                    const float sc = static_cast<float> (s16 (p)) / 16384.0f;
                    subXf.m00 = sc; subXf.m11 = sc;
                    p += 2;
                }
                else if (flags & 0x0040u) // WE_HAVE_AN_X_AND_Y_SCALE
                {
                    if (p + 4 > off + len) break;
                    subXf.m00 = static_cast<float> (s16 (p)) / 16384.0f;
                    subXf.m11 = static_cast<float> (s16 (p + 2)) / 16384.0f;
                    p += 4;
                }
                else if (flags & 0x0080u) // WE_HAVE_A_TWO_BY_TWO
                {
                    if (p + 8 > off + len) break;
                    subXf.m00 = static_cast<float> (s16 (p)) / 16384.0f;
                    subXf.m10 = static_cast<float> (s16 (p + 2)) / 16384.0f;
                    subXf.m01 = static_cast<float> (s16 (p + 4)) / 16384.0f;
                    subXf.m11 = static_cast<float> (s16 (p + 6)) / 16384.0f;
                    p += 8;
                }

                appendGlyph (subGid, subXf.followedBy (xf), outPath, depth + 1, componentBudget, pointBudget);
                if (componentBudget <= 0 || pointBudget <= 0)
                    break;
                if (! (flags & 0x0020u)) // MORE_COMPONENTS
                    break;
            }
        }
    }
};

FontFace::FontFace() : impl (std::make_unique<Impl>()) {}
FontFace::~FontFace() = default;
FontFace::FontFace (FontFace&&) noexcept = default;
FontFace& FontFace::operator= (FontFace&&) noexcept = default;

bool FontFace::loadFromMemory (std::span<const uint8_t> ttfBytes, int faceIndex)
{
    const bool parsed = impl->parse (ttfBytes, faceIndex);
    impl->asciiReady = false;
    if (parsed)
    {
        for (uint32_t cp = 0; cp < 128; ++cp)
        {
            const uint16_t gid = impl->lookupGlyph (cp);
            impl->asciiGid[cp] = gid;
            impl->asciiAdv[cp] = static_cast<uint16_t> (clamp (0, 65535, glyphMetrics (gid).advanceWidth));
        }
        impl->asciiReady = true;
    }
    return parsed;
}

bool FontFace::loadFromFile (const std::filesystem::path& path, int faceIndex)
{
    std::ifstream in (path, std::ios::binary | std::ios::ate);
    if (! in) return false;
    const auto sz = in.tellg();
    if (sz <= 0) return false;
    std::vector<uint8_t> bytes (static_cast<size_t> (sz));
    in.seekg (0);
    if (! in.read (reinterpret_cast<char*> (bytes.data()), static_cast<std::streamsize> (bytes.size())))
        return false;
    return loadFromMemory (bytes, faceIndex);
}

bool FontFace::isValid() const noexcept { return impl->ok; }
FontFace::Metrics FontFace::metrics() const noexcept { return impl->m; }

uint16_t FontFace::glyphIndexForCodepoint (uint32_t codepoint) const noexcept
{
    if (impl->asciiReady && codepoint < 128u)
        return impl->asciiGid[codepoint];
    return impl->lookupGlyph (codepoint);
}

FontFace::GlyphMetrics FontFace::glyphMetrics (uint16_t glyphIndex) const noexcept
{
    if (! impl->ok || impl->numHMetrics <= 0)
        return {};

    if (glyphIndex < impl->numHMetrics)
    {
        const uint32_t off = impl->hmtx.offset + static_cast<uint32_t> (glyphIndex) * 4u;
        if (impl->hasRange (off, 4))
            return { impl->u16 (off), impl->s16 (off + 2) };
    }
    else
    {
        const uint32_t lastAdvOff = impl->hmtx.offset + static_cast<uint32_t> (impl->numHMetrics - 1) * 4u;
        const uint32_t lsbOff     = impl->hmtx.offset + static_cast<uint32_t> (impl->numHMetrics) * 4u
                                  + static_cast<uint32_t> (glyphIndex - impl->numHMetrics) * 2u;
        if (impl->hasRange (lastAdvOff, 2))
            return { impl->u16 (lastAdvOff), impl->hasRange (lsbOff, 2) ? impl->s16 (lsbOff) : 0 };
    }
    return {};
}

void FontFace::appendGlyphOutline (uint16_t glyphIndex, float fontSizePx,
                                   float originX, float baselineY, Path& outPath) const
{
    if (! impl->ok || impl->m.unitsPerEm <= 0) return;
    const float sc = fontSizePx / static_cast<float> (impl->m.unitsPerEm);
    // Font Y points up; canvas Y points down
    const AffineTransform xf { sc, 0.0f, originX, 0.0f, -sc, baselineY };
    int componentBudget = 128;
    int pointBudget = 16384;
    impl->appendGlyph (glyphIndex, xf, outPath, 0, componentBudget, pointBudget);
}

void FontFace::addFallback (const FontFace* fallback)
{
    if (! fallback || fallback == this || ! fallback->isValid())
        return;
    for (const auto* f : impl->fallbacks)
        if (f == fallback) return;
    impl->fallbacks.push_back (fallback);
}

void FontFace::resolveGlyph (uint32_t codepoint, const FontFace*& outFace, uint16_t& outGid) const noexcept
{
    const uint16_t gid = glyphIndexForCodepoint (codepoint);
    if (gid != 0)
    {
        outFace = this;
        outGid = gid;
        return;
    }
    for (const FontFace* fb : impl->fallbacks)
    {
        if (! fb || ! fb->isValid()) continue;
        const uint16_t fg = fb->glyphIndexForCodepoint (codepoint);
        if (fg != 0)
        {
            outFace = fb;
            outGid = fg;
            return;
        }
    }
    outFace = this;
    outGid = 0;
}

float FontFace::measureTextWidth (std::string_view utf8, float fontSizePx) const noexcept
{
    if (! impl->ok || impl->m.unitsPerEm <= 0) return 0.0f;
    const float sc = fontSizePx / static_cast<float> (impl->m.unitsPerEm);
    float x = 0.0f;
    size_t pos = 0;
    while (pos < utf8.size())
    {
        const uint32_t cp = nextUtf8Codepoint (utf8, pos);
        if (impl->asciiReady && cp < 128u && impl->asciiGid[cp] != 0)
        {
            x += static_cast<float> (impl->asciiAdv[cp]) * sc;
        }
        else
        {
            const FontFace* resolved = this;
            uint16_t gid = 0;
            resolveGlyph (cp, resolved, gid);
            const float rsc = (resolved == this) ? sc : (fontSizePx / static_cast<float> (max (1, resolved->metrics().unitsPerEm)));
            x += static_cast<float> (resolved->glyphMetrics (gid).advanceWidth) * rsc;
        }
    }
    return x;
}

namespace
{
    std::atomic<FontFace::MissingGlyphHook> gMissingGlyphHook { nullptr };
    std::atomic<void*> gMissingGlyphCtx { nullptr };

    inline void reportMissingGlyphIfAny (uint32_t cp, uint16_t gid) noexcept
    {
        if (gid == 0 && cp > 0x20u && cp != 0x00a0u && cp != 0xfe0eu && cp != 0xfe0fu)
            if (auto hook = gMissingGlyphHook.load (std::memory_order_relaxed))
                hook (cp, gMissingGlyphCtx.load (std::memory_order_relaxed));
    }

    struct CachedGlyph
    {
        int offX = 0, offY = 0;
        int w = 0, h = 0;
        std::vector<uint8_t> alpha;
    };

    struct GlyphCacheKey
    {
        const FontFace* face = nullptr;
        uint16_t gid = 0;
        uint16_t pxQ = 0; // quantized pixel size (px * 2)
        bool operator== (const GlyphCacheKey& o) const noexcept
        {
            return face == o.face && gid == o.gid && pxQ == o.pxQ;
        }
    };

    struct GlyphCacheKeyHash
    {
        size_t operator() (const GlyphCacheKey& k) const noexcept
        {
            size_t h = reinterpret_cast<uintptr_t> (k.face) * 11400714819323198485ull;
            h ^= (static_cast<size_t> (k.gid) << 16) ^ static_cast<size_t> (k.pxQ);
            return h;
        }
    };

    const CachedGlyph& getOrRasterizeGlyph (const FontFace& font, uint16_t gid, float physicalPx)
    {
        static std::mutex cacheMu;
        static std::unordered_map<GlyphCacheKey, CachedGlyph, GlyphCacheKeyHash> cache;

        const uint16_t pxQ = static_cast<uint16_t> (clamp (2, 2000, roundToInt (physicalPx * 2.0f)));
        const GlyphCacheKey key { &font, gid, pxQ };

        std::lock_guard<std::mutex> lock (cacheMu);
        if (auto it = cache.find (key); it != cache.end())
            return it->second;

        if (cache.size() >= 4096)
            cache.clear();

        CachedGlyph entry;
        const float qPx = static_cast<float> (pxQ) * 0.5f;
        Path glyphPath;
        font.appendGlyphOutline (gid, qPx, 0.0f, 0.0f, glyphPath);
        if (! glyphPath.isEmpty())
        {
            const auto b = glyphPath.getBounds();
            const int x0 = static_cast<int> (std::floor (b.x)) - 1;
            const int y0 = static_cast<int> (std::floor (b.y)) - 1;
            const int x1 = static_cast<int> (std::ceil (b.getRight())) + 1;
            const int y1 = static_cast<int> (std::ceil (b.getBottom())) + 1;
            const int w = clamp (0, 512, x1 - x0);
            const int h = clamp (0, 512, y1 - y0);
            if (w > 0 && h > 0)
            {
                ImageBuffer tmp;
                tmp.width = w;
                tmp.height = h;
                tmp.rgba.assign (static_cast<size_t> (w) * static_cast<size_t> (h) * 4u, 0u);
                Canvas c (tmp);
                c.addTransform (AffineTransform::translation (static_cast<float> (-x0), static_cast<float> (-y0)));
                c.setColour (Colour (0xffffffffu));
                c.fillPath (glyphPath);
                entry.offX = x0;
                entry.offY = y0;
                entry.w = w;
                entry.h = h;
                entry.alpha.resize (static_cast<size_t> (w) * static_cast<size_t> (h));
                for (size_t i = 0; i < entry.alpha.size(); ++i)
                    entry.alpha[i] = tmp.rgba[i * 4u + 3u];
            }
        }
        return cache.emplace (key, std::move (entry)).first->second;
    }
}

void FontFace::setMissingGlyphHook (MissingGlyphHook hook, void* userContext) noexcept
{
    gMissingGlyphCtx.store (userContext, std::memory_order_relaxed);
    gMissingGlyphHook.store (hook, std::memory_order_relaxed);
}

void Canvas::drawText (const FontFace& font, float fontSizePx, std::string_view utf8,
                       float baselineX, float baselineY)
{
    if (! font.isValid() || utf8.empty() || state.clip.isEmpty())
        return;

    const auto& xf = state.transform;
    const bool axisAligned = (std::abs (xf.m01) < 1e-5f && std::abs (xf.m10) < 1e-5f
                              && xf.m00 > 0.0f && xf.m11 > 0.0f
                              && std::abs (xf.m00 - xf.m11) < 1e-3f);
    const float sc = fontSizePx / static_cast<float> (font.metrics().unitsPerEm);

    if (axisAligned)
    {
        const float physScale = xf.m00;
        const float physPx = fontSizePx * physScale;
        if (physPx <= 200.0f)
        {
            const auto startPt = xf.transformPoint ({ baselineX, baselineY });
            const int basePy = roundToInt (startPt.y);
            // Quick vertical clip rejection before touching any glyphs
            if (basePy - static_cast<int> (std::ceil (physPx * 1.4f)) >= state.clip.getBottom()
                || basePy + static_cast<int> (std::ceil (physPx * 0.6f)) < state.clip.getY())
                return;

            float penPx = startPt.x;
            const float advScale = sc * physScale;
            auto drawPuppyEmoji = [&] (float lx, float baseY, float sz)
            {
                const float r = sz * 0.44f;
                const float cx = lx + sz * 0.54f;
                const float cy = baseY - sz * 0.36f;
                const auto savedCol = state.colour;
                const bool savedGrad = state.useGradient;
                state.useGradient = false;
                // Floppy warm brown ears
                setColour (Colour (0xff8c4f20u));
                fillEllipse ({ cx - r * 1.12f, cy - r * 0.55f, r * 0.58f, r * 1.18f });
                fillEllipse ({ cx + r * 0.54f, cy - r * 0.55f, r * 0.58f, r * 1.18f });
                // Warm amber/tan puppy face
                setColour (Colour (0xffdfa055u));
                fillEllipse ({ cx - r * 0.88f, cy - r * 0.85f, r * 1.76f, r * 1.66f });
                // Cream muzzle
                setColour (Colour (0xfff6dfc0u));
                fillEllipse ({ cx - r * 0.52f, cy - r * 0.04f, r * 1.04f, r * 0.78f });
                // Pink tongue
                setColour (Colour (0xffe86b86u));
                fillEllipse ({ cx - r * 0.16f, cy + r * 0.40f, r * 0.32f, r * 0.36f });
                // Dark eyes & nose
                setColour (Colour (0xff1e1812u));
                fillEllipse ({ cx - r * 0.42f, cy - r * 0.30f, r * 0.24f, r * 0.26f });
                fillEllipse ({ cx + r * 0.18f, cy - r * 0.30f, r * 0.24f, r * 0.26f });
                fillEllipse ({ cx - r * 0.20f, cy + r * 0.06f, r * 0.40f, r * 0.26f });
                state.colour = savedCol;
                state.useGradient = savedGrad;
            };
            size_t pos = 0;
            while (pos < utf8.size())
            {
                const uint32_t cp = nextUtf8Codepoint (utf8, pos);
                if (cp == 0x1F436u)
                {
                    const float adv = physPx * 1.12f;
                    if (penPx + adv >= static_cast<float> (state.clip.getX()) && penPx < static_cast<float> (state.clip.getRight()))
                        drawPuppyEmoji ((penPx - xf.m02) / physScale, baselineY, fontSizePx);
                    penPx += adv;
                    continue;
                }
                const FontFace* resolved = &font;
                uint16_t gid = 0;
                font.resolveGlyph (cp, resolved, gid);
                reportMissingGlyphIfAny (cp, gid);
                const float rAdvScale = (resolved == &font)
                                            ? advScale
                                            : ((fontSizePx / static_cast<float> (max (1, resolved->metrics().unitsPerEm))) * physScale);
                const float adv = static_cast<float> (resolved->glyphMetrics (gid).advanceWidth) * rAdvScale;
                if (penPx + adv >= static_cast<float> (state.clip.getX()) && penPx < static_cast<float> (state.clip.getRight()))
                {
                    if (cp != ' ' && cp != '\t')
                    {
                        const auto& glyph = getOrRasterizeGlyph (*resolved, gid, physPx);
                        if (glyph.w > 0 && glyph.h > 0)
                            blitAlphaMask (roundToInt (penPx) + glyph.offX, basePy + glyph.offY,
                                           glyph.w, glyph.h, glyph.alpha.data());
                    }
                }
                penPx += adv;
                if (penPx >= static_cast<float> (state.clip.getRight()) + physPx)
                    break;
            }
            return;
        }
    }

    Path textPath;
    float penX = baselineX;
    size_t pos = 0;
    while (pos < utf8.size())
    {
        const uint32_t cp = nextUtf8Codepoint (utf8, pos);
        if (cp == 0x1F436u)
        {
            penX += fontSizePx * 1.12f;
            continue;
        }
        const FontFace* resolved = &font;
        uint16_t gid = 0;
        font.resolveGlyph (cp, resolved, gid);
        reportMissingGlyphIfAny (cp, gid);
        resolved->appendGlyphOutline (gid, fontSizePx, penX, baselineY, textPath);
        const float rsc = (resolved == &font) ? sc : (fontSizePx / static_cast<float> (max (1, resolved->metrics().unitsPerEm)));
        penX += static_cast<float> (resolved->glyphMetrics (gid).advanceWidth) * rsc;
    }

    if (! textPath.isEmpty())
        fillPath (textPath);
}
}
