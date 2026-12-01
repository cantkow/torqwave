#include "SpatialRenderer.h"
#include <algorithm>
#include <cmath>

namespace SpatialRenderer
{
namespace
{
    struct SpeakerPos
    {
        int channel;
        float x, y, z;   // unit sphere direction: +x right, +y front, +z up
    };

    struct Triplet
    {
        int ch[3];
        float inv[9];    // 3x3 inverse of [v0 v1 v2] columns (row-major)
    };

    inline Vec3 normalise (Vec3 v) noexcept
    {
        const float len = std::sqrt (v.x * v.x + v.y * v.y + v.z * v.z);
        if (len < 1.0e-6f)
            return { 0.0f, 1.0f, 0.0f };
        return { v.x / len, v.y / len, v.z / len };
    }

    inline SpeakerPos fromAzEl (int ch, float azDeg, float elDeg) noexcept
    {
        // Standard audio convention: az = 0 front (+Y), +az left (-X), -az right (+X), +el up (+Z)
        const float az = torq::degreesToRadians (azDeg);
        const float el = torq::degreesToRadians (elDeg);
        const float ce = std::cos (el);
        return { ch, -std::sin (az) * ce, std::cos (az) * ce, std::sin (el) };
    }

    bool invert3x3 (const float m[9], float inv[9]) noexcept
    {
        const float c00 =  (m[4] * m[8] - m[5] * m[7]);
        const float c01 = -(m[3] * m[8] - m[5] * m[6]);
        const float c02 =  (m[3] * m[7] - m[4] * m[6]);
        const float c10 = -(m[1] * m[8] - m[2] * m[7]);
        const float c11 =  (m[0] * m[8] - m[2] * m[6]);
        const float c12 = -(m[0] * m[7] - m[1] * m[6]);
        const float c20 =  (m[1] * m[5] - m[2] * m[4]);
        const float c21 = -(m[0] * m[5] - m[2] * m[3]);
        const float c22 =  (m[0] * m[4] - m[1] * m[3]);

        const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
        if (std::abs (det) < 1.0e-5f)
            return false;

        const float invDet = 1.0f / det;
        inv[0] = c00 * invDet; inv[1] = c10 * invDet; inv[2] = c20 * invDet;
        inv[3] = c01 * invDet; inv[4] = c11 * invDet; inv[5] = c21 * invDet;
        inv[6] = c02 * invDet; inv[7] = c12 * invDet; inv[8] = c22 * invDet;
        return true;
    }

    Triplet makeTriplet (const SpeakerPos& a, const SpeakerPos& b, const SpeakerPos& c) noexcept
    {
        Triplet t {};
        t.ch[0] = a.channel;
        t.ch[1] = b.channel;
        t.ch[2] = c.channel;
        const float m[9] = {
            a.x, b.x, c.x,
            a.y, b.y, c.y,
            a.z, b.z, c.z
        };
        invert3x3 (m, t.inv);
        return t;
    }

    struct Rig3D
    {
        int numChannels = 0;
        std::vector<SpeakerPos> speakers;   // directional speakers (excludes LFE)
        std::vector<Triplet> triplets;
        std::vector<int> zenithChannels;    // speakers energized equally at (0, 0, +1)

        static Rig3D build712()
        {
            // 7.1.2 (10 ch): 0=L 1=R 2=C 3=LFE 4=Lss 5=Rss 6=Lrs 7=Rrs 8=Ltm 9=Rtm
            Rig3D r;
            r.numChannels = Surround::sevenOneTwoChannels;
            const auto L   = fromAzEl (0,  30.0f,  0.0f);
            const auto R   = fromAzEl (1, -30.0f,  0.0f);
            const auto C   = fromAzEl (2,   0.0f,  0.0f);
            const auto Lss = fromAzEl (4,  90.0f,  0.0f);
            const auto Rss = fromAzEl (5, -90.0f,  0.0f);
            const auto Lrs = fromAzEl (6, 135.0f,  0.0f);
            const auto Rrs = fromAzEl (7, -135.0f, 0.0f);
            const auto Ltm = fromAzEl (8,  90.0f, 45.0f);
            const auto Rtm = fromAzEl (9, -90.0f, 45.0f);
            const SpeakerPos Top { -1, 0.0f, 0.0f, 1.0f };   // virtual zenith -> split to Ltm + Rtm

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Ltm, Rtm };
            r.zenithChannels = { 8, 9 };

            // Upper hemisphere Delaunay triangles (ear-level ring to heights + virtual zenith)
            r.triplets = {
                makeTriplet (C, L, Ltm),
                makeTriplet (L, Lss, Ltm),
                makeTriplet (Lss, Lrs, Ltm),
                makeTriplet (C, R, Rtm),
                makeTriplet (R, Rss, Rtm),
                makeTriplet (Rss, Rrs, Rtm),
                makeTriplet (C, Ltm, Top),
                makeTriplet (C, Rtm, Top),
                makeTriplet (Lrs, Ltm, Top),
                makeTriplet (Rrs, Rtm, Top),
                makeTriplet (Lrs, Rrs, Top)
            };
            return r;
        }

        static Rig3D build714()
        {
            // 7.1.4 (12 ch): 0=L 1=R 2=C 3=LFE 4=Lss 5=Rss 6=Lrs 7=Rrs 8=Ltf 9=Rtf 10=Ltr 11=Rtr
            Rig3D r;
            r.numChannels = Surround::sevenOneFourChannels;
            const auto L   = fromAzEl (0,   30.0f,  0.0f);
            const auto R   = fromAzEl (1,  -30.0f,  0.0f);
            const auto C   = fromAzEl (2,    0.0f,  0.0f);
            const auto Lss = fromAzEl (4,   90.0f,  0.0f);
            const auto Rss = fromAzEl (5,  -90.0f,  0.0f);
            const auto Lrs = fromAzEl (6,  135.0f,  0.0f);
            const auto Rrs = fromAzEl (7, -135.0f,  0.0f);
            const auto Ltf = fromAzEl (8,   45.0f, 45.0f);
            const auto Rtf = fromAzEl (9,  -45.0f, 45.0f);
            const auto Ltr = fromAzEl (10, 135.0f, 45.0f);
            const auto Rtr = fromAzEl (11,-135.0f, 45.0f);
            const SpeakerPos Top { -1, 0.0f, 0.0f, 1.0f };   // virtual zenith -> split to Ltf+Rtf+Ltr+Rtr

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Ltf, Rtf, Ltr, Rtr };
            r.zenithChannels = { 8, 9, 10, 11 };

