#pragma once

#include "tq/Math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__aarch64__) || defined(_M_ARM64)
 #include <arm_neon.h>
 #define TQ_HAS_NEON 1
#else
 #define TQ_HAS_NEON 0
#endif

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
 #include <emmintrin.h>
 #define TQ_HAS_SSE2 1
#else
 #define TQ_HAS_SSE2 0
#endif

namespace tq
{
    /** Clean-room SIMD vector operations (ARM64 NEON, x86_64 SSE2, and exact scalar fallback). */
    namespace Simd
    {
        inline void clear (float* dst, size_t n) noexcept
        {
            if (n > 0) std::memset (dst, 0, n * sizeof (float));
        }

        inline void copy (float* dst, const float* src, size_t n) noexcept
        {
            if (n > 0) std::memcpy (dst, src, n * sizeof (float));
        }

        inline void fill (float* dst, float val, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            const float32x4_t v = vdupq_n_f32 (val);
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, v);
           #elif TQ_HAS_SSE2
            const __m128 v = _mm_set1_ps (val);
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, v);
           #endif
            for (; i < n; ++i)
                dst[i] = val;
        }

        inline void add (float* dst, const float* src, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vaddq_f32 (vld1q_f32 (dst + i), vld1q_f32 (src + i)));
           #elif TQ_HAS_SSE2
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_add_ps (_mm_loadu_ps (dst + i), _mm_loadu_ps (src + i)));
           #endif
            for (; i < n; ++i)
                dst[i] += src[i];
        }

        inline void addWithMultiply (float* dst, const float* src, float gain, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            const float32x4_t g = vdupq_n_f32 (gain);
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vfmaq_f32 (vld1q_f32 (dst + i), vld1q_f32 (src + i), g));
            for (; i < n; ++i)
                dst[i] = std::fmaf (src[i], gain, dst[i]);
           #elif TQ_HAS_SSE2
            const __m128 g = _mm_set1_ps (gain);
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_add_ps (_mm_loadu_ps (dst + i), _mm_mul_ps (_mm_loadu_ps (src + i), g)));
            for (; i < n; ++i)
                dst[i] += src[i] * gain;
           #else
            for (; i < n; ++i)
                dst[i] += src[i] * gain;
           #endif
        }

        inline void multiply (float* dst, float gain, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            const float32x4_t g = vdupq_n_f32 (gain);
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vmulq_f32 (vld1q_f32 (dst + i), g));
           #elif TQ_HAS_SSE2
            const __m128 g = _mm_set1_ps (gain);
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_mul_ps (_mm_loadu_ps (dst + i), g));
           #endif
            for (; i < n; ++i)
                dst[i] *= gain;
        }

        inline void multiply (float* dst, const float* src, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vmulq_f32 (vld1q_f32 (dst + i), vld1q_f32 (src + i)));
           #elif TQ_HAS_SSE2
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_mul_ps (_mm_loadu_ps (dst + i), _mm_loadu_ps (src + i)));
           #endif
            for (; i < n; ++i)
                dst[i] *= src[i];
        }

        inline void copyWithMultiply (float* dst, const float* src, float gain, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            const float32x4_t g = vdupq_n_f32 (gain);
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vmulq_f32 (vld1q_f32 (src + i), g));
           #elif TQ_HAS_SSE2
            const __m128 g = _mm_set1_ps (gain);
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_mul_ps (_mm_loadu_ps (src + i), g));
           #endif
            for (; i < n; ++i)
                dst[i] = src[i] * gain;
        }

        inline void clip (float* dst, const float* src, float low, float high, size_t n) noexcept
        {
            size_t i = 0;
           #if TQ_HAS_NEON
            const float32x4_t lo = vdupq_n_f32 (low);
            const float32x4_t hi = vdupq_n_f32 (high);
            for (; i + 4 <= n; i += 4)
                vst1q_f32 (dst + i, vminq_f32 (hi, vmaxq_f32 (lo, vld1q_f32 (src + i))));
           #elif TQ_HAS_SSE2
            const __m128 lo = _mm_set1_ps (low);
            const __m128 hi = _mm_set1_ps (high);
            for (; i + 4 <= n; i += 4)
                _mm_storeu_ps (dst + i, _mm_min_ps (hi, _mm_max_ps (lo, _mm_loadu_ps (src + i))));
           #endif
            for (; i < n; ++i)
                dst[i] = clamp (low, high, src[i]);
        }

        [[nodiscard]] inline float findMaximumAbs (const float* src, size_t n) noexcept
        {
            float peak = 0.0f;
            for (size_t i = 0; i < n; ++i)
                peak = max (peak, std::abs (src[i]));
            return peak;
        }
    }

    //==========================================================================
    /** Clean-room multi-channel planar audio buffer (owns storage or wraps external channel pointers). */
    template <typename SampleType = float>
    class AudioBuffer
    {
    public:
        AudioBuffer() = default;

        AudioBuffer (int numChannelsToAllocate, int numSamplesToAllocate)
        {
            setSize (numChannelsToAllocate, numSamplesToAllocate, false, true, false);
        }

        AudioBuffer (SampleType* const* externalChannels, int numChannelsToUse, int numSamplesToUse)
            : numChannels (max (0, numChannelsToUse)),
              numSamples (max (0, numSamplesToUse)),
              ownsMemory (false)
        {
            channels.assign (externalChannels, externalChannels + numChannels);
        }

        AudioBuffer (SampleType* const* externalChannels, int numChannelsToUse, int startSampleOffset, int numSamplesToUse)
            : numChannels (max (0, numChannelsToUse)),
              numSamples (max (0, numSamplesToUse)),
              ownsMemory (false)
        {
            channels.resize (static_cast<size_t> (numChannels));
            for (int c = 0; c < numChannels; ++c)
                channels[static_cast<size_t> (c)] = externalChannels[c] ? (externalChannels[c] + startSampleOffset) : nullptr;
        }

        AudioBuffer (const AudioBuffer& other)
        {
            setSize (other.numChannels, other.numSamples, false, false, false);
            for (int ch = 0; ch < numChannels; ++ch)
                if (numSamples > 0)
                    std::memcpy (channels[static_cast<size_t> (ch)], other.channels[static_cast<size_t> (ch)],
                                 static_cast<size_t> (numSamples) * sizeof (SampleType));
        }

        AudioBuffer& operator= (const AudioBuffer& other)
        {
            if (this == &other) return *this;
            setSize (other.numChannels, other.numSamples, false, false, false);
            for (int ch = 0; ch < numChannels; ++ch)
                if (numSamples > 0)
                    std::memcpy (channels[static_cast<size_t> (ch)], other.channels[static_cast<size_t> (ch)],
                                 static_cast<size_t> (numSamples) * sizeof (SampleType));
            return *this;
        }

        AudioBuffer (AudioBuffer&& other) noexcept = default;
        AudioBuffer& operator= (AudioBuffer&& other) noexcept = default;

        void setSize (int newNumChannels, int newNumSamples,
                      bool keepExistingContent = false,
                      bool clearExtraSpace = false,
                      bool avoidReallocating = false)
        {
            newNumChannels = max (0, newNumChannels);
            newNumSamples  = max (0, newNumSamples);

            const size_t needed = static_cast<size_t> (newNumChannels) * static_cast<size_t> (newNumSamples);
            if (avoidReallocating && ownsMemory && needed <= storage.size()
                && newNumChannels == numChannels && newNumSamples <= numSamples)
            {
                numSamples = newNumSamples;
                return;
            }

            std::vector<SampleType> newStorage (needed, SampleType (0));
            if (keepExistingContent && numChannels > 0 && numSamples > 0)
            {
                const int copyCh = min (numChannels, newNumChannels);
                const int copyN  = min (numSamples, newNumSamples);
                for (int ch = 0; ch < copyCh; ++ch)
                    std::memcpy (newStorage.data() + static_cast<size_t> (ch) * static_cast<size_t> (newNumSamples),
                                 channels[static_cast<size_t> (ch)],
                                 static_cast<size_t> (copyN) * sizeof (SampleType));
            }
            else if (! clearExtraSpace && ! keepExistingContent)
            {
                // Already zero-initialized for safety
            }

            storage = std::move (newStorage);
            ownsMemory = true;
            numChannels = newNumChannels;
            numSamples = newNumSamples;
            channels.resize (static_cast<size_t> (numChannels));
            for (int ch = 0; ch < numChannels; ++ch)
                channels[static_cast<size_t> (ch)] = storage.data() + static_cast<size_t> (ch) * static_cast<size_t> (numSamples);
        }

        [[nodiscard]] int getNumChannels() const noexcept { return numChannels; }
        [[nodiscard]] int getNumSamples() const noexcept  { return numSamples; }

        [[nodiscard]] const SampleType* getReadPointer (int ch, int sampleOffset = 0) const noexcept
        {
            return channels[static_cast<size_t> (ch)] + sampleOffset;
        }

        [[nodiscard]] SampleType* getWritePointer (int ch, int sampleOffset = 0) noexcept
        {
            return channels[static_cast<size_t> (ch)] + sampleOffset;
        }

        [[nodiscard]] SampleType* const* getArrayOfWritePointers() noexcept             { return channels.data(); }
        [[nodiscard]] const SampleType* const* getArrayOfReadPointers() const noexcept  { return channels.data(); }

        [[nodiscard]] SampleType getSample (int ch, int idx) const noexcept             { return channels[static_cast<size_t> (ch)][idx]; }
        void setSample (int ch, int idx, SampleType v) noexcept                         { channels[static_cast<size_t> (ch)][idx] = v; }
        void addSample (int ch, int idx, SampleType delta) noexcept                     { channels[static_cast<size_t> (ch)][idx] += delta; }

        void clear() noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch)
                clear (ch, 0, numSamples);
        }

        void clear (int ch, int startSample, int count) noexcept
        {
            if (isPositiveAndBelow (ch, numChannels) && count > 0)
                std::memset (channels[static_cast<size_t> (ch)] + startSample, 0,
                             static_cast<size_t> (count) * sizeof (SampleType));
        }

        void clear (int startSample, int count) noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch)
                clear (ch, startSample, count);
        }

        void copyFrom (int dstCh, int dstStart, const SampleType* src, int count) noexcept
        {
            if (count > 0)
                std::memcpy (channels[static_cast<size_t> (dstCh)] + dstStart, src,
                             static_cast<size_t> (count) * sizeof (SampleType));
        }

        void copyFrom (int dstCh, int dstStart, const AudioBuffer& src, int srcCh, int srcStart, int count) noexcept
        {
            if (count > 0 && isPositiveAndBelow (dstCh, numChannels) && isPositiveAndBelow (srcCh, src.numChannels))
                std::memmove (channels[static_cast<size_t> (dstCh)] + dstStart,
                              src.getReadPointer (srcCh, srcStart),
                              static_cast<size_t> (count) * sizeof (SampleType));
        }

        void copyFrom (int dstCh, int dstStart, const SampleType* src, int count, SampleType gain) noexcept
        {
            if (count <= 0) return;
            SampleType* dst = channels[static_cast<size_t> (dstCh)] + dstStart;
            for (int i = 0; i < count; ++i) dst[i] = src[i] * gain;
        }

        void copyFromWithRamp (int dstCh, int dstStart, const SampleType* src, int count, SampleType startGain, SampleType endGain) noexcept
        {
            if (count <= 0) return;
            SampleType* dst = channels[static_cast<size_t> (dstCh)] + dstStart;
            const SampleType increment = (endGain - startGain) / static_cast<SampleType> (count);
            for (int i = 0; i < count; ++i)
            {
                dst[i] = src[i] * startGain;
                startGain += increment;
            }
        }

        void addFrom (int dstCh, int dstStart, const SampleType* src, int count, SampleType gain = SampleType (1)) noexcept
        {
            if (count <= 0) return;
            SampleType* dst = channels[static_cast<size_t> (dstCh)] + dstStart;
            if constexpr (std::is_same_v<SampleType, float>)
            {
                if (gain == 1.0f) Simd::add (dst, src, static_cast<size_t> (count));
                else              Simd::addWithMultiply (dst, src, gain, static_cast<size_t> (count));
            }
            else
            {
                for (int i = 0; i < count; ++i)
                    dst[i] += src[i] * gain;
            }
        }

        void addFrom (int dstCh, int dstStart, const AudioBuffer& src, int srcCh, int srcStart, int count, SampleType gain = SampleType (1)) noexcept
        {
            if (count > 0 && isPositiveAndBelow (dstCh, numChannels) && isPositiveAndBelow (srcCh, src.numChannels))
                addFrom (dstCh, dstStart, src.getReadPointer (srcCh, srcStart), count, gain);
        }

        void addFromWithRamp (int dstCh, int dstStart, const SampleType* src, int count, SampleType startGain, SampleType endGain) noexcept
        {
            if (count <= 0) return;
            SampleType* dst = channels[static_cast<size_t> (dstCh)] + dstStart;
            const SampleType increment = (endGain - startGain) / static_cast<SampleType> (count);
            for (int i = 0; i < count; ++i)
            {
                dst[i] += src[i] * startGain;
                startGain += increment;
            }
        }

        void applyGainRamp (int ch, int startSample, int count, SampleType startGain, SampleType endGain) noexcept
        {
            if (count <= 0 || ! isPositiveAndBelow (ch, numChannels)) return;
            SampleType* dst = channels[static_cast<size_t> (ch)] + startSample;
            const SampleType increment = (endGain - startGain) / static_cast<SampleType> (count);
            for (int i = 0; i < count; ++i)
            {
                dst[i] *= startGain;
                startGain += increment;
            }
        }

        void applyGainRamp (int startSample, int count, SampleType startGain, SampleType endGain) noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch)
                applyGainRamp (ch, startSample, count, startGain, endGain);
        }

        [[nodiscard]] SampleType getMagnitude (int ch, int startSample, int count) const noexcept
        {
            if (count <= 0 || ! isPositiveAndBelow (ch, numChannels)) return SampleType (0);
            const SampleType* p = channels[static_cast<size_t> (ch)] + startSample;
            SampleType peak = SampleType (0);
            for (int i = 0; i < count; ++i) peak = max (peak, static_cast<SampleType> (std::abs (p[i])));
            return peak;
        }

        [[nodiscard]] SampleType getMagnitude (int startSample, int count) const noexcept
        {
            SampleType peak = SampleType (0);
            for (int ch = 0; ch < numChannels; ++ch) peak = max (peak, getMagnitude (ch, startSample, count));
            return peak;
        }

        [[nodiscard]] SampleType getRMSLevel (int ch, int startSample, int count) const noexcept
        {
            if (count <= 0 || ! isPositiveAndBelow (ch, numChannels)) return SampleType (0);
            const SampleType* p = channels[static_cast<size_t> (ch)] + startSample;
            double sum = 0.0;
            for (int i = 0; i < count; ++i) sum += static_cast<double> (p[i]) * static_cast<double> (p[i]);
            return static_cast<SampleType> (std::sqrt (sum / static_cast<double> (count)));
        }

        [[nodiscard]] Range<SampleType> findMinMax (int ch, int startSample, int count) const noexcept
        {
            if (count <= 0 || ! isPositiveAndBelow (ch, numChannels)) return {};
            const SampleType* p = channels[static_cast<size_t> (ch)] + startSample;
            SampleType lo = p[0], hi = p[0];
            for (int i = 1; i < count; ++i) { if (p[i] < lo) lo = p[i]; if (p[i] > hi) hi = p[i]; }
            return { lo, hi };
        }

        void makeCopyOf (const AudioBuffer& other, bool avoidReallocating = false)
        {
            setSize (other.numChannels, other.numSamples, false, false, avoidReallocating);
            for (int ch = 0; ch < numChannels; ++ch)
                copyFrom (ch, 0, other.getReadPointer (ch), numSamples);
        }

        void reverse (int ch, int startSample, int count) noexcept
        {
            if (count <= 1 || ! isPositiveAndBelow (ch, numChannels)) return;
            SampleType* p = channels[static_cast<size_t> (ch)] + startSample;
            std::reverse (p, p + count);
        }

        void reverse (int startSample, int count) noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch) reverse (ch, startSample, count);
        }

        void applyGain (int ch, int startSample, int count, SampleType gain) noexcept
        {
            if (count <= 0) return;
            SampleType* dst = channels[static_cast<size_t> (ch)] + startSample;
            if constexpr (std::is_same_v<SampleType, float>)
                Simd::multiply (dst, gain, static_cast<size_t> (count));
            else
                for (int i = 0; i < count; ++i) dst[i] *= gain;
        }

        void applyGain (SampleType gain) noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch)
                applyGain (ch, 0, numSamples, gain);
        }

        void applyGain (int startSample, int count, SampleType gain) noexcept
        {
            for (int ch = 0; ch < numChannels; ++ch)
                applyGain (ch, startSample, count, gain);
        }

    private:
        int numChannels = 0;
        int numSamples = 0;
        bool ownsMemory = true;
        std::vector<SampleType> storage;
        std::vector<SampleType*> channels;
    };
}
