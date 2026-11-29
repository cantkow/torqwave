#pragma once

#include <array>
#include <complex>
#include <cstddef>
#include <memory>
#include <vector>

namespace tq
{
    /** Clean-room power-of-2 FFT (complex, real-only, and magnitude transforms).
        Uses Apple's OS-native Accelerate/vDSP on macOS and clean-room Cooley-Tukey elsewhere.
        Thread-safe for concurrent const calls. */
    class Fft
    {
    public:
        explicit Fft (int order);
        ~Fft();

        Fft (const Fft&) = delete;
        Fft& operator= (const Fft&) = delete;
        Fft (Fft&&) noexcept;
        Fft& operator= (Fft&&) noexcept;

        [[nodiscard]] int getOrder() const noexcept { return fftOrder; }
        [[nodiscard]] int getSize() const noexcept  { return fftSize; }

        /** Complex-to-complex FFT. Forward is unscaled; inverse scales by 1/N. */
        void perform (const std::complex<float>* input, std::complex<float>* output, bool inverse) const;

        /** Real-only forward FFT in-place on a buffer of at least 2 * getSize() floats.
            Input: real samples in [0..N-1].
            Output: interleaved complex pairs [re0, im0, re1, im1, ...]. */
        void performRealOnlyForwardTransform (float* inout, bool onlyNonNegativeFrequencies = false) const;

        /** Real-only inverse FFT in-place on a buffer of at least 2 * getSize() floats.
            Input: interleaved complex pairs [re0, im0, ..., re_{N/2}, im_{N/2}] (Hermitian symmetry assumed).
            Output: real time-domain samples in [0..N-1] (scaled by 1/N). */
        void performRealOnlyInverseTransform (float* inout) const;

        /** Real-only forward magnitude spectrum in-place on a buffer of at least 2 * getSize() floats.
            Output: magnitudes |X[k]| stored in [0..N-1] (or [0..N/2] when onlyNonNegativeFrequencies is true). */
        void performFrequencyOnlyForwardTransform (float* inout, bool onlyNonNegativeFrequencies = false) const;

    private:
        struct Impl;
        int fftOrder = 0;
        int fftSize = 1;
        std::unique_ptr<Impl> impl;
    };

    //==========================================================================
    /** Clean-room windowing functions. */
    enum class WindowMethod
    {
        rectangular,
        triangular,
        hann,
        hamming,
        blackman,
        blackmanHarris,
        flatTop
    };

    void fillWindow (float* dest, size_t size, WindowMethod method, bool normalize = true) noexcept;
    void multiplyWithWindow (float* data, size_t size, const float* window) noexcept;

    class Window
    {
    public:
        Window (size_t size, WindowMethod method, bool normalize = true)
            : table (size)
        {
            fillWindow (table.data(), table.size(), method, normalize);
        }

        void multiplyWithWindowingTable (float* data, size_t size) const noexcept
        {
            const size_t n = size < table.size() ? size : table.size();
            multiplyWithWindow (data, n, table.data());
        }

        [[nodiscard]] const float* data() const noexcept { return table.data(); }
        [[nodiscard]] size_t size() const noexcept       { return table.size(); }

    private:
        std::vector<float> table;
    };

    //==========================================================================
    /** Clean-room normalized biquad IIR filter coefficients (Direct Form I/II, a0 = 1). */
    struct BiquadCoefficients
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;

        [[nodiscard]] double magnitudeForFrequency (double frequencyHz, double sampleRate) const noexcept;

        [[nodiscard]] static BiquadCoefficients makeLowPass (double sampleRate, double frequencyHz, double q = 0.7071067811865476) noexcept;
        [[nodiscard]] static BiquadCoefficients makeHighPass (double sampleRate, double frequencyHz, double q = 0.7071067811865476) noexcept;
        [[nodiscard]] static BiquadCoefficients makeBandPass (double sampleRate, double frequencyHz, double q = 0.7071067811865476) noexcept;
        [[nodiscard]] static BiquadCoefficients makeNotch (double sampleRate, double frequencyHz, double q = 0.7071067811865476) noexcept;
        [[nodiscard]] static BiquadCoefficients makeAllPass (double sampleRate, double frequencyHz, double q = 0.7071067811865476) noexcept;
        [[nodiscard]] static BiquadCoefficients makePeakFilter (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept;
        [[nodiscard]] static BiquadCoefficients makeLowShelf (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept;
        [[nodiscard]] static BiquadCoefficients makeHighShelf (double sampleRate, double frequencyHz, double q, double gainFactor) noexcept;
    };
}