            r.triplets = {
                makeTriplet (C, L, Ltf),
                makeTriplet (C, R, Rtf),
                makeTriplet (C, Ltf, Rtf),
                makeTriplet (L, Lss, Ltf),
                makeTriplet (R, Rss, Rtf),
                makeTriplet (Lss, Ltf, Ltr),
                makeTriplet (Rss, Rtf, Rtr),
                makeTriplet (Lss, Lrs, Ltr),
                makeTriplet (Rss, Rrs, Rtr),
                makeTriplet (Lrs, Rrs, Ltr),
                makeTriplet (Rrs, Ltr, Rtr),
                makeTriplet (Ltf, Rtf, Top),
                makeTriplet (Ltf, Ltr, Top),
                makeTriplet (Rtf, Rtr, Top),
                makeTriplet (Ltr, Rtr, Top)
            };
            return r;
        }

        static Rig3D build916()
        {
            // 9.1.6 (16 ch): 0=L 1=R 2=C 3=LFE 4=Lss 5=Rss 6=Lrs 7=Rrs 8=Lw 9=Rw
            //                10=Ltf 11=Rtf 12=Ltm 13=Rtm 14=Ltr 15=Rtr
            Rig3D r;
            r.numChannels = Surround::nineOneSixChannels;
            const auto L   = fromAzEl (0,   30.0f,  0.0f);
            const auto R   = fromAzEl (1,  -30.0f,  0.0f);
            const auto C   = fromAzEl (2,    0.0f,  0.0f);
            const auto Lss = fromAzEl (4,   90.0f,  0.0f);
            const auto Rss = fromAzEl (5,  -90.0f,  0.0f);
            const auto Lrs = fromAzEl (6,  135.0f,  0.0f);
            const auto Rrs = fromAzEl (7, -135.0f,  0.0f);
            const auto Lw  = fromAzEl (8,   60.0f,  0.0f);
            const auto Rw  = fromAzEl (9,  -60.0f,  0.0f);
            const auto Ltf = fromAzEl (10,  45.0f, 45.0f);
            const auto Rtf = fromAzEl (11, -45.0f, 45.0f);
            const auto Ltm = fromAzEl (12,  90.0f, 45.0f);
            const auto Rtm = fromAzEl (13, -90.0f, 45.0f);
            const auto Ltr = fromAzEl (14, 135.0f, 45.0f);
            const auto Rtr = fromAzEl (15,-135.0f, 45.0f);
            const SpeakerPos Top { -1, 0.0f, 0.0f, 1.0f };

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Lw, Rw, Ltf, Rtf, Ltm, Rtm, Ltr, Rtr };
            r.zenithChannels = { 12, 13 };

