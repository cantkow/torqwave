#include "SpatialRenderer.h"
#include <algorithm>
#include <cmath>

namespace SpatialRenderer
{
namespace
{
    //==========================================================================
    // ITU-R BS.2127-1 Section 7.3.10 & 7.3.11: Cartesian / Allocentric Panner
    //==========================================================================
    constexpr int kGridXY = 40;
    constexpr int kGridZMax = 40;
    constexpr int kGridZUpper = 20;
    constexpr double kAxisEps = 0.001;
    constexpr double kNormTol = 1.0e-5;
    constexpr double kFloorZero = 3.1622776601683795e-7; // 10^(-6.5)

    struct AlloSpeaker
    {
        int channel = 0;
        double x = 0.0;
        double y = 1.0;
        double z = 0.0;
    };

    /** BS.2127-1 Section 7.3.10 1D bracketing cosine-law axis gain. */
    double axisGain (double v, const double* vals, int count) noexcept
    {
        bool hasOther = false;
        double vOther = 0.0;

        if (v >= 0.0)
        {
            for (int i = 0; i < count; ++i)
            {
                const double u = vals[i];
                if (u < v - kAxisEps && (! hasOther || u > vOther))
                {
                    vOther = u;
                    hasOther = true;
                }
            }
            if (! hasOther)
                return 1.0;
            if (vOther >= 0.0)
                return 0.0;
            const double t = v / (v - vOther);
            return std::cos (t * torq::MathConstants<double>::halfPi);
        }
        else
        {
            for (int i = 0; i < count; ++i)
            {
                const double u = vals[i];
                if (u > v + kAxisEps && (! hasOther || u < vOther))
                {
                    vOther = u;
                    hasOther = true;
                }
            }
            if (! hasOther)
                return 1.0;
            if (vOther <= 0.0)
                return 0.0;
            const double t = (-v) / (vOther - v);
            return std::cos (t * torq::MathConstants<double>::halfPi);
        }
    }

    /** Precomputed allocentric speaker layout and separable virtual grid factors for BS.2127-1 7.3.10 / 7.3.11. */
    struct AllocentricLayout
    {
        int numChannels = 2;
        int numSpeakers = 0;
        int dim = 1;                  // 1: single row, 2: single Z-plane, 3: 2 Z-planes, 4: 3+ Z-planes
        bool hasBottomLayer = false;
        int nz = kGridZUpper;
        std::array<AlloSpeaker, maxOutputChannels> speakers {};

        // Uniform virtual source grid coordinates
        std::array<double, kGridXY> gridX {};
        std::array<double, kGridXY> gridY {};
        std::array<double, kGridZMax> gridZ {};

        // Precomputed separable point-panner factors g_point_x(j, x_s), g_point_y(j, y_s), g_point_z(j, z_s)
        std::array<std::array<double, kGridXY>, maxOutputChannels> gpx {};
        std::array<std::array<double, kGridXY>, maxOutputChannels> gpy {};
        std::array<std::array<double, kGridZMax>, maxOutputChannels> gpz {};

        // Boundary point-panner factors at walls/floor/ceiling
        std::array<double, maxOutputChannels> gpxLeft {};
        std::array<double, maxOutputChannels> gpxRight {};
        std::array<double, maxOutputChannels> gpyFront {};
        std::array<double, maxOutputChannels> gpyBack {};
        std::array<double, maxOutputChannels> gpzCeil {};
        std::array<double, maxOutputChannels> gpzFloor {};

        double computeGx (int j, double xo) const noexcept
        {
            const auto& sj = speakers[(size_t) j];
            double vals[maxOutputChannels];
            int cnt = 0;
            for (int i = 0; i < numSpeakers; ++i)
            {
                const auto& si = speakers[(size_t) i];
                if (std::abs (si.z - sj.z) < kAxisEps && std::abs (si.y - sj.y) < kAxisEps)
                    vals[cnt++] = si.x - xo;
            }
            return axisGain (sj.x - xo, vals, cnt);
        }

        double computeGy (int j, double yo) const noexcept
        {
            const auto& sj = speakers[(size_t) j];
            double vals[maxOutputChannels];
            int cnt = 0;
            for (int i = 0; i < numSpeakers; ++i)
            {
                const auto& si = speakers[(size_t) i];
                if (std::abs (si.z - sj.z) < kAxisEps)
                    vals[cnt++] = si.y - yo;
            }
            return axisGain (sj.y - yo, vals, cnt);
        }

        double computeGz (int j, double zo) const noexcept
        {
            const auto& sj = speakers[(size_t) j];
            double vals[maxOutputChannels];
            for (int i = 0; i < numSpeakers; ++i)
                vals[i] = speakers[(size_t) i].z - zo;
            return axisGain (sj.z - zo, vals, numSpeakers);
        }

        static AllocentricLayout build (Surround::Layout layout)
        {
            AllocentricLayout a;
            a.numChannels = Surround::layoutChannels (layout);
            const auto& specs = Surround::layoutSpeakers (layout);

            for (const auto& sp : specs)
            {
                if (sp.isLfe)
                    continue;
                if (a.numSpeakers < maxOutputChannels)
                {
                    a.speakers[(size_t) a.numSpeakers++] = { sp.channel, (double) sp.cartX, (double) sp.cartY, (double) sp.cartZ };
                    if (sp.cartZ < -kAxisEps)
                        a.hasBottomLayer = true;
                }
            }

            // Classify layout dimensionality (BS.2127-1 Section 7.3.11.4)
            std::vector<double> distinctZ;
            std::vector<double> distinctY;
            for (int i = 0; i < a.numSpeakers; ++i)
            {
                const double z = a.speakers[(size_t) i].z;
                const double y = a.speakers[(size_t) i].y;
                if (std::none_of (distinctZ.begin(), distinctZ.end(), [z] (double u) { return std::abs (u - z) < kAxisEps; }))
                    distinctZ.push_back (z);
                if (std::none_of (distinctY.begin(), distinctY.end(), [y] (double u) { return std::abs (u - y) < kAxisEps; }))
                    distinctY.push_back (y);
            }

            if (distinctZ.size() >= 3)
                a.dim = 4;
            else if (distinctZ.size() == 2)
                a.dim = 3;
            else if (distinctY.size() >= 2)
                a.dim = 2;
            else
                a.dim = 1;

            a.nz = a.hasBottomLayer ? kGridZMax : kGridZUpper;

            for (int k = 0; k < kGridXY; ++k)
            {
                a.gridX[(size_t) k] = -1.0 + 2.0 * (double) k / (double) (kGridXY - 1);
                a.gridY[(size_t) k] = -1.0 + 2.0 * (double) k / (double) (kGridXY - 1);
            }

            for (int k = 0; k < a.nz; ++k)
            {
                a.gridZ[(size_t) k] = a.hasBottomLayer
                    ? (-1.0 + 2.0 * (double) k / (double) (a.nz - 1))
                    : ((double) k / (double) (a.nz - 1));
            }

            for (int j = 0; j < a.numSpeakers; ++j)
            {
                for (int k = 0; k < kGridXY; ++k)
                {
                    a.gpx[(size_t) j][(size_t) k] = a.computeGx (j, a.gridX[(size_t) k]);
                    a.gpy[(size_t) j][(size_t) k] = a.computeGy (j, a.gridY[(size_t) k]);
                }
                for (int k = 0; k < a.nz; ++k)
                    a.gpz[(size_t) j][(size_t) k] = a.computeGz (j, a.gridZ[(size_t) k]);

                a.gpxLeft[(size_t) j]  = a.computeGx (j, -1.0);
                a.gpxRight[(size_t) j] = a.computeGx (j,  1.0);
                a.gpyFront[(size_t) j] = a.computeGy (j,  1.0);
                a.gpyBack[(size_t) j]  = a.computeGy (j, -1.0);
                a.gpzCeil[(size_t) j]  = a.computeGz (j,  1.0);
                a.gpzFloor[(size_t) j] = a.computeGz (j, -1.0);
            }

            return a;
        }
    };

