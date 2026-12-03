#include "tq/Fft.h"
#include "tq/Math.h"

#include <cmath>
#include <cstring>

#if defined(__APPLE__)
 #include <Accelerate/Accelerate.h>
 #include <cstdlib>
#endif

namespace tq
{
#if defined(__APPLE__)
namespace
{
struct AlignedSplitScratch
{
    float* realp = nullptr;
    float* imagp = nullptr;
    size_t capacity = 0;

    ~AlignedSplitScratch()
    {
        std::free (realp);
        std::free (imagp);
    }

    DSPSplitComplex ensure (size_t half)
    {
        if (capacity < half)
        {
            const size_t newCap = (half + 15u) & ~size_t (15u);
            void* r = nullptr;
            void* im = nullptr;
            if (posix_memalign (&r, 64, newCap * sizeof (float)) == 0
                && posix_memalign (&im, 64, newCap * sizeof (float)) == 0)
            {
                std::free (realp);
                std::free (imagp);
                realp = static_cast<float*> (r);
                imagp = static_cast<float*> (im);
                capacity = newCap;
            }
            else
            {
                std::free (r);
                std::free (im);
            }
        }
        return { realp, imagp };
    }
};
} // namespace
#endif
struct Fft::Impl
{
    int order = 0;
    int size = 1;

   #if defined(__APPLE__)
    FFTSetup vdspSetup = nullptr;
   #else
    std::vector<int> bitRev;
    std::vector<std::complex<float>> fwdTwiddles;
    std::vector<std::complex<float>> invTwiddles;
   #endif

    explicit Impl (int ord) : order (ord), size (1 << ord)
    {
       #if defined(__APPLE__)
        if (order > 0)
            vdspSetup = vDSP_create_fftsetup (static_cast<vDSP_Length> (order), kFFTRadix2);
       #else
        bitRev.resize (static_cast<size_t> (size));
        for (int i = 0; i < size; ++i)
        {
            int rev = 0;
            int x = i;
            for (int b = 0; b < order; ++b)
            {
                rev = (rev << 1) | (x & 1);
                x >>= 1;
            }
            bitRev[static_cast<size_t> (i)] = rev;
        }

        const int half = size >> 1;
        fwdTwiddles.resize (static_cast<size_t> (half));
        invTwiddles.resize (static_cast<size_t> (half));
        for (int k = 0; k < half; ++k)
        {
            const double angle = -twoPi * static_cast<double> (k) / static_cast<double> (size);
            const float c = static_cast<float> (std::cos (angle));
            const float s = static_cast<float> (std::sin (angle));
            fwdTwiddles[static_cast<size_t> (k)] = { c, s };
            invTwiddles[static_cast<size_t> (k)] = { c, -s };
        }
       #endif
    }

    ~Impl()
    {
       #if defined(__APPLE__)
        if (vdspSetup != nullptr) vDSP_destroy_fftsetup (vdspSetup);
       #endif
    }