            r.triplets = {
                makeTriplet (C, L, Ltf),
                makeTriplet (C, R, Rtf),
                makeTriplet (C, Ltf, Rtf),
                makeTriplet (L, Lw, Ltf),
                makeTriplet (R, Rw, Rtf),
                makeTriplet (Lw, Lss, Ltf),
                makeTriplet (Rw, Rss, Rtf),
                makeTriplet (Lss, Ltf, Ltm),
                makeTriplet (Rss, Rtf, Rtm),
                makeTriplet (Lss, Ltm, Ltr),
                makeTriplet (Rss, Rtm, Rtr),
                makeTriplet (Lss, Lrs, Ltr),
                makeTriplet (Rss, Rrs, Rtr),
                makeTriplet (Lrs, Rrs, Ltr),
                makeTriplet (Rrs, Ltr, Rtr),
                makeTriplet (Ltf, Rtf, Top),
                makeTriplet (Ltf, Ltm, Top),
                makeTriplet (Rtf, Rtm, Top),
                makeTriplet (Ltm, Ltr, Top),
                makeTriplet (Rtm, Rtr, Top),
                makeTriplet (Ltr, Rtr, Top)
            };
            return r;
        }
    };

    const Rig3D& getRig712() { static const Rig3D r = Rig3D::build712(); return r; }
    const Rig3D& getRig714() { static const Rig3D r = Rig3D::build714(); return r; }
    const Rig3D& getRig916() { static const Rig3D r = Rig3D::build916(); return r; }

    void normaliseEnergy (std::array<float, maxOutputChannels>& g, int n) noexcept
    {
        double e = 0.0;
        for (int i = 0; i < n; ++i)
            e += (double) g[(size_t) i] * (double) g[(size_t) i];

        if (e > 1.0e-12)
        {
            const float inv = (float) (1.0 / std::sqrt (e));
            for (int i = 0; i < n; ++i)
                g[(size_t) i] *= inv;
        }
    }

    void solveRig3D (const Rig3D& rig, Vec3 pos, float size, std::array<float, maxOutputChannels>& out) noexcept
    {
        out.fill (0.0f);
        // Clamp to room cube and project onto upper hemisphere (negative z flattens gracefully to ear ring)
        const float cx = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.x) ? pos.x : 0.0f);
        const float cy = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.y) ? pos.y : 1.0f);
        const float cz = torq::jlimit (0.0f, 1.0f, std::isfinite (pos.z) ? pos.z : 0.0f);
        const float radial = torq::jmin (1.0f, std::sqrt (cx * cx + cy * cy + cz * cz));
        const Vec3 dir = radial > 1.0e-5f ? normalise ({ cx, cy, cz }) : Vec3 { 0.0f, 1.0f, 0.0f };

        float bestMin = -1.0e9f;
        const Triplet* bestTrip = nullptr;
        float bestW[3] { 0.0f, 0.0f, 0.0f };

        for (const auto& t : rig.triplets)
        {
            const float w0 = t.inv[0] * dir.x + t.inv[1] * dir.y + t.inv[2] * dir.z;
            const float w1 = t.inv[3] * dir.x + t.inv[4] * dir.y + t.inv[5] * dir.z;
            const float w2 = t.inv[6] * dir.x + t.inv[7] * dir.y + t.inv[8] * dir.z;
            const float mn = torq::jmin (w0, torq::jmin (w1, w2));

            if (mn > bestMin)
            {
                bestMin = mn;
                bestTrip = &t;
                bestW[0] = torq::jmax (0.0f, w0);
                bestW[1] = torq::jmax (0.0f, w1);
                bestW[2] = torq::jmax (0.0f, w2);
            }
        }

        if (bestTrip != nullptr && (bestW[0] + bestW[1] + bestW[2]) > 1.0e-5f)
        {
            for (int k = 0; k < 3; ++k)
            {
                const int ch = bestTrip->ch[k];
                if (ch >= 0 && ch < rig.numChannels)
                {
                    out[(size_t) ch] += bestW[k];
                }
                else if (ch < 0 && ! rig.zenithChannels.empty())
                {
                    // Virtual zenith distributes equally across overhead speakers
                    const float share = bestW[k] / std::sqrt ((float) rig.zenithChannels.size());
                    for (int zc : rig.zenithChannels)
                        out[(size_t) zc] += share;
                }
            }
        }
        else
        {
            // Cosine-weighted nearest-speaker fallback
            for (const auto& sp : rig.speakers)
            {
                const float dot = dir.x * sp.x + dir.y * sp.y + dir.z * sp.z;
                if (dot > 0.0f)
                    out[(size_t) sp.channel] = dot * dot;
            }
        }

        normaliseEnergy (out, rig.numChannels);

        // Interior room diffusion (only near exact center dead-zone) + explicit object size divergence
        const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (size) ? size : 0.0f);
        const float centerNorm = torq::jlimit (0.0f, 1.0f, 1.0f - radial / 0.35f);
        const float centerDiffusion = centerNorm * centerNorm;
        const float diffuse = torq::jlimit (0.0f, 1.0f, sz + centerDiffusion * (1.0f - sz));

        if (diffuse > 1.0e-5f && ! rig.speakers.empty())
        {
            const float focusE = 1.0f - diffuse;
            const float spreadE = diffuse / (float) rig.speakers.size();

            for (const auto& sp : rig.speakers)
            {
                const float g = out[(size_t) sp.channel];
                out[(size_t) sp.channel] = std::sqrt (focusE * g * g + spreadE);
            }
            normaliseEnergy (out, rig.numChannels);
        }
    }

    void solveHorizontalRing (bool sevenOne, Vec3 pos, float size, std::array<float, maxOutputChannels>& out) noexcept
    {
        out.fill (0.0f);
        static constexpr float fiveAz[5] = { -110.0f, -30.0f, 0.0f, 30.0f, 110.0f };
        static constexpr int fiveCh[5] = { 4, 0, 2, 1, 5 };
        static constexpr float sevenAz[7] = { -135.0f, -90.0f, -30.0f, 0.0f, 30.0f, 90.0f, 135.0f };
        static constexpr int sevenCh[7] = { 4, 6, 0, 2, 1, 7, 5 };

        const float* angles = sevenOne ? sevenAz : fiveAz;
        const int* channels = sevenOne ? sevenCh : fiveCh;
        const int count = sevenOne ? 7 : 5;
        const int totalCh = sevenOne ? 8 : 6;

        const float x = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.x) ? pos.x : 0.0f);
        const float y = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.y) ? pos.y : 1.0f);
        const float z = torq::jlimit (0.0f, 1.0f, std::isfinite (pos.z) ? pos.z : 0.0f);
        const float d = torq::jmin (1.0f, std::hypot (x, y));

        if (d > 1.0e-5f)
        {
            const float theta = torq::radiansToDegrees (std::atan2 (x, y));
            constexpr float halfPi = torq::MathConstants<float>::halfPi;

            for (int i = 0; i < count; ++i)
            {
                const float a = angles[i];
                const float b = (i + 1 < count) ? angles[i + 1] : angles[0] + 360.0f;
                const float t = theta < a ? theta + 360.0f : theta;
                if (t < a || t > b)
                    continue;

                const float f = (t - a) / (b - a);
                const int next = (i + 1) % count;
                out[(size_t) channels[i]] = std::cos (f * halfPi);
                out[(size_t) channels[next]] = std::sin (f * halfPi);
                break;
            }
        }

        // Height z & interior distance & size diffuse into the horizontal ring with constant power
        const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (size) ? size : 0.0f);
        const float diffuse = torq::jlimit (0.0f, 1.0f, sz + (1.0f - d * d) * (1.0f - sz) + z * z * 0.35f * (1.0f - sz));
        const float focusE = 1.0f - diffuse;
        const float spreadE = diffuse / (float) count;

        for (int i = 0; i < count; ++i)
        {
            const float g = out[(size_t) channels[i]];
            out[(size_t) channels[i]] = std::sqrt (focusE * g * g + spreadE);
        }
        normaliseEnergy (out, totalCh);
    }
}

std::array<float, maxOutputChannels> vbapGains (Vec3 pos, float size, SpatialMonitorMode mode) noexcept
{
    std::array<float, maxOutputChannels> g {};

    switch (mode)
    {
        case SpatialMonitorMode::stereo:
        {
            const float x = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.x) ? pos.x : 0.0f);
            const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (size) ? size : 0.0f);
            const float angle = (x * (1.0f - 0.7f * sz) + 1.0f) * 0.5f * torq::MathConstants<float>::halfPi;
            g[0] = std::cos (angle);
            g[1] = std::sin (angle);
            return g;
        }

        case SpatialMonitorMode::surround51:
            solveHorizontalRing (false, pos, size, g);
            return g;

        case SpatialMonitorMode::surround71:
            solveHorizontalRing (true, pos, size, g);
            return g;

        case SpatialMonitorMode::spatial712:
            solveRig3D (getRig712(), pos, size, g);
            return g;

        case SpatialMonitorMode::spatial714:
        case SpatialMonitorMode::binaural:
            solveRig3D (getRig714(), pos, size, g);
            return g;

        case SpatialMonitorMode::spatial916:
            solveRig3D (getRig916(), pos, size, g);
            return g;
    }

    return g;
}

std::pair<Vec3, Vec3> stereoObjectPositions (const SurroundPan& pan) noexcept
{
    const float w = torq::jlimit (0.0f, 1.0f, std::isfinite (pan.width) ? pan.width : 1.0f);
    const float offset = w * 0.57735027f;   // tan(30 deg)
    const float x = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.x) ? pan.x : 0.0f);
    const float y = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.y) ? pan.y : 1.0f);
    const float z = torq::jlimit (-1.0f, 1.0f, std::isfinite (pan.z) ? pan.z : 0.0f);

    return {
        { torq::jlimit (-1.0f, 1.0f, x - offset), y, z },
        { torq::jlimit (-1.0f, 1.0f, x + offset), y, z }
    };
}