    const AllocentricLayout& getAlloLayout (Surround::Layout layout)
    {
        static const AllocentricLayout lMono  = AllocentricLayout::build (Surround::Layout::mono);
        static const AllocentricLayout l20    = AllocentricLayout::build (Surround::Layout::stereo);
        static const AllocentricLayout l51    = AllocentricLayout::build (Surround::Layout::fiveOne);
        static const AllocentricLayout l514   = AllocentricLayout::build (Surround::Layout::fiveOneFour);
        static const AllocentricLayout l71    = AllocentricLayout::build (Surround::Layout::sevenOne);
        static const AllocentricLayout l712   = AllocentricLayout::build (Surround::Layout::sevenOneTwo);
        static const AllocentricLayout l714   = AllocentricLayout::build (Surround::Layout::sevenOneFour);
        static const AllocentricLayout l916   = AllocentricLayout::build (Surround::Layout::nineOneSix);

        switch (layout)
        {
            case Surround::Layout::mono:         return lMono;
            case Surround::Layout::stereo:
            case Surround::Layout::headphones:   return l20;
            case Surround::Layout::fiveOne:      return l51;
            case Surround::Layout::fiveOneFour:  return l514;
            case Surround::Layout::sevenOne:     return l71;
            case Surround::Layout::sevenOneTwo:  return l712;
            case Surround::Layout::sevenOneFour: return l714;
            case Surround::Layout::nineOneSix:   return l916;
        }
        return l714;
    }

    /** BS.2127-1 Section 7.3.11.1 piecewise-linear pre-scaling [0, 1] -> [0, 2.8]. */
    double preScaleExtent (double u) noexcept
    {
        const double x = torq::jlimit (0.0, 1.0, u);
        if (x <= 0.2)  return x * (0.3 / 0.2);
        if (x <= 0.5)  return 0.3 + (x - 0.2) * ((1.0 - 0.3) / (0.5 - 0.2));
        if (x <= 0.75) return 1.0 + (x - 0.5) * ((1.8 - 1.0) / (0.75 - 0.5));
        return 1.8 + (x - 0.75) * ((2.8 - 1.8) / (1.0 - 0.75));
    }

    double weightXY (double q, double o, double s) noexcept
    {
        const double r = 1.5 * (q - o) / (2.0 * s);
        const double r2 = r * r;
        const double expo = torq::jmin (r2 * r2, 6.5);
        return std::pow (10.0, -expo);
    }

    /** BS.2127-1 Section 7.3.11.3 vertical weight with Erratum E2 safeguard:
        Published BS.2127-1 prints cos(s * 3*pi/7) with pre-scaled s up to 2.8, which becomes
        negative for s > 7/6 (~1.167) and would produce NaN when raised to fractional p in [2, 6].
        Using the unscaled raw height extent u_z in [0, 1] keeps cos(u_z * 3*pi/7) strictly
        positive in [0.2225, 1.0] and monotonically smooth across the entire [0, 1] extent range. */
    double weightZ (double q, double o, double s, double rawUz) noexcept
    {
        const double r = 1.5 * (q - o) / s;
        const double r2 = r * r;
        const double expo = torq::jmin (r2 * r2, 6.5);
        const double cosFactor = std::cos (torq::jlimit (0.0, 1.0, rawUz) * (3.0 * torq::MathConstants<double>::pi / 7.0));
        return std::pow (10.0, -expo) * cosFactor;
    }

    bool normaliseL2 (double* v, int count) noexcept
    {
        double sumSq = 0.0;
        for (int i = 0; i < count; ++i)
            sumSq += v[i] * v[i];
        const double norm = std::sqrt (sumSq);
        if (norm > kNormTol)
        {
            const double inv = 1.0 / norm;
            for (int i = 0; i < count; ++i)
                v[i] *= inv;
            return true;
        }
        for (int i = 0; i < count; ++i)
            v[i] = 0.0;
        return false;
    }