    void transformComplex (const std::complex<float>* input, std::complex<float>* output, bool inverse) const
    {
        if (size <= 1)
        {
            if (size == 1 && input != output)
                output[0] = input[0];
            return;
        }

       #if defined(__APPLE__)
        const size_t n = static_cast<size_t> (size);
        if (input != output)
            std::memcpy (output, input, n * sizeof (std::complex<float>));

        auto* raw = reinterpret_cast<float*> (output);
        DSPSplitComplex split { raw, raw + 1 };
        vDSP_fft_zip (vdspSetup, &split, 2, static_cast<vDSP_Length> (order),
                      inverse ? kFFTDirection_Inverse : kFFTDirection_Forward);

        if (inverse)
        {
            const float scale = 1.0f / static_cast<float> (size);
            vDSP_vsmul (raw, 1, &scale, raw, 1, static_cast<vDSP_Length> (n * 2));
        }
       #else
        if (input != output)
            std::memcpy (output, input, static_cast<size_t> (size) * sizeof (std::complex<float>));

        for (int i = 0; i < size; ++i)
        {
            const int j = bitRev[static_cast<size_t> (i)];
            if (i < j)
                std::swap (output[i], output[j]);
        }

        const auto& twiddles = inverse ? invTwiddles : fwdTwiddles;

        for (int len = 2; len <= size; len <<= 1)
        {
            const int halfLen = len >> 1;
            const int step = size / len;

            for (int start = 0; start < size; start += len)
            {
                for (int k = 0; k < halfLen; ++k)
                {
                    const auto w = twiddles[static_cast<size_t> (k * step)];
                    const auto u = output[start + k];
                    const auto v = output[start + k + halfLen] * w;
                    output[start + k]           = u + v;
                    output[start + k + halfLen] = u - v;
                }
            }
        }

        if (inverse)
        {
            const float scale = 1.0f / static_cast<float> (size);
            for (int i = 0; i < size; ++i)
                output[i] *= scale;
        }
       #endif
    }
};

Fft::Fft (int order)
    : fftOrder (clamp (0, 22, order)),
      fftSize (1 << fftOrder),
      impl (std::make_unique<Impl> (fftOrder))
{
}

Fft::~Fft() = default;
Fft::Fft (Fft&&) noexcept = default;
Fft& Fft::operator= (Fft&&) noexcept = default;

void Fft::perform (const std::complex<float>* input, std::complex<float>* output, bool inverse) const
{
    impl->transformComplex (input, output, inverse);
}

void Fft::performRealOnlyForwardTransform (float* inout, bool onlyNonNegativeFrequencies) const
{
    if (fftSize <= 1)
    {
        if (fftSize == 1)
            inout[1] = 0.0f;
        return;
    }

   #if defined(__APPLE__)
    const size_t half = static_cast<size_t> (fftSize >> 1);
    thread_local AlignedSplitScratch scratch;
    DSPSplitComplex split = scratch.ensure (half);

    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (inout), 2, &split, 1, static_cast<vDSP_Length> (half));
    vDSP_fft_zrip (impl->vdspSetup, &split, 1, static_cast<vDSP_Length> (fftOrder), kFFTDirection_Forward);

    // vDSP_fft_zrip scales forward output by 2 and packs Nyquist real part into imagp[0].
    const float halfScale = 0.5f;
    vDSP_vsmul (split.realp, 1, &halfScale, split.realp, 1, static_cast<vDSP_Length> (half));
    vDSP_vsmul (split.imagp, 1, &halfScale, split.imagp, 1, static_cast<vDSP_Length> (half));

    inout[0] = split.realp[0];
    inout[1] = 0.0f;
    inout[fftSize]     = split.imagp[0];
    inout[fftSize + 1] = 0.0f;

    for (size_t k = 1; k < half; ++k)
    {
        inout[2 * k]     = split.realp[k];
        inout[2 * k + 1] = split.imagp[k];
    }

    if (! onlyNonNegativeFrequencies)
    {
        for (size_t k = 1; k < half; ++k)
        {
            const size_t mirror = static_cast<size_t> (fftSize) - k;
            inout[2 * mirror]     = split.realp[k];
            inout[2 * mirror + 1] = -split.imagp[k];
        }
    }
   #else
    thread_local std::vector<std::complex<float>> work;
    if (work.size() < static_cast<size_t> (fftSize))
        work.resize (static_cast<size_t> (fftSize));
    for (int i = 0; i < fftSize; ++i)
        work[static_cast<size_t> (i)] = { inout[i], 0.0f };

    impl->transformComplex (work.data(), work.data(), false);

    const int count = onlyNonNegativeFrequencies ? (fftSize / 2 + 1) : fftSize;
    for (int i = 0; i < count; ++i)
    {
        inout[2 * i]     = work[static_cast<size_t> (i)].real();
        inout[2 * i + 1] = work[static_cast<size_t> (i)].imag();
    }
   #endif
}

void Fft::performRealOnlyInverseTransform (float* inout) const
{
    if (fftSize <= 1)
        return;

   #if defined(__APPLE__)
    const size_t half = static_cast<size_t> (fftSize >> 1);
    thread_local AlignedSplitScratch scratch;
    DSPSplitComplex split = scratch.ensure (half);

    split.realp[0] = inout[0];
    split.imagp[0] = inout[fftSize];
    for (size_t k = 1; k < half; ++k)
    {
        split.realp[k] = inout[2 * k];
        split.imagp[k] = inout[2 * k + 1];
    }

    vDSP_fft_zrip (impl->vdspSetup, &split, 1, static_cast<vDSP_Length> (fftOrder), kFFTDirection_Inverse);

    // vDSP_fft_zrip inverse returns N * x[n] (after packing with factor 1/2 undo -> divide by N)
    const float scale = 1.0f / static_cast<float> (fftSize);
    vDSP_vsmul (split.realp, 1, &scale, split.realp, 1, static_cast<vDSP_Length> (half));
    vDSP_vsmul (split.imagp, 1, &scale, split.imagp, 1, static_cast<vDSP_Length> (half));

    vDSP_ztoc (&split, 1, reinterpret_cast<DSPComplex*> (inout), 2, static_cast<vDSP_Length> (half));
   #else
    thread_local std::vector<std::complex<float>> work;
    if (work.size() < static_cast<size_t> (fftSize))
        work.resize (static_cast<size_t> (fftSize));
    const int half = fftSize / 2;

    work[0] = { inout[0], inout[1] };
    for (int k = 1; k < half; ++k)
    {
        const std::complex<float> c (inout[2 * k], inout[2 * k + 1]);
        work[static_cast<size_t> (k)] = c;
        work[static_cast<size_t> (fftSize - k)] = std::conj (c);
    }
    if (half > 0)
        work[static_cast<size_t> (half)] = { inout[2 * half], inout[2 * half + 1] };

    impl->transformComplex (work.data(), work.data(), true);

    for (int i = 0; i < fftSize; ++i)
        inout[i] = work[static_cast<size_t> (i)].real();
   #endif
}