void mixBed712Into (const float* const* bed10,
                    float* const* dst,
                    int dstChannels,
                    SpatialMonitorMode mode,
                    int numFrames) noexcept
{
    if (bed10 == nullptr || dst == nullptr || numFrames <= 0 || dstChannels <= 0)
        return;

    constexpr float fg = Surround::foldGain;   // -3 dB = 0.70710678

    if (mode == SpatialMonitorMode::stereo && dstChannels >= 2)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            const float c = fg * bed10[2][i];
            dst[0][i] += bed10[0][i] + c + fg * (bed10[4][i] + bed10[6][i] + bed10[8][i]);
            dst[1][i] += bed10[1][i] + c + fg * (bed10[5][i] + bed10[7][i] + bed10[9][i]);
        }
        return;
    }

    if (mode == SpatialMonitorMode::surround51 && dstChannels >= 6)
    {
        // 5.1: L R C LFE Ls Rs
        for (int i = 0; i < numFrames; ++i)
        {
            dst[0][i] += bed10[0][i];
            dst[1][i] += bed10[1][i];
            dst[2][i] += bed10[2][i];
            dst[3][i] += bed10[3][i];
            dst[4][i] += fg * (bed10[4][i] + bed10[6][i] + bed10[8][i]);
            dst[5][i] += fg * (bed10[5][i] + bed10[7][i] + bed10[9][i]);
        }
        return;
    }

    if (mode == SpatialMonitorMode::surround71 && dstChannels >= 8)
    {
        // 7.1 WAV order: 0=L 1=R 2=C 3=LFE 4=Lrs 5=Rrs 6=Lss 7=Rss
        for (int i = 0; i < numFrames; ++i)
        {
            dst[0][i] += bed10[0][i];
            dst[1][i] += bed10[1][i];
            dst[2][i] += bed10[2][i];
            dst[3][i] += bed10[3][i];
            dst[4][i] += bed10[6][i];
            dst[5][i] += bed10[7][i];
            dst[6][i] += bed10[4][i] + fg * bed10[8][i];
            dst[7][i] += bed10[5][i] + fg * bed10[9][i];
        }
        return;
    }

    if (mode == SpatialMonitorMode::spatial712 && dstChannels >= 10)
    {
        for (int ch = 0; ch < 10; ++ch)
            for (int i = 0; i < numFrames; ++i)
                dst[ch][i] += bed10[ch][i];
        return;
    }

    if ((mode == SpatialMonitorMode::spatial714 || mode == SpatialMonitorMode::binaural) && dstChannels >= 12)
    {
        // 7.1.4: L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr (Ltm/Rtm phantom-split equally to Ltf+Ltr / Rtf+Rtr)
        for (int ch = 0; ch < 8; ++ch)
            for (int i = 0; i < numFrames; ++i)
                dst[ch][i] += bed10[ch][i];

        for (int i = 0; i < numFrames; ++i)
        {
            const float lt = fg * bed10[8][i];
            const float rt = fg * bed10[9][i];
            dst[8][i]  += lt;
            dst[10][i] += lt;
            dst[9][i]  += rt;
            dst[11][i] += rt;
        }
        return;
    }

    if (mode == SpatialMonitorMode::spatial916 && dstChannels >= 16)
    {
        // 9.1.6: 0..7=L..Rrs, 8..9=Lw/Rw, 10..11=Ltf/Rtf, 12..13=Ltm/Rtm, 14..15=Ltr/Rtr
        for (int ch = 0; ch < 8; ++ch)
            for (int i = 0; i < numFrames; ++i)
                dst[ch][i] += bed10[ch][i];

        for (int i = 0; i < numFrames; ++i)
        {
            dst[12][i] += bed10[8][i];
            dst[13][i] += bed10[9][i];
        }
    }
}

//==============================================================================
void Telemetry::publish (const Snapshot& s) noexcept
{
    const int next = 1 - activeIndex.load (std::memory_order_relaxed);
    buffers[(size_t) next] = s;
    activeIndex.store (next, std::memory_order_release);
}

Telemetry::Snapshot Telemetry::read() const noexcept
{
    return buffers[(size_t) activeIndex.load (std::memory_order_acquire)];
}

void Telemetry::clear() noexcept
{
    Snapshot empty {};
    publish (empty);
}

//==============================================================================
BinauralProcessor::Biquad BinauralProcessor::makePeak (double sr, double freq, double q, double gainDb) noexcept
{
    Biquad b;
    if (sr <= 0.0 || std::abs (gainDb) < 0.01)
        return b;

    const double w0 = 2.0 * torq::MathConstants<double>::pi * torq::jlimit (20.0, sr * 0.45, freq) / sr;
    const double A = std::pow (10.0, gainDb / 40.0);
    const double alpha = std::sin (w0) / (2.0 * torq::jmax (0.2, q));
    const double cw = std::cos (w0);
    const double a0 = 1.0 + alpha / A;

    b.b0 = (float) ((1.0 + alpha * A) / a0);
    b.b1 = (float) ((-2.0 * cw) / a0);
    b.b2 = (float) ((1.0 - alpha * A) / a0);
    b.a1 = (float) ((-2.0 * cw) / a0);
    b.a2 = (float) ((1.0 - alpha / A) / a0);
    return b;
}

BinauralProcessor::Biquad BinauralProcessor::makeLowPass (double sr, double freq, double q) noexcept
{
    Biquad b;
    if (sr <= 0.0)
        return b;

    const double w0 = 2.0 * torq::MathConstants<double>::pi * torq::jlimit (20.0, sr * 0.45, freq) / sr;
    const double alpha = std::sin (w0) / (2.0 * torq::jmax (0.2, q));
    const double cw = std::cos (w0);
    const double a0 = 1.0 + alpha;

    b.b0 = (float) (((1.0 - cw) * 0.5) / a0);
    b.b1 = (float) ((1.0 - cw) / a0);
    b.b2 = (float) (((1.0 - cw) * 0.5) / a0);
    b.a1 = (float) ((-2.0 * cw) / a0);
    b.a2 = (float) ((1.0 - alpha) / a0);
    return b;
}