    void solveCartesian (const AllocentricLayout& a, double px, double py, double pz,
                         double uWidth, double uDepth, double uHeight,
                         std::array<float, maxOutputChannels>& out) noexcept
    {
        out.fill (0.0f);
        if (a.numSpeakers <= 0)
            return;

        const double pox = torq::jlimit (-1.0, 1.0, std::isfinite (px) ? px : 0.0);
        const double poy = torq::jlimit (-1.0, 1.0, std::isfinite (py) ? py : 1.0);
        const double poz = torq::jlimit (-1.0, 1.0, std::isfinite (pz) ? pz : 0.0);

        // Step 0: Point-source gains g_point (BS.2127-1 Section 7.3.10)
        // Note: poz in [-1, 1] is NOT clamped to 0 here; layouts without a bottom layer naturally
        // select the lowest available Z-plane (g_z = 1.0) via axisGain.
        double gPoint[maxOutputChannels] {};
        for (int j = 0; j < a.numSpeakers; ++j)
        {
            const double gz = a.computeGz (j, poz);
            if (gz == 0.0)
            {
                gPoint[j] = 0.0;
                continue;
            }
            const double gy = a.computeGy (j, poy);
            if (gy == 0.0)
            {
                gPoint[j] = 0.0;
                continue;
            }
            const double gx = a.computeGx (j, pox);
            gPoint[j] = gx * gy * gz;
        }

        // Step 1: Pre-scale extents [0, 1] -> [0, 2.8] (BS.2127-1 Section 7.3.11.1)
        const double ux = torq::jlimit (0.0, 1.0, std::isfinite (uWidth)  ? uWidth  : 0.0);
        const double uy = torq::jlimit (0.0, 1.0, std::isfinite (uDepth)  ? uDepth  : 0.0);
        const double uz = torq::jlimit (0.0, 1.0, std::isfinite (uHeight) ? uHeight : 0.0);

        const double shx = preScaleExtent (ux);
        const double shy = preScaleExtent (uy);
        const double shz = preScaleExtent (uz);

        // Compute un-clamped effective extent s_eff so size == 0 produces exact point-source gains
        // and crossfades smoothly across [0, s_fade = 0.2].
        double sEff = shx;
        if (a.dim >= 3)
        {
            double s[3] = { shx, shy, shz };
            if (s[0] < s[1]) std::swap (s[0], s[1]);
            if (s[1] < s[2]) std::swap (s[1], s[2]);
            if (s[0] < s[1]) std::swap (s[0], s[1]);
            sEff = (6.0 / 9.0) * s[0] + (2.0 / 9.0) * s[1] + (1.0 / 9.0) * s[2];
        }
        else if (a.dim == 2)
        {
            const double s1 = torq::jmax (shx, shy);
            const double s2 = torq::jmin (shx, shy);
            sEff = 0.75 * s1 + 0.25 * s2;
        }

        if (sEff <= 1.0e-7)
        {
            for (int j = 0; j < a.numSpeakers; ++j)
                out[(size_t) a.speakers[(size_t) j].channel] = (float) gPoint[j];
            return;
        }

        // Grid minimum clamps (BS.2127-1 Section 7.3.11.1)
        const double sx = torq::jmax (shx, 2.0 / (double) (kGridXY - 1));
        const double sy = torq::jmax (shy, 2.0 / (double) (kGridXY - 1));
        const double sz = torq::jmax (shz, 2.0 / (double) (a.nz - 1));

        // Step 2: Blending exponent p in [2, 6] (BS.2127-1 Section 7.3.11.3)
        const double p = (sEff <= 0.5)
            ? 6.0
            : torq::jlimit (2.0, 6.0, 6.0 - 4.0 * (sEff - 0.5) / (2.8 - 0.5));

        // Per BS.2127-1 Section 7.3.11 footnote 2: for layouts with no bottom layer, extent uses z_o = max(p_oz, 0).
        const double xo = pox;
        const double yo = poy;
        const double zo = a.hasBottomLayer ? poz : torq::jmax (poz, 0.0);

        // Precompute 1D weight arrays on the grid
        double wxArr[kGridXY];
        double wyArr[kGridXY];
        double wzArr[kGridZMax];
        for (int k = 0; k < kGridXY; ++k)
        {
            wxArr[k] = weightXY (a.gridX[(size_t) k], xo, sx);
            wyArr[k] = weightXY (a.gridY[(size_t) k], yo, sy);
        }
        if (a.dim >= 3)
        {
            for (int k = 0; k < a.nz; ++k)
                wzArr[k] = weightZ (a.gridZ[(size_t) k], zo, sz, uz);
        }

        const double wxLeft  = weightXY (-1.0, xo, sx);
        const double wxRight = weightXY ( 1.0, xo, sx);
        const double wyFront = weightXY ( 1.0, yo, sy);
        const double wyBack  = weightXY (-1.0, yo, sy);
        const double wzCeil  = (a.dim >= 3) ? weightZ ( 1.0, zo, sz, uz) : 0.0;
        const double wzFloor = (a.dim == 4) ? weightZ (-1.0, zo, sz, uz) : 0.0;

        // Step 3 & Step 4: Separable inside and boundary virtual-source gains
        double gInside[maxOutputChannels] {};
        double gBound[maxOutputChannels] {};

        for (int j = 0; j < a.numSpeakers; ++j)
        {
            double fx = 0.0;
            for (int k = 0; k < kGridXY; ++k)
            {
                const double t = a.gpx[(size_t) j][(size_t) k] * wxArr[k];
                if (t > 0.0)
                    fx += std::pow (t, p);
            }
            if (fx <= kFloorZero) fx = 0.0;

            double fy = 1.0;
            if (a.dim > 1)
            {
                fy = 0.0;
                for (int k = 0; k < kGridXY; ++k)
                {
                    const double t = a.gpy[(size_t) j][(size_t) k] * wyArr[k];
                    if (t > 0.0)
                        fy += std::pow (t, p);
                }
                if (fy <= kFloorZero) fy = 0.0;
            }

            double fz = 1.0;
            if (a.dim >= 3)
            {
                fz = 0.0;
                for (int k = 0; k < a.nz; ++k)
                {
                    const double t = a.gpz[(size_t) j][(size_t) k] * wzArr[k];
                    if (t > 0.0)
                        fz += std::pow (t, p);
                }
                if (fz <= kFloorZero) fz = 0.0;
            }

            gInside[j] = fx * fy * fz;

            const double bLeft  = (a.gpxLeft[(size_t) j]  > 0.0) ? std::pow (a.gpxLeft[(size_t) j]  * wxLeft,  p) : 0.0;
            const double bRight = (a.gpxRight[(size_t) j] > 0.0) ? std::pow (a.gpxRight[(size_t) j] * wxRight, p) : 0.0;
            const double bFront = (a.dim > 1  && a.gpyFront[(size_t) j] > 0.0) ? std::pow (a.gpyFront[(size_t) j] * wyFront, p) : 0.0;
            const double bBack  = (a.dim > 1  && a.gpyBack[(size_t) j]  > 0.0) ? std::pow (a.gpyBack[(size_t) j]  * wyBack,  p) : 0.0;
            const double bCeil  = (a.dim >= 3 && a.gpzCeil[(size_t) j]  > 0.0) ? std::pow (a.gpzCeil[(size_t) j]  * wzCeil,  p) : 0.0;
            const double bFloor = (a.dim == 4 && a.gpzFloor[(size_t) j] > 0.0) ? std::pow (a.gpzFloor[(size_t) j] * wzFloor, p) : 0.0;

            gBound[j] = (bFloor + bCeil) * fx * fy
                      + (bLeft  + bRight) * fy * fz
                      + (bFront + bBack) * fx * fz;
        }

        // Explicit L2 normalization of both g_inside and g_bound (Erratum E3 safeguard)
        normaliseL2 (gInside, a.numSpeakers);
        normaliseL2 (gBound, a.numSpeakers);

        // Step 5: Combine inside and boundary gains (Erratum E1: ceiling term is 1.0 - zo, not zo - 1.0)
        double dBound = torq::jmin (xo + 1.0, 1.0 - xo);
        if (a.dim >= 2)
            dBound = torq::jmin (dBound, torq::jmin (yo + 1.0, 1.0 - yo));
        if (a.dim >= 3)
            dBound = torq::jmin (dBound, torq::jmin (zo + 1.0, 1.0 - zo));
        dBound = torq::jmax (0.0, dBound);

        auto fadeH = [dBound] (double s) noexcept -> double
        {
            if (dBound >= s && dBound >= 0.4)
            {
                const double m = torq::jmax (2.0 * s, 0.4);
                return std::cbrt ((m * m * m) / (0.16 * 2.0 * s));
            }
            return std::cbrt ((dBound * 0.5) * (dBound / 0.4) * (dBound / 0.4));
        };

        double mu = 0.0;
        if (a.dim == 1)
        {
            const double hx = fadeH (sx);
            mu = hx * hx * hx;
        }
        else if (a.dim == 2)
        {
            const double hx = fadeH (sx);
            const double hy = fadeH (sy);
            mu = hx * std::pow (torq::jmax (0.0, hy), 1.5);
        }
        else
        {
            mu = fadeH (sx) * fadeH (sy) * fadeH (sz);
        }

        double gExtent[maxOutputChannels] {};
        const double invP = 1.0 / p;
        for (int j = 0; j < a.numSpeakers; ++j)
        {
            const double combined = torq::jmax (0.0, gBound[j] + mu * gInside[j]);
            gExtent[j] = combined > 0.0 ? std::pow (combined, invP) : 0.0;
        }

        if (! normaliseL2 (gExtent, a.numSpeakers))
        {
            for (int j = 0; j < a.numSpeakers; ++j)
                gExtent[j] = gPoint[j];
        }

        // Step 6: Crossfade extent with point-source gains for s_eff < 0.2 and final L2 normalization
        constexpr double sFade = 0.2;
        double alpha = 0.0, beta = 1.0;
        if (sEff < sFade)
        {
            const double angle = (sEff / sFade) * torq::MathConstants<double>::halfPi;
            alpha = std::cos (angle);
            beta  = std::sin (angle);
        }

        double gTotal[maxOutputChannels] {};
        for (int j = 0; j < a.numSpeakers; ++j)
            gTotal[j] = alpha * gPoint[j] + beta * gExtent[j];

        if (! normaliseL2 (gTotal, a.numSpeakers))
        {
            for (int j = 0; j < a.numSpeakers; ++j)
                gTotal[j] = gPoint[j];
        }

        for (int j = 0; j < a.numSpeakers; ++j)
            out[(size_t) a.speakers[(size_t) j].channel] = (float) gTotal[j];
    }

    //==========================================================================
    // Polar / Egocentric 3D VBAP Path (BS.2127-1 Section 6.1, cartesian == false)
    //==========================================================================
    struct SpeakerPos
    {
        int channel; // >= 0: real speaker; -1: virtual zenith; -2: virtual rear quad center; -3: virtual nadir
        float x, y, z;
    };

    struct Triplet
    {
        int ch[3];
        float inv[9];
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
        // Audio convention: az = 0 front (+Y), +az left (-X), -az right (+X), +el up (+Z)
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

    void addLowerRingFan (std::vector<Triplet>& triplets, const std::vector<SpeakerPos>& earRing, const SpeakerPos& nadir)
    {
        for (size_t i = 0; i < earRing.size(); ++i)
            triplets.push_back (makeTriplet (earRing[i], earRing[(i + 1) % earRing.size()], nadir));
    }

    struct Rig3D
    {
        int numChannels = 0;
        std::vector<SpeakerPos> speakers;
        std::vector<Triplet> triplets;
        std::vector<int> zenithChannels;
        std::vector<int> rearQuadChannels;
        std::vector<int> nadirChannels;

