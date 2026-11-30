#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <type_traits>
#include <utility>

#if defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
 #include <xmmintrin.h>
 #define TQ_HAS_SSE 1
#else
 #define TQ_HAS_SSE 0
#endif

namespace tq
{
    inline constexpr double pi     = 3.14159265358979323846264338327950288;
    inline constexpr double twoPi  = 6.28318530717958647692528676655900577;
    inline constexpr double halfPi = 1.57079632679489661923132169163975144;
    inline constexpr double sqrt2  = 1.41421356237309504880168872420969808;

    template <typename T>
    [[nodiscard]] constexpr T min (T a, T b) noexcept { return b < a ? b : a; }

    template <typename T>
    [[nodiscard]] constexpr T max (T a, T b) noexcept { return a < b ? b : a; }

    template <typename T>
    [[nodiscard]] constexpr T clamp (T low, T high, T value) noexcept
    {
        return value < low ? low : (high < value ? high : value);
    }

    template <typename T, typename U = T>
    [[nodiscard]] constexpr bool isPositiveAndBelow (T value, U upperBound) noexcept
    {
        if constexpr (std::is_signed_v<T>)
            return value >= T (0) && static_cast<std::common_type_t<T, U>> (value) < static_cast<std::common_type_t<T, U>> (upperBound);
        else
            return static_cast<std::common_type_t<T, U>> (value) < static_cast<std::common_type_t<T, U>> (upperBound);
    }

    template <typename T, typename U = T>
    [[nodiscard]] constexpr bool isPositiveAndNotGreaterThan (T value, U upperBound) noexcept
    {
        if constexpr (std::is_signed_v<T>)
            return value >= T (0) && static_cast<std::common_type_t<T, U>> (value) <= static_cast<std::common_type_t<T, U>> (upperBound);
        else
            return static_cast<std::common_type_t<T, U>> (value) <= static_cast<std::common_type_t<T, U>> (upperBound);
    }

    template <typename T>
    [[nodiscard]] inline int roundToInt (T value) noexcept
    {
        return static_cast<int> (std::lround (value));
    }

    template <typename T>
    [[nodiscard]] constexpr bool exactlyEqual (T a, T b) noexcept
    {
        return a == b;
    }

    template <typename T>
    [[nodiscard]] inline bool approximatelyEqual (T a, T b, T tolerance = T (1e-6)) noexcept
    {
        return std::abs (a - b) <= tolerance;
    }

    template <typename T>
    [[nodiscard]] constexpr T square (T x) noexcept { return x * x; }

    template <typename T>
    [[nodiscard]] constexpr T degreesToRadians (T deg) noexcept { return deg * static_cast<T> (pi / 180.0); }

    template <typename T>
    [[nodiscard]] constexpr T radiansToDegrees (T rad) noexcept { return rad * static_cast<T> (180.0 / pi); }

    //==========================================================================
    // Decibel conversions
    namespace Decibels
    {
        inline constexpr float defaultMinusInfinityDb = -100.0f;

        template <typename T>
        [[nodiscard]] inline T decibelsToGain (T decibels, T minusInfinityDb = static_cast<T> (defaultMinusInfinityDb)) noexcept
        {
            return decibels > minusInfinityDb ? std::pow (static_cast<T> (10.0), decibels * static_cast<T> (0.05))
                                              : static_cast<T> (0.0);
        }

        template <typename T>
        [[nodiscard]] inline T gainToDecibels (T gain, T minusInfinityDb = static_cast<T> (defaultMinusInfinityDb)) noexcept
        {
            return gain > static_cast<T> (0.0) ? max (minusInfinityDb, static_cast<T> (20.0) * std::log10 (gain))
                                               : minusInfinityDb;
        }
    }

    //==========================================================================
    // Half-open or closed numeric range
    template <typename T>
    class Range
    {
    public:
        constexpr Range() noexcept = default;
        constexpr Range (T startPos, T endPos) noexcept : start (startPos), end (max (startPos, endPos)) {}

        [[nodiscard]] static constexpr Range withStartAndLength (T startPos, T length) noexcept
        {
            return { startPos, startPos + max (T (0), length) };
        }

        [[nodiscard]] static constexpr Range between (T a, T b) noexcept
        {
            return a <= b ? Range (a, b) : Range (b, a);
        }

        void setStart (T newStart) noexcept { start = newStart; if (end < start) end = start; }
        void setEnd (T newEnd) noexcept     { end = newEnd; if (start > end) start = end; }