BinauralProcessor::HeadShadow BinauralProcessor::makeHeadShadow (double sr, double angleToEarRad) noexcept
{
    // Brown & Duda (1998) spherical head-shadowing first-order model:
    // alpha(theta) = 1 + alpha_min/2 + (1 - alpha_min/2) * cos(theta / theta_min * pi)
    // angleToEarRad = 0 directly at ear (brightest), pi on opposite side of head (darkest).
    HeadShadow h;
    constexpr double headRadius = 0.0875;
    constexpr double cSound = 343.0;
    constexpr double alphaMin = 0.08;
    constexpr double thetaMin = 150.0 * torq::MathConstants<double>::pi / 180.0;

    const double clamped = torq::jlimit (0.0, torq::MathConstants<double>::pi, angleToEarRad);
    const double alpha = (1.0 + alphaMin * 0.5) + (1.0 - alphaMin * 0.5) * std::cos (torq::jmin (clamped, thetaMin) * torq::MathConstants<double>::pi / thetaMin);
    const double w0 = 1.4 * cSound / headRadius;   // ~5488 rad/s (~873 Hz head+torso diffraction corner)
    const double k = w0 / (2.0 * torq::jmax (8000.0, sr));

    // Bilinear transform of H(s) = (1 + alpha * s / w0) / (1 + s / w0)
    const double denom = 1.0 + k;
    h.b0 = (float) ((alpha + k) / denom);
    h.b1 = (float) ((-alpha + k) / denom);
    h.a1 = (float) ((-1.0 + k) / denom);
    return h;
}

void BinauralProcessor::EarlyReflections::prepare (double sr)
{
    dampL = BinauralProcessor::makeLowPass (sr, 5200.0, 0.707);
    dampR = BinauralProcessor::makeLowPass (sr, 5200.0, 0.707);
    reset();
}

void BinauralProcessor::EarlyReflections::tick (float inL, float inR, float wetGain, float& outL, float& outR) noexcept
{
    bufL[(size_t) writePos] = inL;
    bufR[(size_t) writePos] = inR;

    // 4 decorrelated studio room early reflection taps per side (~6 to 28 ms at 48 kHz)
    static constexpr int tapsL[4] = { 311, 563, 887, 1327 };
    static constexpr int tapsR[4] = { 349, 619, 941, 1399 };
    static constexpr float tapG[4] = { 0.42f, -0.33f, 0.25f, -0.18f };

    float sumL = 0.0f, sumR = 0.0f;
    for (int t = 0; t < 4; ++t)
    {
        const float l = bufL[(size_t) ((writePos - tapsL[t]) & kMask)];
        const float r = bufR[(size_t) ((writePos - tapsR[t]) & kMask)];
        // Subtle cross-coupled reflections preserve room space without washing hard-panned objects
        sumL += (l * 0.85f + r * 0.15f) * tapG[t];
        sumR += (r * 0.85f + l * 0.15f) * tapG[t];
    }

    writePos = (writePos + 1) & kMask;
    outL += dampL.tick (sumL) * wetGain;
    outR += dampR.tick (sumR) * wetGain;
}

void BinauralProcessor::prepare (double sr)
{
    sampleRate = torq::jmax (8000.0, sr);
    lfeFilter = makeLowPass (sampleRate, 120.0, 0.707);

    // 7.1.4 virtual speaker coordinates (azDeg: + left, - right; elDeg: + up)
    static constexpr float az[Surround::sevenOneFourChannels] = {
         30.0f, -30.0f, 0.0f, 0.0f,  90.0f, -90.0f, 135.0f, -135.0f,  45.0f, -45.0f, 135.0f, -135.0f
    };
    static constexpr float el[Surround::sevenOneFourChannels] = {
          0.0f,   0.0f, 0.0f, 0.0f,   0.0f,   0.0f,   0.0f,    0.0f,  45.0f,  45.0f,  45.0f,   45.0f
    };

    constexpr double headRadius = 0.0875;
    constexpr double cSound = 343.0;

    for (int ch = 0; ch < Surround::sevenOneFourChannels; ++ch)
    {
        earL[(size_t) ch].reset();
        earR[(size_t) ch].reset();

        if (ch == 3)   // LFE handled separately
            continue;

        const auto sp = fromAzEl (ch, az[ch], el[ch]);

        // Angle from speaker vector to left ear (-1, 0, 0) and right ear (+1, 0, 0)
        const double angleL = std::acos (torq::jlimit (-1.0, 1.0, (double) (-sp.x)));
        const double angleR = std::acos (torq::jlimit (-1.0, 1.0, (double) ( sp.x)));

        // Woodworth ITD: near ear gets 0 extra delay, far ear gets spherical path delay
        const double absAz = std::abs (torq::degreesToRadians ((double) az[ch]));
        const double foldedAz = absAz > torq::MathConstants<double>::halfPi
                                    ? torq::MathConstants<double>::pi - absAz : absAz;
        const double itdSec = (headRadius / cSound) * (foldedAz + std::sin (foldedAz))
                            * std::cos (torq::degreesToRadians ((double) el[ch]));
        const float itdSamples = (float) torq::jlimit (0.0, 48.0, itdSec * sampleRate);

        earL[(size_t) ch].itd.delaySamples = (sp.x > 0.0f) ? itdSamples : 0.0f;   // source on right -> delay left ear
        earR[(size_t) ch].itd.delaySamples = (sp.x < 0.0f) ? itdSamples : 0.0f;   // source on left  -> delay right ear

        earL[(size_t) ch].shadow = makeHeadShadow (sampleRate, angleL);
        earR[(size_t) ch].shadow = makeHeadShadow (sampleRate, angleR);

        // Pinna spectral cues: front/rear + overhead elevation (Blauert bands)
        const bool isRear = sp.y < -0.25f;
        const bool isHeight = el[ch] > 20.0f;

        if (isHeight)
        {
            earL[(size_t) ch].pinna1 = makePeak (sampleRate, 8000.0, 1.8, +3.2);
            earR[(size_t) ch].pinna1 = makePeak (sampleRate, 8000.0, 1.8, +3.2);
            earL[(size_t) ch].pinna2 = makePeak (sampleRate, 5200.0, 2.4, -2.6);
            earR[(size_t) ch].pinna2 = makePeak (sampleRate, 5200.0, 2.4, -2.6);
        }
        else if (isRear)
        {
            earL[(size_t) ch].pinna1 = makePeak (sampleRate, 1100.0, 1.4, +1.5);
            earR[(size_t) ch].pinna1 = makePeak (sampleRate, 1100.0, 1.4, +1.5);
            earL[(size_t) ch].pinna2 = makePeak (sampleRate, 6800.0, 2.0, -3.0);
            earR[(size_t) ch].pinna2 = makePeak (sampleRate, 6800.0, 2.0, -3.0);
        }
        else
        {
            earL[(size_t) ch].pinna1 = makePeak (sampleRate, 3200.0, 1.5, +1.4);
            earR[(size_t) ch].pinna1 = makePeak (sampleRate, 3200.0, 1.5, +1.4);
            earL[(size_t) ch].pinna2 = Biquad {};
            earR[(size_t) ch].pinna2 = Biquad {};
        }

        // Physically calibrated broadband ILD shaping (paired with HeadShadow HF attenuation):
        // At +-90 deg hard side (sideRatio = +-1), far ear sits -16.5 dB broadband (and ~-28 dB in highs)
        // while near ear gets +1.5 dB diffraction lift -> ~18 dB broadband / ~30 dB HF lateral separation.
        const float baseGain = 0.78f;
        const float sideRatio = torq::jlimit (-1.0f, 1.0f, sp.x);
        const float leftNear  = torq::jmax (0.0f, -sideRatio);
        const float leftFar   = torq::jmax (0.0f,  sideRatio);
        const float rightNear = torq::jmax (0.0f,  sideRatio);
        const float rightFar  = torq::jmax (0.0f, -sideRatio);

        const float gainDbL = 1.5f * leftNear  - 16.5f * std::pow (leftFar,  1.15f);
        const float gainDbR = 1.5f * rightNear - 16.5f * std::pow (rightFar, 1.15f);
        earL[(size_t) ch].gain = baseGain * torq::Decibels::decibelsToGain (gainDbL);
        earR[(size_t) ch].gain = baseGain * torq::Decibels::decibelsToGain (gainDbR);
    }

    roomNear.prepare (sampleRate);
    roomMid.prepare (sampleRate);
    roomFar.prepare (sampleRate);
}