        static Rig3D build514()
        {
            // 5.1.4 (BS.2051-3 System D, 4+5+0): 0=L 1=R 2=C 3=LFE 4=Ls 5=Rs 6=Ltf 7=Rtf 8=Ltr 9=Rtr
            Rig3D r;
            r.numChannels = Surround::fiveOneFourChannels;
            const auto L   = fromAzEl (0,   30.0f,  0.0f);
            const auto R   = fromAzEl (1,  -30.0f,  0.0f);
            const auto C   = fromAzEl (2,    0.0f,  0.0f);
            const auto Ls  = fromAzEl (4,  110.0f,  0.0f);
            const auto Rs  = fromAzEl (5, -110.0f,  0.0f);
            const auto Ltf = fromAzEl (6,   30.0f, 30.0f);
            const auto Rtf = fromAzEl (7,  -30.0f, 30.0f);
            const auto Ltr = fromAzEl (8,  110.0f, 30.0f);
            const auto Rtr = fromAzEl (9, -110.0f, 30.0f);
            const SpeakerPos Top     { -1, 0.0f,  0.0f,  1.0f };
            const SpeakerPos RearMid = fromAzEl (-2, 180.0f, 15.0f);
            const SpeakerPos Nadir   { -3, 0.0f,  0.0f, -1.0f };

            r.speakers = { L, R, C, Ls, Rs, Ltf, Rtf, Ltr, Rtr };
            r.zenithChannels = { 6, 7, 8, 9 };
            r.rearQuadChannels = { 4, 5, 8, 9 };
            r.nadirChannels = { 0, 1, 2, 4, 5 };

            r.triplets = {
                makeTriplet (C, L, Ltf),
                makeTriplet (C, R, Rtf),
                makeTriplet (C, Ltf, Rtf),
                makeTriplet (L, Ls, Ltf),
                makeTriplet (Ls, Ltf, Ltr),
                makeTriplet (R, Rs, Rtf),
                makeTriplet (Rs, Rtf, Rtr),
                // Symmetric 4-triangle rear quad split (REN-009)
                makeTriplet (Ls, Rs, RearMid),
                makeTriplet (Rs, Rtr, RearMid),
                makeTriplet (Rtr, Ltr, RearMid),
                makeTriplet (Ltr, Ls, RearMid),
                // Virtual zenith cap
                makeTriplet (Ltf, Rtf, Top),
                makeTriplet (Ltf, Ltr, Top),
                makeTriplet (Rtf, Rtr, Top),
                makeTriplet (Ltr, Rtr, Top)
            };
            addLowerRingFan (r.triplets, { C, L, Ls, Rs, R }, Nadir);
            return r;
        }

        static Rig3D build712()
        {
            // 7.1.2 (2+7+0, BS.2094-2 / BS.2051 Table 1 nominal +30 deg upper elevation)
            Rig3D r;
            r.numChannels = Surround::sevenOneTwoChannels;
            const auto L   = fromAzEl (0,   30.0f,  0.0f);
            const auto R   = fromAzEl (1,  -30.0f,  0.0f);
            const auto C   = fromAzEl (2,    0.0f,  0.0f);
            const auto Lss = fromAzEl (4,   90.0f,  0.0f);
            const auto Rss = fromAzEl (5,  -90.0f,  0.0f);
            const auto Lrs = fromAzEl (6,  135.0f,  0.0f);
            const auto Rrs = fromAzEl (7, -135.0f,  0.0f);
            const auto Ltm = fromAzEl (8,   90.0f, 30.0f);
            const auto Rtm = fromAzEl (9,  -90.0f, 30.0f);
            const SpeakerPos Top   { -1, 0.0f, 0.0f,  1.0f };
            const SpeakerPos Nadir { -3, 0.0f, 0.0f, -1.0f };

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Ltm, Rtm };
            r.zenithChannels = { 8, 9 };
            r.nadirChannels = { 0, 1, 2, 4, 5, 6, 7 };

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
            addLowerRingFan (r.triplets, { C, L, Lss, Lrs, Rrs, Rss, R }, Nadir);
            return r;
        }

        static Rig3D build714()
        {
            // 7.1.4 (BS.2051-3 System J, 4+7+0, nominal +30 deg upper elevation)
            Rig3D r;
            r.numChannels = Surround::sevenOneFourChannels;
            const auto L   = fromAzEl (0,   30.0f,  0.0f);
            const auto R   = fromAzEl (1,  -30.0f,  0.0f);
            const auto C   = fromAzEl (2,    0.0f,  0.0f);
            const auto Lss = fromAzEl (4,   90.0f,  0.0f);
            const auto Rss = fromAzEl (5,  -90.0f,  0.0f);
            const auto Lrs = fromAzEl (6,  135.0f,  0.0f);
            const auto Rrs = fromAzEl (7, -135.0f,  0.0f);
            const auto Ltf = fromAzEl (8,   45.0f, 30.0f);
            const auto Rtf = fromAzEl (9,  -45.0f, 30.0f);
            const auto Ltr = fromAzEl (10, 135.0f, 30.0f);
            const auto Rtr = fromAzEl (11,-135.0f, 30.0f);
            const SpeakerPos Top     { -1, 0.0f,  0.0f,  1.0f };
            const SpeakerPos RearMid = fromAzEl (-2, 180.0f, 15.0f);
            const SpeakerPos Nadir   { -3, 0.0f,  0.0f, -1.0f };

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Ltf, Rtf, Ltr, Rtr };
            r.zenithChannels = { 8, 9, 10, 11 };
            r.rearQuadChannels = { 6, 7, 10, 11 };
            r.nadirChannels = { 0, 1, 2, 4, 5, 6, 7 };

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
                // Symmetric 4-triangle rear quad split (REN-009)
                makeTriplet (Lrs, Rrs, RearMid),
                makeTriplet (Rrs, Rtr, RearMid),
                makeTriplet (Rtr, Ltr, RearMid),
                makeTriplet (Ltr, Lrs, RearMid),
                // Virtual zenith cap
                makeTriplet (Ltf, Rtf, Top),
                makeTriplet (Ltf, Ltr, Top),
                makeTriplet (Rtf, Rtr, Top),
                makeTriplet (Ltr, Rtr, Top)
            };
            addLowerRingFan (r.triplets, { C, L, Lss, Lrs, Rrs, Rss, R }, Nadir);
            return r;
        }

        static Rig3D build916()
        {
            // 9.1.6 (6+9+0, BS.2094-2 / BS.2051 Table 1 nominal +30 deg upper elevation)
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
            const auto Ltf = fromAzEl (10,  45.0f, 30.0f);
            const auto Rtf = fromAzEl (11, -45.0f, 30.0f);
            const auto Ltm = fromAzEl (12,  90.0f, 30.0f);
            const auto Rtm = fromAzEl (13, -90.0f, 30.0f);
            const auto Ltr = fromAzEl (14, 135.0f, 30.0f);
            const auto Rtr = fromAzEl (15,-135.0f, 30.0f);
            const SpeakerPos Top     { -1, 0.0f,  0.0f,  1.0f };
            const SpeakerPos RearMid = fromAzEl (-2, 180.0f, 15.0f);
            const SpeakerPos Nadir   { -3, 0.0f,  0.0f, -1.0f };

            r.speakers = { L, R, C, Lss, Rss, Lrs, Rrs, Lw, Rw, Ltf, Rtf, Ltm, Rtm, Ltr, Rtr };
            r.zenithChannels = { 12, 13 };
            r.rearQuadChannels = { 6, 7, 14, 15 };
            r.nadirChannels = { 0, 1, 2, 4, 5, 6, 7, 8, 9 };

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
                // Symmetric 4-triangle rear quad split (REN-009)
                makeTriplet (Lrs, Rrs, RearMid),
                makeTriplet (Rrs, Rtr, RearMid),
                makeTriplet (Rtr, Ltr, RearMid),
                makeTriplet (Ltr, Lrs, RearMid),
                // Virtual zenith cap
                makeTriplet (Ltf, Rtf, Top),
                makeTriplet (Ltf, Ltm, Top),
                makeTriplet (Rtf, Rtm, Top),
                makeTriplet (Ltm, Ltr, Top),
                makeTriplet (Rtm, Rtr, Top),
                makeTriplet (Ltr, Rtr, Top)
            };
            addLowerRingFan (r.triplets, { C, L, Lw, Lss, Lrs, Rrs, Rss, Rw, R }, Nadir);
            return r;
        }
    };

    const Rig3D& getRig514() { static const Rig3D r = Rig3D::build514(); return r; }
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

    void solvePolarRig3D (const Rig3D& rig, Vec3 pos, float size, std::array<float, maxOutputChannels>& out) noexcept
    {
        out.fill (0.0f);
        // Preserve full Z in [-1, 1] (REN-002); lower hemisphere resolves via virtual nadir
        const float cx = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.x) ? pos.x : 0.0f);
        const float cy = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.y) ? pos.y : 1.0f);
        const float cz = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.z) ? pos.z : 0.0f);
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
                else if (ch == -1 && ! rig.zenithChannels.empty())
                {
                    const float share = bestW[k] / std::sqrt ((float) rig.zenithChannels.size());
                    for (int zc : rig.zenithChannels)
                        out[(size_t) zc] += share;
                }
                else if (ch == -2 && ! rig.rearQuadChannels.empty())
                {
                    const float share = bestW[k] / std::sqrt ((float) rig.rearQuadChannels.size());
                    for (int rc : rig.rearQuadChannels)
                        out[(size_t) rc] += share;
                }
                else if (ch == -3 && ! rig.nadirChannels.empty())
                {
                    const float share = bestW[k] / std::sqrt ((float) rig.nadirChannels.size());
                    for (int nc : rig.nadirChannels)
                        out[(size_t) nc] += share;
                }
            }
        }
        else
        {
            for (const auto& sp : rig.speakers)
            {
                const float dot = dir.x * sp.x + dir.y * sp.y + dir.z * sp.z;
                if (dot > 0.0f)
                    out[(size_t) sp.channel] = dot * dot;
            }
        }

        normaliseEnergy (out, rig.numChannels);

        const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (size) ? size : 0.0f);
        if (sz > 1.0e-5f && ! rig.speakers.empty())
        {
            const float focusE = 1.0f - sz;
            const float spreadE = sz / (float) rig.speakers.size();
            for (const auto& sp : rig.speakers)
            {
                const float g = out[(size_t) sp.channel];
                out[(size_t) sp.channel] = std::sqrt (focusE * g * g + spreadE);
            }
            normaliseEnergy (out, rig.numChannels);
        }
    }

    void solvePolarHorizontalRing (bool sevenOne, Vec3 pos, float size, std::array<float, maxOutputChannels>& out) noexcept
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
        else
        {
            const float eq = 1.0f / std::sqrt ((float) count);
            for (int i = 0; i < count; ++i)
                out[(size_t) channels[i]] = eq;
        }

        const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (size) ? size : 0.0f);
        if (sz > 1.0e-5f)
        {
            const float focusE = 1.0f - sz;
            const float spreadE = sz / (float) count;
            for (int i = 0; i < count; ++i)
            {
                const float g = out[(size_t) channels[i]];
                out[(size_t) channels[i]] = std::sqrt (focusE * g * g + spreadE);
            }
        }
        normaliseEnergy (out, totalCh);
    }

    Surround::Layout renderingLayoutFor (SpatialMonitorMode mode) noexcept
    {
        if (mode == SpatialMonitorMode::binaural)
            return Surround::Layout::sevenOneFour;
        return spatialMonitorLayout (mode);
    }
}