void Fft::performFrequencyOnlyForwardTransform (float* inout, bool onlyNonNegativeFrequencies) const
{
    if (fftSize <= 1)
    {
        if (fftSize == 1) inout[0] = std::abs (inout[0]);
        return;
    }

   #if defined(__APPLE__)
    const size_t half = static_cast<size_t> (fftSize >> 1);
    thread_local AlignedSplitScratch scratch;
    DSPSplitComplex split = scratch.ensure (half);

    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (inout), 2, &split, 1, static_cast<vDSP_Length> (half));
    vDSP_fft_zrip (impl->vdspSetup, &split, 1, static_cast<vDSP_Length> (fftOrder), kFFTDirection_Forward);

    const float halfScale = 0.5f;
    vDSP_vsmul (split.realp, 1, &halfScale, split.realp, 1, static_cast<vDSP_Length> (half));
    vDSP_vsmul (split.imagp, 1, &halfScale, split.imagp, 1, static_cast<vDSP_Length> (half));

    const float dc = std::abs (split.realp[0]);
    const float nyq = std::abs (split.imagp[0]);
    inout[0] = dc;
    if (half > 1)
    {
        DSPSplitComplex inner { split.realp + 1, split.imagp + 1 };
        vDSP_zvabs (&inner, 1, inout + 1, 1, static_cast<vDSP_Length> (half - 1));
    }
    inout[half] = nyq;
    if (! onlyNonNegativeFrequencies)
    {
        for (size_t k = 1; k < half; ++k)
            inout[static_cast<size_t> (fftSize) - k] = inout[k];
    }
   #else
    performRealOnlyForwardTransform (inout, onlyNonNegativeFrequencies);
    const int count = onlyNonNegativeFrequencies ? (fftSize / 2 + 1) : fftSize;
    for (int i = 0; i < count; ++i)
    {
        const float re = inout[2 * i];
        const float im = inout[2 * i + 1];
        inout[i] = std::sqrt (re * re + im * im);
    }
   #endif
}

//==============================================================================
void fillWindow (float* dest, size_t size, WindowMethod method, bool normalize) noexcept
{
    if (size == 0)
        return;

    if (size == 1)
    {
        dest[0] = 1.0f;
        return;
    }

    const double denom = static_cast<double> (size - 1);
    double sum = 0.0;

    for (size_t i = 0; i < size; ++i)
    {
        const double x = static_cast<double> (i) / denom;
        double w = 1.0;

        switch (method)
        {
            case WindowMethod::rectangular:
                w = 1.0;
                break;
            case WindowMethod::triangular:
                w = 1.0 - std::abs (2.0 * x - 1.0);
                break;
            case WindowMethod::hann:
                w = 0.5 * (1.0 - std::cos (twoPi * x));
                break;
            case WindowMethod::hamming:
                w = 0.54 - 0.46 * std::cos (twoPi * x);
                break;
            case WindowMethod::blackman:
                w = 0.42 - 0.5 * std::cos (twoPi * x) + 0.08 * std::cos (2.0 * twoPi * x);
                break;
            case WindowMethod::blackmanHarris:
                w = 0.35875
                  - 0.48829 * std::cos (twoPi * x)
                  + 0.14128 * std::cos (2.0 * twoPi * x)
                  - 0.01168 * std::cos (3.0 * twoPi * x);
                break;
            case WindowMethod::flatTop:
                w = 0.21557895
                  - 0.41663158 * std::cos (twoPi * x)
                  + 0.277263158 * std::cos (2.0 * twoPi * x)
                  - 0.083578947 * std::cos (3.0 * twoPi * x)
                  + 0.006947368 * std::cos (4.0 * twoPi * x);
                break;
        }

        dest[i] = static_cast<float> (w);
        sum += w;
    }

    if (normalize && sum > 0.0)
    {
        // Normalize RMS / coherent gain to match standard spectral scaling (mean = 1.0)
        const float factor = static_cast<float> (static_cast<double> (size) / sum);
        for (size_t i = 0; i < size; ++i)
            dest[i] *= factor;
    }
}