        [[nodiscard]] constexpr T getStart() const noexcept   { return start; }
        [[nodiscard]] constexpr T getEnd() const noexcept     { return end; }
        [[nodiscard]] constexpr T getLength() const noexcept  { return end - start; }
        [[nodiscard]] constexpr bool isEmpty() const noexcept { return start == end; }
        [[nodiscard]] constexpr bool contains (T v) const noexcept { return v >= start && v < end; }
        [[nodiscard]] constexpr T clipValue (T v) const noexcept   { return clamp (start, end, v); }

        [[nodiscard]] constexpr Range getUnionWith (Range other) const noexcept
        {
            return { min (start, other.start), max (end, other.end) };
        }

        [[nodiscard]] constexpr Range getIntersectionWith (Range other) const noexcept
        {
            const T s = max (start, other.start);
            const T e = min (end, other.end);
            return { s, max (s, e) };
        }

        [[nodiscard]] constexpr bool intersects (Range other) const noexcept
        {
            return other.start < end && start < other.end;
        }

        [[nodiscard]] constexpr Range withLength (T newLength) const noexcept
        {
            return { start, start + max (T (0), newLength) };
        }
        [[nodiscard]] constexpr Range withStart (T newStart) const noexcept { return { newStart, max (newStart, end) }; }
        [[nodiscard]] constexpr Range withEnd (T newEnd) const noexcept     { return { min (start, newEnd), newEnd }; }
        [[nodiscard]] constexpr Range movedToStartAt (T newStart) const noexcept
        {
            return { newStart, newStart + getLength() };
        }
        [[nodiscard]] constexpr Range movedToEndAt (T newEnd) const noexcept
        {
            return { newEnd - getLength(), newEnd };
        }
        [[nodiscard]] constexpr Range operator+ (T shift) const noexcept { return { start + shift, end + shift }; }
        [[nodiscard]] constexpr Range operator- (T shift) const noexcept { return { start - shift, end - shift }; }
        [[nodiscard]] constexpr bool contains (Range other) const noexcept { return other.start >= start && other.end <= end; }

        constexpr bool operator== (const Range&) const noexcept = default;

    private:
        T start {};
        T end {};
    };

    //==========================================================================
    // Normalisable parameter range with optional skew and quantization interval
    template <typename T>
    class NormalisableRange
    {
    public:
        T start {};
        T end { static_cast<T> (1) };
        T interval {};
        T skew { static_cast<T> (1) };
        bool symmetricSkew = false;

        using ValueRemappingFunction = std::function<T (T rangeStart, T rangeEnd, T valueToRemap)>;

        NormalisableRange() noexcept = default;
        NormalisableRange (T rangeStart, T rangeEnd, T intervalValue = T (0), T skewFactor = T (1), bool symmetric = false) noexcept
            : start (rangeStart), end (rangeEnd), interval (intervalValue), skew (skewFactor), symmetricSkew (symmetric) {}
        NormalisableRange (T rangeStart, T rangeEnd,
                           ValueRemappingFunction convertFrom0To1Func,
                           ValueRemappingFunction convertTo0To1Func,
                           ValueRemappingFunction snapToLegalValueFunc = {})
            : start (rangeStart), end (rangeEnd),
              from01Fn (std::move (convertFrom0To1Func)),
              to01Fn (std::move (convertTo0To1Func)),
              snapFn (std::move (snapToLegalValueFunc)) {}

        [[nodiscard]] T convertTo0to1 (T v) const noexcept
        {
            if (to01Fn) return clamp (T (0), T (1), to01Fn (start, end, v));
            const T span = end - start;
            if (span <= T (0)) return T (0);
            const T proportion = clamp (T (0), T (1), (v - start) / span);
            if (skew == T (1)) return proportion;
            if (! symmetricSkew) return std::pow (proportion, skew);
            const T dist = static_cast<T> (2) * proportion - T (1);
            return (dist < T (0) ? -std::pow (-dist, skew) : std::pow (dist, skew)) * static_cast<T> (0.5) + static_cast<T> (0.5);
        }

        [[nodiscard]] T convertFrom0to1 (T proportion) const noexcept
        {
            const T p = clamp (T (0), T (1), proportion);
            if (from01Fn) return snapToLegalValue (from01Fn (start, end, p));
            if (p <= T (0)) return start;
            if (p >= T (1)) return end;
            T warped = p;
            if (skew != T (1))
            {
                if (! symmetricSkew)
                {
                    warped = std::exp (std::log (p) / skew);
                }
                else
                {
                    const T dist = static_cast<T> (2) * p - T (1);
                    warped = (dist < T (0) ? -std::exp (std::log (-dist) / skew)
                                           : (dist > T (0) ? std::exp (std::log (dist) / skew) : T (0)))
                             * static_cast<T> (0.5) + static_cast<T> (0.5);
                }
            }
            return snapToLegalValue (start + (end - start) * warped);
        }