SpatialPos SpatialPos::fromPolar (float azDeg, float elDeg, float distance) noexcept
{
    const float az = torq::degreesToRadians (azDeg);
    const float el = torq::degreesToRadians (elDeg);
    const float d = torq::jlimit (0.0f, 1.0f, std::isfinite (distance) ? distance : 1.0f);
    const float ce = std::cos (el);
    return { -std::sin (az) * ce * d, std::cos (az) * ce * d, std::sin (el) * d, false };
}

std::array<float, maxOutputChannels> objectGains (SpatialPos pos,
                                                  float width, float depth, float height,
                                                  Surround::Layout layout) noexcept
{
    std::array<float, maxOutputChannels> g {};

    if (pos.cartesian)
    {
        solveCartesian (getAlloLayout (layout), pos.x, pos.y, pos.z, width, depth, height, g);
        return g;
    }

    const float isoSize = torq::jmax (width, torq::jmax (depth, height));
    const Vec3 v { pos.x, pos.y, pos.z };

    switch (layout)
    {
        case Surround::Layout::mono:
            g[0] = 1.0f;
            return g;

        case Surround::Layout::stereo:
        case Surround::Layout::headphones:
        {
            const float x = torq::jlimit (-1.0f, 1.0f, std::isfinite (pos.x) ? pos.x : 0.0f);
            const float sz = torq::jlimit (0.0f, 1.0f, std::isfinite (isoSize) ? isoSize : 0.0f);
            const float angle = (x * (1.0f - 0.7f * sz) + 1.0f) * 0.5f * torq::MathConstants<float>::halfPi;
            g[0] = std::cos (angle);
            g[1] = std::sin (angle);
            return g;
        }

        case Surround::Layout::fiveOne:
            solvePolarHorizontalRing (false, v, isoSize, g);
            return g;

        case Surround::Layout::fiveOneFour:
            solvePolarRig3D (getRig514(), v, isoSize, g);
            return g;

        case Surround::Layout::sevenOne:
            solvePolarHorizontalRing (true, v, isoSize, g);
            return g;

        case Surround::Layout::sevenOneTwo:
            solvePolarRig3D (getRig712(), v, isoSize, g);
            return g;

        case Surround::Layout::sevenOneFour:
            solvePolarRig3D (getRig714(), v, isoSize, g);
            return g;

        case Surround::Layout::nineOneSix:
            solvePolarRig3D (getRig916(), v, isoSize, g);
            return g;
    }

    return g;
}

std::array<float, maxOutputChannels> objectGains (SpatialPos pos,
                                                  float width, float depth, float height,
                                                  SpatialMonitorMode mode) noexcept
{
    return objectGains (pos, width, depth, height, renderingLayoutFor (mode));
}