void BinauralProcessor::reset() noexcept
{
    for (auto& e : earL) e.reset();
    for (auto& e : earR) e.reset();
    lfeFilter.reset();
    roomNear.reset();
    roomMid.reset();
    roomFar.reset();
}

void BinauralProcessor::process (const float* const* rigNear12,
                                 const float* const* rigMid12,
                                 const float* const* rigFar12,
                                 const float* dryBypassL,
                                 const float* dryBypassR,
                                 float* outL,
                                 float* outR,
                                 int numFrames) noexcept
{
    if (outL == nullptr || outR == nullptr || numFrames <= 0)
        return;

    for (int i = 0; i < numFrames; ++i)
    {
        float sumL = dryBypassL != nullptr ? dryBypassL[i] : 0.0f;
        float sumR = dryBypassR != nullptr ? dryBypassR[i] : 0.0f;

        float nearRoomL = 0.0f, nearRoomR = 0.0f;
        float midRoomL  = 0.0f, midRoomR  = 0.0f;
        float farRoomL  = 0.0f, farRoomR  = 0.0f;
        float lfeIn = 0.0f;

        for (int ch = 0; ch < Surround::sevenOneFourChannels; ++ch)
        {
            const float sn = rigNear12 != nullptr ? rigNear12[ch][i] : 0.0f;
            const float sm = rigMid12  != nullptr ? rigMid12[ch][i]  : 0.0f;
            const float sf = rigFar12  != nullptr ? rigFar12[ch][i]  : 0.0f;

            if (ch == 3)
            {
                lfeIn = sn + sm + sf;
                continue;
            }

            const float sTotal = sn + sm + sf;
            // Direct HRTF path (always ticked for continuous filter state)
            auto& el = earL[(size_t) ch];
            auto& er = earR[(size_t) ch];
            const float dl = el.pinna2.tick (el.pinna1.tick (el.shadow.tick (el.itd.tick (sTotal)))) * el.gain;
            const float dr = er.pinna2.tick (er.pinna1.tick (er.shadow.tick (er.itd.tick (sTotal)))) * er.gain;
            sumL += dl;
            sumR += dr;

            // Feed room reflections proportional to each distance bus (L/R polarity by channel side)
            const bool leftSide = (ch == 0 || ch == 4 || ch == 6 || ch == 8 || ch == 10);
            const bool rightSide = (ch == 1 || ch == 5 || ch == 7 || ch == 9 || ch == 11);
            const float wL = leftSide ? 0.92f : rightSide ? 0.10f : 0.65f;
            const float wR = rightSide ? 0.92f : leftSide ? 0.10f : 0.65f;

            nearRoomL += sn * wL; nearRoomR += sn * wR;
            midRoomL  += sm * wL; midRoomR  += sm * wR;
            farRoomL  += sf * wL; farRoomR  += sf * wR;
        }

        // LFE filtered cleanly without HRTF notch coloration
        const float lfeOut = lfeFilter.tick (lfeIn) * Surround::foldGain;
        sumL += lfeOut;
        sumR += lfeOut;

        // Distance virtual-room early reflections: Near (-22 dB), Mid (-15 dB), Far (-10 dB)
        roomNear.tick (nearRoomL, nearRoomR, 0.080f, sumL, sumR);
        roomMid.tick  (midRoomL,  midRoomR,  0.180f, sumL, sumR);
        roomFar.tick  (farRoomL,  farRoomR,  0.320f, sumL, sumR);

        outL[i] = sumL;
        outR[i] = sumR;
    }
}

void BinauralProcessor::processSingleRig (const float* const* rig12,
                                          BinauralMode mode,
                                          float* outL,
                                          float* outR,
                                          int numFrames) noexcept
{
    if (mode == BinauralMode::off)
    {
        for (int i = 0; i < numFrames; ++i)
        {
            outL[i] = 0.0f;
            outR[i] = 0.0f;
        }
        Surround::foldDown (rig12, Surround::sevenOneFourChannels, outL, outR, numFrames);
        return;
    }

    process (mode == BinauralMode::nearField ? rig12 : nullptr,
             mode == BinauralMode::mid       ? rig12 : nullptr,
             mode == BinauralMode::farField  ? rig12 : nullptr,
             nullptr, nullptr, outL, outR, numFrames);
}