        [[nodiscard]] T snapToLegalValue (T v) const noexcept
        {
            if (snapFn) return snapFn (start, end, v);
            if (interval > T (0))
                v = start + interval * std::floor ((v - start) / interval + static_cast<T> (0.5));
            return clamp (start, end, v);
        }

        void setSkewForCentre (T centrePointValue) noexcept
        {
            const T span = end - start;
            if (span > T (0) && centrePointValue > start && centrePointValue < end)
                skew = std::log (static_cast<T> (0.5)) / std::log ((centrePointValue - start) / span);
            symmetricSkew = false;
        }

        [[nodiscard]] constexpr Range<T> getRange() const noexcept { return { start, end }; }

    private:
        ValueRemappingFunction from01Fn;
        ValueRemappingFunction to01Fn;
        ValueRemappingFunction snapFn;
    };

    //==========================================================================
    // Endian-safe integer reads & writes
    namespace ByteOrder
    {
        [[nodiscard]] inline uint16_t readLE16 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8_t*> (src);
            return static_cast<uint16_t> (static_cast<uint16_t> (b[0]) | (static_cast<uint16_t> (b[1]) << 8));
        }

        [[nodiscard]] inline uint32_t readLE32 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8_t*> (src);
            return static_cast<uint32_t> (b[0])
                 | (static_cast<uint32_t> (b[1]) << 8)
                 | (static_cast<uint32_t> (b[2]) << 16)
                 | (static_cast<uint32_t> (b[3]) << 24);
        }

        [[nodiscard]] inline uint64_t readLE64 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8_t*> (src);
            return static_cast<uint64_t> (readLE32 (b)) | (static_cast<uint64_t> (readLE32 (b + 4)) << 32);
        }

        [[nodiscard]] inline uint16_t readBE16 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8_t*> (src);
            return static_cast<uint16_t> ((static_cast<uint16_t> (b[0]) << 8) | static_cast<uint16_t> (b[1]));
        }

        [[nodiscard]] inline uint32_t readBE32 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8_t*> (src);
            return (static_cast<uint32_t> (b[0]) << 24)
                 | (static_cast<uint32_t> (b[1]) << 16)
                 | (static_cast<uint32_t> (b[2]) << 8)
                 | static_cast<uint32_t> (b[3]);
        }

        inline void writeLE16 (void* dst, uint16_t v) noexcept
        {
            auto* b = static_cast<uint8_t*> (dst);
            b[0] = static_cast<uint8_t> (v & 0xffu);
            b[1] = static_cast<uint8_t> ((v >> 8) & 0xffu);
        }

        inline void writeLE32 (void* dst, uint32_t v) noexcept
        {
            auto* b = static_cast<uint8_t*> (dst);
            b[0] = static_cast<uint8_t> (v & 0xffu);
            b[1] = static_cast<uint8_t> ((v >> 8) & 0xffu);
            b[2] = static_cast<uint8_t> ((v >> 16) & 0xffu);
            b[3] = static_cast<uint8_t> ((v >> 24) & 0xffu);
        }

        inline void writeLE64 (void* dst, uint64_t v) noexcept
        {
            auto* b = static_cast<uint8_t*> (dst);
            for (int i = 0; i < 8; ++i)
                b[i] = static_cast<uint8_t> ((v >> (i * 8)) & 0xffu);
        }

        inline void writeBE16 (void* dst, uint16_t v) noexcept
        {
            auto* b = static_cast<uint8_t*> (dst);
            b[0] = static_cast<uint8_t> ((v >> 8) & 0xffu);
            b[1] = static_cast<uint8_t> (v & 0xffu);
        }

        inline void writeBE32 (void* dst, uint32_t v) noexcept
        {
            auto* b = static_cast<uint8_t*> (dst);
            b[0] = static_cast<uint8_t> ((v >> 24) & 0xffu);
            b[1] = static_cast<uint8_t> ((v >> 16) & 0xffu);
            b[2] = static_cast<uint8_t> ((v >> 8) & 0xffu);
            b[3] = static_cast<uint8_t> (v & 0xffu);
        }
    }

    //==========================================================================
    // Scoped FTZ/DAZ floating-point denormal suppression (ARM64 + x86_64)
    class ScopedNoDenormals
    {
    public:
        ScopedNoDenormals() noexcept
        {
           #if defined(__aarch64__) || defined(_M_ARM64)
            #if !defined(_MSC_VER)
            uint64_t val = 0;
            asm volatile ("mrs %0, fpcr" : "=r" (val));
            saved = val;
            val |= (1ull << 24);   // FZ (Flush-to-Zero)
            asm volatile ("msr fpcr, %0" : : "r" (val));
            #endif
           #elif TQ_HAS_SSE
            saved = _mm_getcsr();
            _mm_setcsr (saved | 0x8040u);   // FTZ (bit 15) + DAZ (bit 6)
           #endif
        }

        ~ScopedNoDenormals() noexcept
        {
           #if defined(__aarch64__) || defined(_M_ARM64)
            #if !defined(_MSC_VER)
            uint64_t val = saved;
            asm volatile ("msr fpcr, %0" : : "r" (val));
            #endif
           #elif TQ_HAS_SSE
            _mm_setcsr (saved);
           #endif
        }

        ScopedNoDenormals (const ScopedNoDenormals&) = delete;
        ScopedNoDenormals& operator= (const ScopedNoDenormals&) = delete;

    private:
       #if defined(__aarch64__) || defined(_M_ARM64)
        uint64_t saved = 0;
       #elif TQ_HAS_SSE
        unsigned int saved = 0;
       #endif
    };

    //==========================================================================
    // RAII scope exit guard
    template <typename Fn>
    class ScopeGuard
    {
    public:
        explicit ScopeGuard (Fn&& fn) noexcept : func (std::move (fn)) {}
        ~ScopeGuard() { if (active) func(); }
        void dismiss() noexcept { active = false; }

        ScopeGuard (const ScopeGuard&) = delete;
        ScopeGuard& operator= (const ScopeGuard&) = delete;

    private:
        Fn func;
        bool active = true;
    };

    template <typename Fn>
    [[nodiscard]] ScopeGuard<std::decay_t<Fn>> makeScopeGuard (Fn&& fn)
    {
        return ScopeGuard<std::decay_t<Fn>> (std::forward<Fn> (fn));
    }

    //==========================================================================
    // Deterministic xoshiro256** PRNG
    class Random
    {
    public:
        explicit Random (uint64_t seed = 0x9e3779b97f4a7c15ull) noexcept { reseed (seed); }

        void reseed (uint64_t seed) noexcept
        {
            auto splitMix = [&seed]() noexcept -> uint64_t {
                uint64_t z = (seed += 0x9e3779b97f4a7c15ull);
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                return z ^ (z >> 31);
            };
            s[0] = splitMix();
            s[1] = splitMix();
            s[2] = splitMix();
            s[3] = splitMix();
        }

        [[nodiscard]] uint64_t nextUint64() noexcept
        {
            const uint64_t result = std::rotl (s[1] * 5ull, 7) * 9ull;
            const uint64_t t = s[1] << 17;
            s[2] ^= s[0];
            s[3] ^= s[1];
            s[1] ^= s[2];
            s[0] ^= s[3];
            s[2] ^= t;
            s[3] = std::rotl (s[3], 45);
            return result;
        }

        [[nodiscard]] float nextFloat() noexcept
        {
            return static_cast<float> ((nextUint64() >> 40) * (1.0 / 16777216.0));
        }

        [[nodiscard]] double nextDouble() noexcept
        {
            return static_cast<double> (nextUint64() >> 11) * (1.0 / 9007199254740992.0);
        }

        [[nodiscard]] int nextInt (int upperExclusive) noexcept
        {
            return upperExclusive > 0 ? static_cast<int> (nextUint64() % static_cast<uint64_t> (upperExclusive)) : 0;
        }
        [[nodiscard]] int nextInt (Range<int> range) noexcept
        {
            const int span = range.getLength();
            return span <= 0 ? range.getStart() : (range.getStart() + nextInt (span));
        }

        [[nodiscard]] int nextInt() noexcept { return static_cast<int> (nextUint64()); }
        [[nodiscard]] int64_t nextInt64() noexcept { return static_cast<int64_t> (nextUint64()); }
        [[nodiscard]] bool nextBool() noexcept { return (nextUint64() & 1ull) != 0; }
        [[nodiscard]] static Random& getSystemRandom() noexcept { static Random sys (0x123456789abcdef0ull); return sys; }

    private:
        uint64_t s[4] {};
    };
}