std::array<float, maxOutputChannels> vbapGains (Vec3 pos, float size, SpatialMonitorMode mode) noexcept
{
    return objectGains ({ pos.x, pos.y, pos.z, true }, size, size, size, mode);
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

double blockTargetTime (const BlockTiming& block) noexcept
{
    // BS.2127-1 Section 6.4-6.5 / 7.2 Cases A/B/C/D:
    // Case A: First block or after a gap -> instant set at startTime.
    if (block.isFirstOrAfterGap)
        return block.startTime;

    const double dur = torq::jmax (0.0, block.duration);
    if (block.jumpPosition)
    {
        // Case B: jumpPosition == 1 with interpolationLength -> ramp over clamped interpolationLength.
        if (block.hasInterpolationLength)
            return block.startTime + torq::jlimit (0.0, dur, block.interpolationLength);
        // Case C: jumpPosition == 1 without interpolationLength -> instant jump at startTime.
        return block.startTime;
    }

    // Case D: jumpPosition == 0 -> ramp linearly over full block duration.
    return block.startTime + dur;
}

float interpolateBlockGain (double t, const BlockTiming& block, float fromGain, float toGain) noexcept
{
    const double target = blockTargetTime (block);
    const double rampLen = target - block.startTime;
    if (rampLen <= 1.0e-12 || t >= target)
        return toGain;
    if (t <= block.startTime)
        return fromGain;

    const double frac = (t - block.startTime) / rampLen;
    return (float) ((double) fromGain + ((double) toGain - (double) fromGain) * frac);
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
        // 5.1 (0+5+0): L R C LFE Ls Rs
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

    if (mode == SpatialMonitorMode::spatial514 && dstChannels >= 10)
    {
        // 5.1.4 (4+5+0): L R C LFE Ls Rs Ltf Rtf Ltr Rtr
        for (int i = 0; i < numFrames; ++i)
        {
            dst[0][i] += bed10[0][i];
            dst[1][i] += bed10[1][i];
            dst[2][i] += bed10[2][i];
            dst[3][i] += bed10[3][i];
            dst[4][i] += fg * (bed10[4][i] + bed10[6][i]);
            dst[5][i] += fg * (bed10[5][i] + bed10[7][i]);
            const float lt = fg * bed10[8][i];
            const float rt = fg * bed10[9][i];
            dst[6][i] += lt;
            dst[8][i] += lt;
            dst[7][i] += rt;
            dst[9][i] += rt;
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
    HeadShadow h;
    constexpr double headRadius = 0.0875;
    constexpr double cSound = 343.0;
    constexpr double alphaMin = 0.08;
    constexpr double thetaMin = 150.0 * torq::MathConstants<double>::pi / 180.0;

    const double clamped = torq::jlimit (0.0, torq::MathConstants<double>::pi, angleToEarRad);
    const double alpha = (1.0 + alphaMin * 0.5) + (1.0 - alphaMin * 0.5) * std::cos (torq::jmin (clamped, thetaMin) * torq::MathConstants<double>::pi / thetaMin);
    const double w0 = 1.4 * cSound / headRadius;
    const double k = w0 / (2.0 * torq::jmax (8000.0, sr));

    const double denom = 1.0 + k;
    h.b0 = (float) ((alpha + k) / denom);
    h.b1 = (float) ((-alpha + k) / denom);
    h.a1 = (float) ((-1.0 + k) / denom);
    return h;
}

void BinauralProcessor::EarlyReflections::prepare (double sr)
{
    static constexpr int baseL[4] = { 311, 563, 887, 1327 };
    static constexpr int baseR[4] = { 349, 619, 941, 1399 };
    const double scale = torq::jmax (8000.0, sr) / 48000.0;
    for (int t = 0; t < 4; ++t)
    {
        tapsL[t] = torq::jlimit (1, kBufSize - 2, (int) std::llround ((double) baseL[t] * scale));
        tapsR[t] = torq::jlimit (1, kBufSize - 2, (int) std::llround ((double) baseR[t] * scale));
    }
    dampL = BinauralProcessor::makeLowPass (sr, 5200.0, 0.707);
    dampR = BinauralProcessor::makeLowPass (sr, 5200.0, 0.707);
    reset();
}

void BinauralProcessor::EarlyReflections::tick (float inL, float inR, float wetGain, float& outL, float& outR) noexcept
{
    bufL[(size_t) writePos] = inL;
    bufR[(size_t) writePos] = inR;

    static constexpr float tapG[4] = { 0.42f, -0.33f, 0.25f, -0.18f };

    float sumL = 0.0f, sumR = 0.0f;
    for (int t = 0; t < 4; ++t)
    {
        const float l = bufL[(size_t) ((writePos - tapsL[t]) & kMask)];
        const float r = bufR[(size_t) ((writePos - tapsR[t]) & kMask)];
        sumL += (l * 0.88f + r * 0.12f) * tapG[t];
        sumR += (r * 0.88f + l * 0.12f) * tapG[t];
    }

    writePos = (writePos + 1) & kMask;
    outL += dampL.tick (sumL) * wetGain;
    outR += dampR.tick (sumR) * wetGain;
}

void BinauralProcessor::prepare (double sr)
{
    sampleRate = torq::jmax (8000.0, sr);
    lfeFilter = makeLowPass (sampleRate, 120.0, 0.707);

    // 7.1.4 virtual speaker coordinates aligned to BS.2051-3 System J nominal (+30 deg height elevation)
    static constexpr float az[Surround::sevenOneFourChannels] = {
         30.0f, -30.0f, 0.0f, 0.0f,  90.0f, -90.0f, 135.0f, -135.0f,  45.0f, -45.0f, 135.0f, -135.0f
    };
    static constexpr float el[Surround::sevenOneFourChannels] = {
          0.0f,   0.0f, 0.0f, 0.0f,   0.0f,   0.0f,   0.0f,    0.0f,  30.0f,  30.0f,  30.0f,   30.0f
    };

    constexpr double headRadius = 0.0875;
    constexpr double cSound = 343.0;

    for (int ch = 0; ch < Surround::sevenOneFourChannels; ++ch)
    {
        earL[(size_t) ch].reset();
        earR[(size_t) ch].reset();

        if (ch == 3)
            continue;

        const auto sp = fromAzEl (ch, az[ch], el[ch]);

        const double angleL = std::acos (torq::jlimit (-1.0, 1.0, (double) (-sp.x)));
        const double angleR = std::acos (torq::jlimit (-1.0, 1.0, (double) ( sp.x)));

        const double absAz = std::abs (torq::degreesToRadians ((double) az[ch]));
        const double foldedAz = absAz > torq::MathConstants<double>::halfPi
                                    ? torq::MathConstants<double>::pi - absAz : absAz;
        const double itdSec = (headRadius / cSound) * (foldedAz + std::sin (foldedAz))
                            * std::cos (torq::degreesToRadians ((double) el[ch]));
        const float itdSamples = (float) torq::jlimit (0.0, 96.0, itdSec * sampleRate);

        earL[(size_t) ch].itd.delaySamples = (sp.x > 0.0f) ? itdSamples : 0.0f;
        earR[(size_t) ch].itd.delaySamples = (sp.x < 0.0f) ? itdSamples : 0.0f;

        earL[(size_t) ch].shadow = makeHeadShadow (sampleRate, angleL);
        earR[(size_t) ch].shadow = makeHeadShadow (sampleRate, angleR);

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

        const float baseGain = 0.78f;
        const float sideRatio = torq::jlimit (-1.0f, 1.0f, sp.x);
        const float leftNear  = torq::jmax (0.0f, -sideRatio);
        const float leftFar   = torq::jmax (0.0f,  sideRatio);
        const float rightNear = torq::jmax (0.0f,  sideRatio);
        const float rightFar  = torq::jmax (0.0f, -sideRatio);

        const float gainDbL = 1.5f * leftNear  - 24.0f * std::pow (leftFar,  0.72f);
        const float gainDbR = 1.5f * rightNear - 24.0f * std::pow (rightFar, 0.72f);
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
            auto& el = earL[(size_t) ch];
            auto& er = earR[(size_t) ch];
            const float dl = el.pinna2.tick (el.pinna1.tick (el.shadow.tick (el.itd.tick (sTotal)))) * el.gain;
            const float dr = er.pinna2.tick (er.pinna1.tick (er.shadow.tick (er.itd.tick (sTotal)))) * er.gain;
            sumL += dl;
            sumR += dr;

            const bool leftSide = (ch == 0 || ch == 4 || ch == 6 || ch == 8 || ch == 10);
            const bool rightSide = (ch == 1 || ch == 5 || ch == 7 || ch == 9 || ch == 11);
            const float wL = leftSide ? 0.95f : rightSide ? 0.05f : 0.65f;
            const float wR = rightSide ? 0.95f : leftSide ? 0.05f : 0.65f;

            nearRoomL += sn * wL; nearRoomR += sn * wR;
            midRoomL  += sm * wL; midRoomR  += sm * wR;
            farRoomL  += sf * wL; farRoomR  += sf * wR;
        }

        const float lfeOut = lfeFilter.tick (lfeIn) * Surround::foldGain;
        sumL += lfeOut;
        sumR += lfeOut;

        roomNear.tick (nearRoomL, nearRoomR, 0.050f, sumL, sumR);
        roomMid.tick  (midRoomL,  midRoomR,  0.140f, sumL, sumR);
        roomFar.tick  (farRoomL,  farRoomR,  0.280f, sumL, sumR);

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
    meter51Rig.setSize (Surround::fiveOneChannels, preparedBlockSize, false, true, true);
    binaural.prepare (sampleRate);
    liveMeter51.prepare (sampleRate, Surround::Layout::fiveOne);
    pendingTelemetry = {};
    meter51Active = false;

    // Pre-warm immutable layout tables off the audio thread so the first process callback never lazily allocates
    (void) getAlloLayout (Surround::Layout::mono);
    (void) getAlloLayout (Surround::Layout::stereo);
    (void) getAlloLayout (Surround::Layout::fiveOne);
    (void) getAlloLayout (Surround::Layout::fiveOneFour);
    (void) getAlloLayout (Surround::Layout::sevenOne);
    (void) getAlloLayout (Surround::Layout::sevenOneTwo);
    (void) getAlloLayout (Surround::Layout::sevenOneFour);
    (void) getAlloLayout (Surround::Layout::nineOneSix);
    (void) getRig514();
    (void) getRig712();
    (void) getRig714();
    (void) getRig916();
}

void Engine::reset() noexcept
{
    for (auto& b : bedRigs) b.clear();
    for (auto& s : speakerRigs) s.clear();
    dryBypassStereo.clear();
    meter51Rig.clear();
    binaural.reset();
    liveMeter51.reset();
    pendingTelemetry = {};
    meter51Active = false;
}

void Engine::beginBlock (int numFrames, bool collect51Meter) noexcept
{
    const int n = torq::jmin (numFrames, preparedBlockSize);
    for (auto& b : bedRigs) b.clear (0, n);
    for (auto& s : speakerRigs) s.clear (0, n);
    dryBypassStereo.clear (0, n);
    meter51Active = collect51Meter;
    if (meter51Active)
        meter51Rig.clear (0, n);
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

void Engine::recordObjectTelemetry (torq::uint32 trackId, const Vec3& pos, float size, float peak, bool isStereoRight) noexcept
{
    for (int k = 0; k < pendingTelemetry.numObjects; ++k)
    {
        auto& entry = pendingTelemetry.objects[(size_t) k];
        if (entry.trackId == trackId && entry.isStereoRight == isStereoRight)
        {
            entry.x = pos.x;
            entry.y = pos.y;
            entry.z = pos.z;
            entry.size = size;
            entry.peak = torq::jmax (entry.peak, peak);
            return;
        }
    }

    if (pendingTelemetry.numObjects < maxTelemetryObjects)
        pendingTelemetry.objects[(size_t) pendingTelemetry.numObjects++] = { trackId, pos.x, pos.y, pos.z, size, peak, false, isStereoRight };
}

void Engine::addTrackToBedStepped (const float* inL, const float* inR, bool isStereo,
                                   const SurroundPan& panStart, const SurroundPan& panEnd,
                                   int destOffset, int numFrames,
                                   int gridOffset, int gridLength,
                                   BinauralMode bm) noexcept
{
    if (inL == nullptr || numFrames <= 0 || destOffset < 0 || destOffset >= preparedBlockSize)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize - destOffset);
    const float invGrid = 1.0f / (float) torq::jmax (1, gridLength);
    auto& dst = bedRigs[(size_t) modeSlot (bm)];

    const auto [sL, sR] = stereoObjectPositions (panStart);
    const auto [eL, eR] = stereoObjectPositions (panEnd);

    // Prevent +6 dB mono-collapse gain boost when narrowing stereo bed width toward 0
    // (matches SessionMixer::surroundGains: cos((1 - width) * pi / 4) -> 0.7071 at width 0, 1.0 at width 1).
    const bool stereoActive = isStereo && inR != nullptr;
    const float scaleA = stereoActive ? std::cos ((1.0f - torq::jlimit (0.0f, 1.0f, panStart.width)) * torq::MathConstants<float>::pi * 0.25f) : 1.0f;
    const float scaleB = stereoActive ? std::cos ((1.0f - torq::jlimit (0.0f, 1.0f, panEnd.width))   * torq::MathConstants<float>::pi * 0.25f) : 1.0f;

    const SpatialPos spStartL { isStereo ? sL.x : panStart.x, isStereo ? sL.y : panStart.y, isStereo ? sL.z : panStart.z, panStart.cartesian };
    const SpatialPos spEndL   { isStereo ? eL.x : panEnd.x,   isStereo ? eL.y : panEnd.y,   isStereo ? eL.z : panEnd.z,   panEnd.cartesian };

    const auto gStartL = objectGains (spStartL, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::spatial712);
    const auto gEndL   = objectGains (spEndL,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::spatial712);

    for (int ch = 0; ch < Surround::sevenOneTwoChannels; ++ch)
    {
        if (ch == 3)
            continue;

        const float ga = gStartL[(size_t) ch] * scaleA;
        const float gb = gEndL[(size_t) ch]   * scaleB;
        if (ga == 0.0f && gb == 0.0f)
            continue;

        float* out = dst.getWritePointer (ch, destOffset);
        if (ga == gb)
        {
            for (int i = 0; i < n; ++i)
                out[i] += inL[i] * ga;
        }
        else
        {
            for (int i = 0; i < n; ++i)
                out[i] += inL[i] * (ga + (gb - ga) * ((float) (gridOffset + i) * invGrid));
        }
    }

    if (stereoActive)
    {
        const SpatialPos spStartR { sR.x, sR.y, sR.z, panStart.cartesian };
        const SpatialPos spEndR   { eR.x, eR.y, eR.z, panEnd.cartesian };
        const auto gStartR = objectGains (spStartR, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::spatial712);
        const auto gEndR   = objectGains (spEndR,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::spatial712);

        for (int ch = 0; ch < Surround::sevenOneTwoChannels; ++ch)
        {
            if (ch == 3)
                continue;

            const float ga = gStartR[(size_t) ch] * scaleA;
            const float gb = gEndR[(size_t) ch]   * scaleB;
            if (ga == 0.0f && gb == 0.0f)
                continue;

            float* out = dst.getWritePointer (ch, destOffset);
            if (ga == gb)
            {
                for (int i = 0; i < n; ++i)
                    out[i] += inR[i] * ga;
            }
            else
            {
                for (int i = 0; i < n; ++i)
                    out[i] += inR[i] * (ga + (gb - ga) * ((float) (gridOffset + i) * invGrid));
            }
        }
    }

    // LFE feed (ch 3) for bed tracks
    const float lfeA = panStart.lfeDb > SurroundPan::lfeOff ? torq::Decibels::decibelsToGain (panStart.lfeDb) * Surround::foldGain : 0.0f;
    const float lfeB = panEnd.lfeDb   > SurroundPan::lfeOff ? torq::Decibels::decibelsToGain (panEnd.lfeDb)   * Surround::foldGain : 0.0f;
    if (lfeA > 0.0f || lfeB > 0.0f)
    {
        float* lfeOut = dst.getWritePointer (3, destOffset);
        if (stereoActive)
        {
            for (int i = 0; i < n; ++i)
            {
                const float g = lfeA + (lfeB - lfeA) * ((float) (gridOffset + i) * invGrid);
                lfeOut[i] += (inL[i] + inR[i]) * g;
            }
        }
        else
        {
            for (int i = 0; i < n; ++i)
            {
                const float g = lfeA + (lfeB - lfeA) * ((float) (gridOffset + i) * invGrid);
                lfeOut[i] += inL[i] * g;
            }
        }
    }
}

void Engine::addTrackToBed (const float* inL, const float* inR, bool isStereo,
                            const SurroundPan& panStart, const SurroundPan& panEnd,
                            int numFrames, BinauralMode bm) noexcept
{
    addTrackToBedStepped (inL, inR, isStereo, panStart, panEnd, 0, numFrames, 0, torq::jmax (1, numFrames), bm);
}

void Engine::addObjectStepped (const float* inL, const float* inR, bool isStereo,
                               const SurroundPan& panStart, const SurroundPan& panEnd,
                               SpatialMonitorMode monitorMode, BinauralMode bm,
                               int destOffset, int numFrames,
                               int gridOffset, int gridLength,
                               torq::uint32 trackId) noexcept
{
    if (inL == nullptr || numFrames <= 0 || destOffset < 0 || destOffset >= preparedBlockSize)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize - destOffset);
    const float invGrid = 1.0f / (float) torq::jmax (1, gridLength);
    const int slot = (monitorMode == SpatialMonitorMode::binaural) ? modeSlot (bm) : 2;
    const int rigCh = (monitorMode == SpatialMonitorMode::binaural) ? Surround::sevenOneFourChannels
                                                                    : spatialMonitorChannels (monitorMode);

    const auto [sL, sR] = stereoObjectPositions (panStart);
    const auto [eL, eR] = stereoObjectPositions (panEnd);
    const Vec3 pStartL = isStereo ? sL : Vec3 { panStart.x, panStart.y, panStart.z };
    const Vec3 pEndL   = isStereo ? eL : Vec3 { panEnd.x,   panEnd.y,   panEnd.z   };
    const SpatialPos spStartL { pStartL.x, pStartL.y, pStartL.z, panStart.cartesian };
    const SpatialPos spEndL   { pEndL.x,   pEndL.y,   pEndL.z,   panEnd.cartesian };
    const SpatialPos spStartR { sR.x, sR.y, sR.z, panStart.cartesian };
    const SpatialPos spEndR   { eR.x, eR.y, eR.z, panEnd.cartesian };

    // Peak metering for telemetry
    float peakL = 0.0f, peakR = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        peakL = torq::jmax (peakL, std::abs (inL[i]));
        if (isStereo && inR != nullptr)
            peakR = torq::jmax (peakR, std::abs (inR[i]));
    }

    recordObjectTelemetry (trackId, pEndL, panEnd.size, peakL, false);
    if (isStereo && inR != nullptr)
        recordObjectTelemetry (trackId, eR, panEnd.size, peakR, true);

    auto accumulateStepped = [destOffset, n, gridOffset, invGrid] (torq::AudioBuffer<float>& dstBuf,
                                                                   int numCh,
                                                                   const float* src,
                                                                   const std::array<float, maxOutputChannels>& gA,
                                                                   const std::array<float, maxOutputChannels>& gB) noexcept
    {
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float ga = gA[(size_t) ch];
            const float gb = gB[(size_t) ch];
            if (ga == 0.0f && gb == 0.0f)
                continue;

            float* out = dstBuf.getWritePointer (ch, destOffset);
            if (ga == gb)
            {
                for (int i = 0; i < n; ++i)
                    out[i] += src[i] * ga;
            }
            else
            {
                for (int i = 0; i < n; ++i)
                    out[i] += src[i] * (ga + (gb - ga) * ((float) (gridOffset + i) * invGrid));
            }
        }
    };

    // Dedicated 5.1 BS.2051 System B re-render accumulation for live loudness QC (when active and not already 5.1)
    if (meter51Active && monitorMode != SpatialMonitorMode::surround51)
    {
        const auto g51StartL = objectGains (spStartL, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::surround51);
        const auto g51EndL   = objectGains (spEndL,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::surround51);
        accumulateStepped (meter51Rig, Surround::fiveOneChannels, inL, g51StartL, g51EndL);

        if (isStereo && inR != nullptr)
        {
            const auto g51StartR = objectGains (spStartR, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::surround51);
            const auto g51EndR   = objectGains (spEndR,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::surround51);
            accumulateStepped (meter51Rig, Surround::fiveOneChannels, inR, g51StartR, g51EndR);
        }
    }

    if (monitorMode == SpatialMonitorMode::binaural && bm == BinauralMode::off)
    {
        // Bypass binaural virtualization: straight stereo pan into dryBypassStereo
        const auto gStartL = objectGains (spStartL, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::stereo);
        const auto gEndL   = objectGains (spEndL,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::stereo);
        accumulateStepped (dryBypassStereo, 2, inL, gStartL, gEndL);

        if (isStereo && inR != nullptr)
        {
            const auto gStartR = objectGains (spStartR, panStart.size, panStart.size, panStart.size, SpatialMonitorMode::stereo);
            const auto gEndR   = objectGains (spEndR,   panEnd.size,   panEnd.size,   panEnd.size,   SpatialMonitorMode::stereo);
            accumulateStepped (dryBypassStereo, 2, inR, gStartR, gEndR);
        }
        return;
    }

    auto& dst = speakerRigs[(size_t) slot];
    const auto gStartL = objectGains (spStartL, panStart.size, panStart.size, panStart.size, monitorMode);
    const auto gEndL   = objectGains (spEndL,   panEnd.size,   panEnd.size,   panEnd.size,   monitorMode);
    accumulateStepped (dst, rigCh, inL, gStartL, gEndL);

    if (isStereo && inR != nullptr)
    {
        const auto gStartR = objectGains (spStartR, panStart.size, panStart.size, panStart.size, monitorMode);
        const auto gEndR   = objectGains (spEndR,   panEnd.size,   panEnd.size,   panEnd.size,   monitorMode);
        accumulateStepped (dst, rigCh, inR, gStartR, gEndR);
    }
}