//==============================================================================
void Engine::prepare (double sr, int maxBlockSize)
{
    sampleRate = torq::jmax (8000.0, sr);
    preparedBlockSize = torq::jmax (64, maxBlockSize);

    for (auto& b : bedRigs)
        b.setSize (Surround::sevenOneTwoChannels, preparedBlockSize, false, true, true);

    for (auto& s : speakerRigs)
        s.setSize (maxOutputChannels, preparedBlockSize, false, true, true);

    dryBypassStereo.setSize (2, preparedBlockSize, false, true, true);
    binaural.prepare (sampleRate);
    pendingTelemetry = {};
}

void Engine::reset() noexcept
{
    for (auto& b : bedRigs) b.clear();
    for (auto& s : speakerRigs) s.clear();
    dryBypassStereo.clear();
    binaural.reset();
    pendingTelemetry = {};
}

void Engine::beginBlock (int numFrames) noexcept
{
    const int n = torq::jmin (numFrames, preparedBlockSize);
    for (auto& b : bedRigs) b.clear (0, n);
    for (auto& s : speakerRigs) s.clear (0, n);
    dryBypassStereo.clear (0, n);
    pendingTelemetry = {};
}

void Engine::addBed712 (const float* const* bed10, int numFrames, BinauralMode bm) noexcept
{
    if (bed10 == nullptr || numFrames <= 0)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize);
    auto& dst = bedRigs[(size_t) modeSlot (bm)];

    for (int ch = 0; ch < Surround::sevenOneTwoChannels; ++ch)
        if (bed10[ch] != nullptr)
            dst.addFrom (ch, 0, bed10[ch], n);
}

void Engine::addTrackToBed (const float* inL, const float* inR, bool isStereo,
                            const SurroundPan& panStart, const SurroundPan& panEnd,
                            int numFrames, BinauralMode bm) noexcept
{
    if (inL == nullptr || numFrames <= 0)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize);
    auto& dst = bedRigs[(size_t) modeSlot (bm)];

    const auto [sL, sR] = stereoObjectPositions (panStart);
    const auto [eL, eR] = stereoObjectPositions (panEnd);

    const auto gStartL = vbapGains (isStereo ? sL : Vec3 { panStart.x, panStart.y, panStart.z }, panStart.size, SpatialMonitorMode::spatial712);
    const auto gEndL   = vbapGains (isStereo ? eL : Vec3 { panEnd.x,   panEnd.y,   panEnd.z   }, panEnd.size,   SpatialMonitorMode::spatial712);

    const float invN = 1.0f / (float) n;
    for (int ch = 0; ch < Surround::sevenOneTwoChannels; ++ch)
    {
        if (ch == 3)
            continue;

        const float ga = gStartL[(size_t) ch];
        const float gb = gEndL[(size_t) ch];
        if (ga == 0.0f && gb == 0.0f)
            continue;

        float* out = dst.getWritePointer (ch);
        const float step = (gb - ga) * invN;
        float g = ga;
        for (int i = 0; i < n; ++i, g += step)
            out[i] += inL[i] * g;
    }

    if (isStereo && inR != nullptr)
    {
        const auto gStartR = vbapGains (sR, panStart.size, SpatialMonitorMode::spatial712);
        const auto gEndR   = vbapGains (eR, panEnd.size,   SpatialMonitorMode::spatial712);

        for (int ch = 0; ch < Surround::sevenOneTwoChannels; ++ch)
        {
            if (ch == 3)
                continue;

            const float ga = gStartR[(size_t) ch];
            const float gb = gEndR[(size_t) ch];
            if (ga == 0.0f && gb == 0.0f)
                continue;

            float* out = dst.getWritePointer (ch);
            const float step = (gb - ga) * invN;
            float g = ga;
            for (int i = 0; i < n; ++i, g += step)
                out[i] += inR[i] * g;
        }
    }

    // LFE feed (ch 3) for bed tracks
    const float lfeA = panStart.lfeDb > SurroundPan::lfeOff ? torq::Decibels::decibelsToGain (panStart.lfeDb) * Surround::foldGain : 0.0f;
    const float lfeB = panEnd.lfeDb   > SurroundPan::lfeOff ? torq::Decibels::decibelsToGain (panEnd.lfeDb)   * Surround::foldGain : 0.0f;
    if (lfeA > 0.0f || lfeB > 0.0f)
    {
        float* lfeOut = dst.getWritePointer (3);
        const float step = (lfeB - lfeA) * invN;
        float g = lfeA;
        if (isStereo && inR != nullptr)
        {
            for (int i = 0; i < n; ++i, g += step)
                lfeOut[i] += (inL[i] + inR[i]) * g;
        }
        else
        {
            for (int i = 0; i < n; ++i, g += step)
                lfeOut[i] += inL[i] * g;
        }
    }
}