void multiplyWithWindow (float* data, size_t size, const float* window) noexcept
{
    for (size_t i = 0; i < size; ++i)
        data[i] *= window[i];
}

//==============================================================================
// RBJ Audio EQ Cookbook biquad formulas
double BiquadCoefficients::magnitudeForFrequency (double frequencyHz, double sampleRate) const noexcept
{
    if (sampleRate <= 0.0)
        return 1.0;

    const double w = twoPi * clamp (0.0, sampleRate * 0.5, frequencyHz) / sampleRate;
    const std::complex<double> z1 = std::polar (1.0, -w);
    const std::complex<double> z2 = z1 * z1;

    const auto num = b0 + b1 * z1 + b2 * z2;
    const auto den = 1.0 + a1 * z1 + a2 * z2;
    return std::abs (num) / max (1e-18, std::abs (den));
}

namespace
{
    BiquadCoefficients normalizeBiquad (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
    {
        const double inv = 1.0 / a0;
        return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
    }
}

BiquadCoefficients BiquadCoefficients::makeLowPass (double sampleRate, double frequencyHz, double q) noexcept
{
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad ((1.0 - cosW) * 0.5, 1.0 - cosW, (1.0 - cosW) * 0.5,
                            1.0 + alpha, -2.0 * cosW, 1.0 - alpha);
}

BiquadCoefficients BiquadCoefficients::makeHighPass (double sampleRate, double frequencyHz, double q) noexcept
{
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad ((1.0 + cosW) * 0.5, -(1.0 + cosW), (1.0 + cosW) * 0.5,
                            1.0 + alpha, -2.0 * cosW, 1.0 - alpha);
}

BiquadCoefficients BiquadCoefficients::makeBandPass (double sampleRate, double frequencyHz, double q) noexcept
{
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad (alpha, 0.0, -alpha,
                            1.0 + alpha, -2.0 * cosW, 1.0 - alpha);
}

BiquadCoefficients BiquadCoefficients::makeNotch (double sampleRate, double frequencyHz, double q) noexcept
{
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad (1.0, -2.0 * cosW, 1.0,
                            1.0 + alpha, -2.0 * cosW, 1.0 - alpha);
}

BiquadCoefficients BiquadCoefficients::makeAllPass (double sampleRate, double frequencyHz, double q) noexcept
{
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad (1.0 - alpha, -2.0 * cosW, 1.0 + alpha,
                            1.0 + alpha, -2.0 * cosW, 1.0 - alpha);
}

BiquadCoefficients BiquadCoefficients::makePeakFilter (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept
{
    const double A = std::sqrt (max (1e-6, gainFactor));
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    return normalizeBiquad (1.0 + alpha * A, -2.0 * cosW, 1.0 - alpha * A,
                            1.0 + alpha / A, -2.0 * cosW, 1.0 - alpha / A);
}

BiquadCoefficients BiquadCoefficients::makeLowShelf (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept
{
    const double A = std::sqrt (max (1e-6, gainFactor));
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

    return normalizeBiquad (A * ((A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha),
                            2.0 * A * ((A - 1.0) - (A + 1.0) * cosW),
                            A * ((A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha),
                            (A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha,
                            -2.0 * ((A - 1.0) + (A + 1.0) * cosW),
                            (A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha);
}

BiquadCoefficients BiquadCoefficients::makeHighShelf (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept
{
    const double A = std::sqrt (max (1e-6, gainFactor));
    const double w0 = twoPi * clamp (1.0, sampleRate * 0.499, frequencyHz) / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2.0 * max (1e-4, q));
    const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

    return normalizeBiquad (A * ((A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha),
                            -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW),
                            A * ((A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha),
                            (A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha,
                            2.0 * ((A - 1.0) - (A + 1.0) * cosW),
                            (A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha);
}
}