void Engine::addObject (const float* inL, const float* inR, bool isStereo,
                        const SurroundPan& panStart, const SurroundPan& panEnd,
                        SpatialMonitorMode monitorMode, BinauralMode bm,
                        int numFrames, torq::uint32 trackId) noexcept
{
    addObjectStepped (inL, inR, isStereo, panStart, panEnd, monitorMode, bm,
                      0, numFrames, 0, torq::jmax (1, numFrames), trackId);
}

void Engine::finishBlock (torq::AudioBuffer<float>& dest, SpatialMonitorMode monitorMode,
                          int numFrames, Telemetry* telemetry) noexcept
{
    const int n = torq::jmin (numFrames, preparedBlockSize);
    const int outCh = spatialMonitorChannels (monitorMode);
    if (dest.getNumChannels() < outCh || n <= 0)
        return;

    // Accumulate all 4 bed rigs into the 5.1 QC meter bus when active
    if (meter51Active && monitorMode != SpatialMonitorMode::surround51)
    {
        for (int slot = 0; slot < 4; ++slot)
            mixBed712Into (bedRigs[(size_t) slot].getArrayOfReadPointers(),
                           meter51Rig.getArrayOfWritePointers(),
                           Surround::fiveOneChannels,
                           SpatialMonitorMode::surround51, n);
    }

    if (monitorMode == SpatialMonitorMode::binaural)
    {
        // Accumulate (NOT overwrite!) BinauralMode::off bed fold-down into dryBypassStereo
        // so BinauralMode::off dynamic objects accumulated in addObject() are preserved (BASE-003 / REN-001).
        Surround::foldDownAdd (bedRigs[0].getArrayOfReadPointers(), Surround::sevenOneTwoChannels,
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
        publishTelemetry (dest, monitorMode, n, telemetry, outCh);
}

void Engine::publishTelemetry (const torq::AudioBuffer<float>& postMasterBuf,
                               SpatialMonitorMode monitorMode,
                               int numFrames,
                               Telemetry* telemetry,
                               int hardwareChannels,
                               float masterStaticGain,
                               const float* masterGainCurve,
                               bool masterMuted,
                               bool masterInvertPolarity) noexcept
{
    if (telemetry == nullptr || numFrames <= 0)
        return;

    const int n = torq::jmin (numFrames, preparedBlockSize);
    const int outCh = spatialMonitorChannels (monitorMode);
    pendingTelemetry.activeChannels = outCh;
    pendingTelemetry.hardwareChannels = hardwareChannels;
    pendingTelemetry.monitorLayout = spatialMonitorLayout (monitorMode);

    const int availableCh = torq::jmin (outCh, postMasterBuf.getNumChannels());
    for (int ch = 0; ch < availableCh; ++ch)
    {
        const float* p = postMasterBuf.getReadPointer (ch);
        float chPeak = 0.0f;
        for (int i = 0; i < n; ++i)
            chPeak = torq::jmax (chPeak, std::abs (p[i]));
        pendingTelemetry.speakerPeaks[(size_t) ch] = chPeak;
    }

    // Measure live BS.1770-5 K-weighted 400 ms momentary loudness + oversampled true peak (dBTP)
    // on the 5.1 BS.2051 System B re-render post-master polarity/mute/fader (LOUD-001..006, SESS-006).
    if (monitorMode == SpatialMonitorMode::surround51 && postMasterBuf.getNumChannels() >= Surround::fiveOneChannels)
    {
        liveMeter51.processBlock (postMasterBuf.getArrayOfReadPointers(), Surround::fiveOneChannels, n);
    }
    else
    {
        if (! meter51Active)
        {
            // Fallback when beginBlock was called directly without collect51Meter=true:
            // fold the finished output buffer into meter51Rig as best available 5.1 feed.
            meter51Rig.clear (0, n);
            const int copyCh = torq::jmin (Surround::fiveOneChannels, postMasterBuf.getNumChannels());
            for (int ch = 0; ch < copyCh; ++ch)
                meter51Rig.copyFrom (ch, 0, postMasterBuf, ch, 0, n);
        }
        else
        {
            if (masterMuted)
            {
                meter51Rig.clear (0, n);
            }
            else
            {
                if (masterInvertPolarity)
                    for (int ch = 0; ch < Surround::fiveOneChannels; ++ch)
                        torq::FloatVectorOperations::negate (meter51Rig.getWritePointer (ch), meter51Rig.getReadPointer (ch), n);

                if (masterGainCurve != nullptr)
                    for (int ch = 0; ch < Surround::fiveOneChannels; ++ch)
                        torq::FloatVectorOperations::multiply (meter51Rig.getWritePointer (ch), masterGainCurve, n);
                else if (! torq::exactlyEqual (masterStaticGain, 1.0f))
                    meter51Rig.applyGain (0, n, masterStaticGain);
            }
        }
        liveMeter51.processBlock (meter51Rig.getArrayOfReadPointers(), Surround::fiveOneChannels, n);
    }

    pendingTelemetry.momentaryLufs = liveMeter51.getMomentaryLkfs();
    pendingTelemetry.truePeakDb = liveMeter51.getBlockTruePeakDb();
    telemetry->publish (pendingTelemetry);
}
}