void Engine::addObject (const float* inL, const float* inR, bool isStereo,
                        const SurroundPan& panStart, const SurroundPan& panEnd,
                        SpatialMonitorMode monitorMode, BinauralMode bm,
                        int numFrames, torq::uint32 trackId) noexcept
{
    if (inL == nullptr || numFrames <= 0)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize);
    const float invN = 1.0f / (float) n;
    const int slot = (monitorMode == SpatialMonitorMode::binaural) ? modeSlot (bm) : 2;
    const int rigCh = (monitorMode == SpatialMonitorMode::binaural) ? Surround::sevenOneFourChannels
                                                                    : spatialMonitorChannels (monitorMode);

    const auto [sL, sR] = stereoObjectPositions (panStart);
    const auto [eL, eR] = stereoObjectPositions (panEnd);
    const Vec3 pStartL = isStereo ? sL : Vec3 { panStart.x, panStart.y, panStart.z };
    const Vec3 pEndL   = isStereo ? eL : Vec3 { panEnd.x,   panEnd.y,   panEnd.z   };

    // Peak metering for telemetry
    float peakL = 0.0f, peakR = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        peakL = torq::jmax (peakL, std::abs (inL[i]));
        if (isStereo && inR != nullptr)
            peakR = torq::jmax (peakR, std::abs (inR[i]));
    }

    if (pendingTelemetry.numObjects < maxTelemetryObjects)
        pendingTelemetry.objects[(size_t) pendingTelemetry.numObjects++] = { trackId, pEndL.x, pEndL.y, pEndL.z, panEnd.size, peakL, false, false };
    if (isStereo && inR != nullptr && pendingTelemetry.numObjects < maxTelemetryObjects)
        pendingTelemetry.objects[(size_t) pendingTelemetry.numObjects++] = { trackId, eR.x, eR.y, eR.z, panEnd.size, peakR, false, true };

    if (monitorMode == SpatialMonitorMode::binaural && bm == BinauralMode::off)
    {
        // Bypass binaural virtualization: straight stereo pan into dryBypassStereo
        const auto gStartL = vbapGains (pStartL, panStart.size, SpatialMonitorMode::stereo);
        const auto gEndL   = vbapGains (pEndL,   panEnd.size,   SpatialMonitorMode::stereo);
        float* dL = dryBypassStereo.getWritePointer (0);
        float* dR = dryBypassStereo.getWritePointer (1);
        float g0 = gStartL[0], g1 = gStartL[1];
        const float s0 = (gEndL[0] - g0) * invN, s1 = (gEndL[1] - g1) * invN;
        for (int i = 0; i < n; ++i, g0 += s0, g1 += s1)
        {
            dL[i] += inL[i] * g0;
            dR[i] += inL[i] * g1;
        }
        if (isStereo && inR != nullptr)
        {
            const auto gStartR = vbapGains (sR, panStart.size, SpatialMonitorMode::stereo);
            const auto gEndR   = vbapGains (eR, panEnd.size,   SpatialMonitorMode::stereo);
            g0 = gStartR[0]; g1 = gStartR[1];
            const float sr0 = (gEndR[0] - g0) * invN, sr1 = (gEndR[1] - g1) * invN;
            for (int i = 0; i < n; ++i, g0 += sr0, g1 += sr1)
            {
                dL[i] += inR[i] * g0;
                dR[i] += inR[i] * g1;
            }
        }
        return;
    }

    auto& dst = speakerRigs[(size_t) slot];
    const auto gStartL = vbapGains (pStartL, panStart.size, monitorMode);
    const auto gEndL   = vbapGains (pEndL,   panEnd.size,   monitorMode);

    for (int ch = 0; ch < rigCh; ++ch)
    {
        const float ga = gStartL[(size_t) ch];
        const float gb = gEndL[(size_t) ch];
        if (ga == 0.0f && gb == 0.0f)
            continue;

        float* out = dst.getWritePointer (ch);
        const float step = (gb - ga) * invN;
        float g = ga;
        for (int i = 0; i < n; ++i, g += step)
            out[i] += inL[i] * g;
    }

    if (isStereo && inR != nullptr)
    {
        const auto gStartR = vbapGains (sR, panStart.size, monitorMode);
        const auto gEndR   = vbapGains (eR, panEnd.size,   monitorMode);

        for (int ch = 0; ch < rigCh; ++ch)
        {
            const float ga = gStartR[(size_t) ch];
            const float gb = gEndR[(size_t) ch];
            if (ga == 0.0f && gb == 0.0f)
                continue;

            float* out = dst.getWritePointer (ch);
            const float step = (gb - ga) * invN;
            float g = ga;
            for (int i = 0; i < n; ++i, g += step)
                out[i] += inR[i] * g;
        }
    }
}

void Engine::finishBlock (torq::AudioBuffer<float>& dest, SpatialMonitorMode monitorMode,
                          int numFrames, Telemetry* telemetry) noexcept
{
    const int n = torq::jmin (numFrames, preparedBlockSize);
    const int outCh = spatialMonitorChannels (monitorMode);
    if (dest.getNumChannels() < outCh || n <= 0)
        return;

    if (monitorMode == SpatialMonitorMode::binaural)
    {
        // Fold BinauralMode::off bed into dryBypassStereo
        Surround::foldDown (bedRigs[0].getArrayOfReadPointers(), Surround::sevenOneTwoChannels,
                            dryBypassStereo.getWritePointer (0), dryBypassStereo.getWritePointer (1), n);

        // Map Near, Mid, Far 7.1.2 beds into their respective 7.1.4 virtual rigs
        for (int slot = 1; slot <= 3; ++slot)
            mixBed712Into (bedRigs[(size_t) slot].getArrayOfReadPointers(),
                           speakerRigs[(size_t) slot].getArrayOfWritePointers(),
                           Surround::sevenOneFourChannels,
                           SpatialMonitorMode::binaural, n);

        binaural.process (speakerRigs[1].getArrayOfReadPointers(),
                          speakerRigs[2].getArrayOfReadPointers(),
                          speakerRigs[3].getArrayOfReadPointers(),
                          dryBypassStereo.getReadPointer (0),
                          dryBypassStereo.getReadPointer (1),
                          dest.getWritePointer (0),
                          dest.getWritePointer (1),
                          n);
    }
    else
    {
        // Combine all 4 bed distance rigs into speakerRigs[2] using the target layout
        for (int slot = 0; slot < 4; ++slot)
            mixBed712Into (bedRigs[(size_t) slot].getArrayOfReadPointers(),
                           speakerRigs[2].getArrayOfWritePointers(),
                           outCh, monitorMode, n);

        for (int ch = 0; ch < outCh; ++ch)
            std::copy_n (speakerRigs[2].getReadPointer (ch), n, dest.getWritePointer (ch));
    }

    if (telemetry != nullptr)
    {
        pendingTelemetry.activeChannels = outCh;
        float maxPeak = 0.0f;
        double sumSq = 0.0;
        for (int ch = 0; ch < outCh; ++ch)
        {
            const float* p = dest.getReadPointer (ch);
            float chPeak = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float v = p[i];
                chPeak = torq::jmax (chPeak, std::abs (v));
                sumSq += (double) v * (double) v;
            }
            pendingTelemetry.speakerPeaks[(size_t) ch] = chPeak;
            maxPeak = torq::jmax (maxPeak, chPeak);
        }
        const double ms = sumSq / (double) torq::jmax (1, n);
        pendingTelemetry.momentaryLufs = ms > 1.0e-12 ? (float) (-0.691 + 10.0 * std::log10 (ms)) : -70.0f;
        pendingTelemetry.truePeakDb = maxPeak > 1.0e-5f ? (float) (20.0 * std::log10 (maxPeak)) : -100.0f;
        telemetry->publish (pendingTelemetry);
    }
}
}
