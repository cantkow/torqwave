#pragma once

// Clean-room TorqCore Application Framework - Core Primitives, Containers, String, var, JSON.
// Zero third-party libraries, zero external framework dependencies.

#include "tq/CoreTypes.h"
#include "tq/Deflate.h"
#include "tq/Json.h"
#include "tq/Math.h"
#include "tq/WireFormat.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <sstream>
#include <stack>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#if defined(_MSC_VER)
 #include <cstddef>
 using ssize_t = std::ptrdiff_t;
#endif

#if defined(__APPLE__)
 #include <TargetConditionals.h>
 #if TARGET_OS_IPHONE
  #define TORQ_IOS 1
  #define TORQ_MAC 0
 #else
  #define TORQ_IOS 0
  #define TORQ_MAC 1
 #endif
 #define TORQ_APPLE 1
 #define TORQ_WINDOWS 0
 #define TORQ_LINUX 0
#elif defined(_WIN32)
 #define TORQ_IOS 0
 #define TORQ_MAC 0
 #define TORQ_APPLE 0
 #define TORQ_WINDOWS 1
 #define TORQ_LINUX 0
#else
 #define TORQ_IOS 0
 #define TORQ_MAC 0
 #define TORQ_APPLE 0
 #define TORQ_WINDOWS 0
 #define TORQ_LINUX 1
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
 #define TORQ_ARM 1
#else
 #define TORQ_ARM 0
#endif

#if !defined(NDEBUG)
 #define TORQ_DEBUG 1
#else
 #define TORQ_DEBUG 0
#endif

#ifndef TORQ_PLUGINHOST_LV2
 #if TORQ_WINDOWS || TORQ_IOS
  #define TORQ_PLUGINHOST_LV2 0
 #else
  #define TORQ_PLUGINHOST_LV2 1
 #endif
#endif

#ifndef TORQ_APPLICATION_NAME_STRING
 #define TORQ_APPLICATION_NAME_STRING "Torqwave"
#endif

#ifndef TORQ_APPLICATION_VERSION_STRING
 #define TORQ_APPLICATION_VERSION_STRING "0.24.1"
#endif

#define TORQ_DECLARE_NON_COPYABLE(ClassName) \
    ClassName (const ClassName&) = delete; \
    ClassName& operator= (const ClassName&) = delete;

#define TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ClassName) \
    TORQ_DECLARE_NON_COPYABLE (ClassName)

#define TORQ_DECLARE_WEAK_REFERENCEABLE(ClassName) \
    public: \
        mutable ::torq::WeakMaster<ClassName> masterReference { this }; \
    private:

#define TORQ_ASSERT_MESSAGE_THREAD ((void) 0);

#define DBG(textToWrite) ((void) 0)

#if TORQ_DEBUG
 #define jassert(expr) assert (expr)
 #define jassertfalse  assert (false)
#else
 #define jassert(expr) ((void) 0)
 #define jassertfalse  ((void) 0)
#endif

namespace torq
{
    using int8   = int8_t;
    using uint8  = uint8_t;
    using int16  = int16_t;
    using uint16 = uint16_t;
    using int32  = int32_t;
    using uint32 = uint32_t;
    using int64  = int64_t;
    using uint64 = uint64_t;
    using pointer_sized_int = intptr_t;
    using torq_wchar = char32_t;

    using tq::Range;
    using tq::Random;
    using tq::NormalisableRange;
    namespace Decibels = tq::Decibels;
    using tq::ScopedNoDenormals;
    using tq::exactlyEqual;
    using tq::approximatelyEqual;
    using tq::isPositiveAndBelow;
    using tq::isPositiveAndNotGreaterThan;
    using tq::roundToInt;
    using tq::square;
    using tq::degreesToRadians;
    using tq::radiansToDegrees;

    template <typename... Args>
    constexpr void ignoreUnused (const Args&...) noexcept {}

    [[nodiscard]] constexpr int nextPowerOfTwo (int n) noexcept
    {
        if (n <= 1) return 1;
        --n;
        n |= n >> 1; n |= n >> 2; n |= n >> 4; n |= n >> 8; n |= n >> 16;
        return n + 1;
    }

    namespace ByteOrder
    {
        [[nodiscard]] inline uint16 littleEndianShort (const void* src) noexcept { return tq::ByteOrder::readLE16 (src); }
        [[nodiscard]] inline uint32 littleEndianInt (const void* src) noexcept   { return tq::ByteOrder::readLE32 (src); }
        [[nodiscard]] inline uint64 littleEndianInt64 (const void* src) noexcept { return tq::ByteOrder::readLE64 (src); }
        [[nodiscard]] inline uint16 bigEndianShort (const void* src) noexcept    { return tq::ByteOrder::readBE16 (src); }
        [[nodiscard]] inline uint32 bigEndianInt (const void* src) noexcept      { return tq::ByteOrder::readBE32 (src); }
        [[nodiscard]] inline uint64 bigEndianInt64 (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8*> (src);
            return (static_cast<uint64> (bigEndianInt (b)) << 32) | static_cast<uint64> (bigEndianInt (b + 4));
        }
        [[nodiscard]] inline int littleEndian24Bit (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8*> (src);
            int v = static_cast<int> (b[0]) | (static_cast<int> (b[1]) << 8) | (static_cast<int> (b[2]) << 16);
            if (v & 0x800000) v |= ~0xffffff;
            return v;
        }
        [[nodiscard]] inline int bigEndian24Bit (const void* src) noexcept
        {
            const auto* b = static_cast<const uint8*> (src);
            int v = (static_cast<int> (b[0]) << 16) | (static_cast<int> (b[1]) << 8) | static_cast<int> (b[2]);
            if (v & 0x800000) v |= ~0xffffff;
            return v;
        }
        inline void writeLittleEndianInt (void* dst, uint32 v) noexcept
        {
            auto* b = static_cast<uint8*> (dst);
            b[0] = static_cast<uint8> (v & 0xff); b[1] = static_cast<uint8> ((v >> 8) & 0xff);
            b[2] = static_cast<uint8> ((v >> 16) & 0xff); b[3] = static_cast<uint8> ((v >> 24) & 0xff);
        }
        inline void writeBigEndianInt (void* dst, uint32 v) noexcept
        {
            auto* b = static_cast<uint8*> (dst);
            b[0] = static_cast<uint8> ((v >> 24) & 0xff); b[1] = static_cast<uint8> ((v >> 16) & 0xff);
            b[2] = static_cast<uint8> ((v >> 8) & 0xff); b[3] = static_cast<uint8> (v & 0xff);
        }
        inline void writeLittleEndianInt64 (void* dst, uint64 v) noexcept
        {
            auto* b = static_cast<uint8*> (dst);
            writeLittleEndianInt (b, static_cast<uint32> (v & 0xffffffffu));
            writeLittleEndianInt (b + 4, static_cast<uint32> (v >> 32));
        }
        [[nodiscard]] constexpr uint16 swap (uint16 v) noexcept { return static_cast<uint16> ((v << 8) | (v >> 8)); }
        [[nodiscard]] constexpr uint32 swap (uint32 v) noexcept
        {
            return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | ((v >> 24) & 0xffu);
        }
        [[nodiscard]] constexpr uint16 swapIfBigEndian (uint16 v) noexcept { return v; }
        [[nodiscard]] constexpr uint32 swapIfBigEndian (uint32 v) noexcept { return v; }
        [[nodiscard]] constexpr uint16 swapIfLittleEndian (uint16 v) noexcept { return swap (v); }
        [[nodiscard]] constexpr uint32 swapIfLittleEndian (uint32 v) noexcept { return swap (v); }
    }

    namespace FloatVectorOperations
    {
        inline void clear (float* dst, int n) noexcept { if (dst && n > 0) std::memset (dst, 0, static_cast<size_t> (n) * sizeof (float)); }
        inline void fill (float* dst, float val, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] = val; }
        inline void copy (float* dst, const float* src, int n) noexcept { if (dst && src && n > 0) std::memcpy (dst, src, static_cast<size_t> (n) * sizeof (float)); }
        inline void copyWithMultiply (float* dst, const float* src, float gain, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] = src[i] * gain; }
        inline void add (float* dst, const float* src, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] += src[i]; }
        inline void add (float* dst, float amount, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] += amount; }
        inline void addWithMultiply (float* dst, const float* src, float gain, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] += src[i] * gain; }
        inline void subtract (float* dst, const float* src, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] -= src[i]; }
        inline void multiply (float* dst, float gain, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] *= gain; }
        inline void multiply (float* dst, const float* src, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] *= src[i]; }
        inline void multiply (float* dst, const float* a, const float* b, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] = a[i] * b[i]; }
        inline void negate (float* dst, const float* src, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] = -src[i]; }
        inline void abs (float* dst, const float* src, int n) noexcept { for (int i = 0; i < n; ++i) dst[i] = std::abs (src[i]); }
        inline void clip (float* dst, const float* src, float lo, float hi, int n) noexcept
        {
            for (int i = 0; i < n; ++i) dst[i] = src[i] < lo ? lo : (src[i] > hi ? hi : src[i]);
        }
        [[nodiscard]] inline Range<float> findMinAndMax (const float* src, int n) noexcept
        {
            if (! src || n <= 0) return {};
            float lo = src[0], hi = src[0];
            for (int i = 1; i < n; ++i) { if (src[i] < lo) lo = src[i]; if (src[i] > hi) hi = src[i]; }
            return { lo, hi };
        }
        [[nodiscard]] inline float findMaximum (const float* src, int n) noexcept { return findMinAndMax (src, n).getEnd(); }
        [[nodiscard]] inline float findMinimum (const float* src, int n) noexcept { return findMinAndMax (src, n).getStart(); }
    }

    template <typename T>
    [[nodiscard]] constexpr T jmin (T a, T b) noexcept { return a < b ? a : b; }
    template <typename T>
    [[nodiscard]] constexpr T jmin (T a, T b, T c) noexcept { return jmin (jmin (a, b), c); }
    template <typename T>
    [[nodiscard]] constexpr T jmin (T a, T b, T c, T d) noexcept { return jmin (jmin (a, b), jmin (c, d)); }

    template <typename T>
    [[nodiscard]] constexpr T jmax (T a, T b) noexcept { return a > b ? a : b; }
    template <typename T>
    [[nodiscard]] constexpr T jmax (T a, T b, T c) noexcept { return jmax (jmax (a, b), c); }
    template <typename T>
    [[nodiscard]] constexpr T jmax (T a, T b, T c, T d) noexcept { return jmax (jmax (a, b), jmax (c, d)); }

    template <typename T>
    [[nodiscard]] constexpr T jlimit (T lo, T hi, T v) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

    template <typename T>
    [[nodiscard]] constexpr T jmap (T src, T srcMin, T srcMax, T dstMin, T dstMax) noexcept
    {
        return dstMin + ((src - srcMin) / (srcMax - srcMin)) * (dstMax - dstMin);
    }

    template <typename T>
    [[nodiscard]] constexpr T jmap (T src, T dstMin, T dstMax) noexcept
    {
        return dstMin + src * (dstMax - dstMin);
    }

    template <typename T>
    struct MathConstants
    {
        static constexpr T pi     = static_cast<T> (3.14159265358979323846);
        static constexpr T twoPi  = static_cast<T> (6.28318530717958647692);
        static constexpr T halfPi = static_cast<T> (1.57079632679489661923);
        static constexpr T euler  = static_cast<T> (2.71828182845904523536);
        static constexpr T sqrt2  = static_cast<T> (1.41421356237309504880);
    };

    template <typename T>
    class Optional
    {
    public:
        constexpr Optional() noexcept = default;
        constexpr Optional (std::nullopt_t) noexcept {}
        constexpr Optional (const T& v) : inner (v) {}
        constexpr Optional (T&& v) noexcept (std::is_nothrow_move_constructible_v<T>) : inner (std::move (v)) {}
        Optional (const std::optional<T>& o) : inner (o) {}
        Optional (std::optional<T>&& o) noexcept : inner (std::move (o)) {}

        Optional& operator= (std::nullopt_t) noexcept { inner.reset(); return *this; }
        Optional& operator= (const T& v) { inner = v; return *this; }
        Optional& operator= (T&& v) { inner = std::move (v); return *this; }

        [[nodiscard]] constexpr bool hasValue() const noexcept { return inner.has_value(); }
        [[nodiscard]] constexpr bool has_value() const noexcept { return inner.has_value(); }
        [[nodiscard]] constexpr explicit operator bool() const noexcept { return inner.has_value(); }
        [[nodiscard]] constexpr T& operator*() & noexcept { return *inner; }
        [[nodiscard]] constexpr const T& operator*() const & noexcept { return *inner; }
        [[nodiscard]] constexpr T* operator->() noexcept { return inner.operator->(); }
        [[nodiscard]] constexpr const T* operator->() const noexcept { return inner.operator->(); }
        [[nodiscard]] constexpr T& value() & { return inner.value(); }
        [[nodiscard]] constexpr const T& value() const & { return inner.value(); }
        template <typename U>
        [[nodiscard]] constexpr T value_or (U&& def) const { return inner.value_or (std::forward<U> (def)); }
        template <typename U>
        [[nodiscard]] constexpr T orFallback (U&& def) const { return inner.value_or (std::forward<U> (def)); }
        void reset() noexcept { inner.reset(); }
        template <typename... Args> T& emplace (Args&&... args) { return inner.emplace (std::forward<Args> (args)...); }
        bool operator== (const Optional& o) const { return inner == o.inner; }
        bool operator!= (const Optional& o) const { return inner != o.inner; }

    private:
        std::optional<T> inner;
    };

    template <typename T>
    class ScopedValueSetter
    {
    public:
        ScopedValueSetter (T& target, T newValue) : ref (target), oldValue (target) { ref = std::move (newValue); }
        ScopedValueSetter (T& target, T newValue, T valueOnExit) : ref (target), oldValue (std::move (valueOnExit)) { ref = std::move (newValue); }
        ~ScopedValueSetter() { ref = std::move (oldValue); }
        ScopedValueSetter (const ScopedValueSetter&) = delete;
        ScopedValueSetter& operator= (const ScopedValueSetter&) = delete;
    private:
        T& ref;
        T oldValue;
    };

    template <typename Fn>
    class ScopeGuard
    {
    public:
        explicit ScopeGuard (Fn f) : fn (std::move (f)) {}
        ~ScopeGuard() { if (active) fn(); }
        ScopeGuard (ScopeGuard&& o) noexcept : fn (std::move (o.fn)), active (o.active) { o.active = false; }
        ScopeGuard (const ScopeGuard&) = delete;
        ScopeGuard& operator= (const ScopeGuard&) = delete;
        void release() noexcept { active = false; }
    private:
        Fn fn;
        bool active = true;
    };

    template <typename Fn>
    ScopeGuard (Fn) -> ScopeGuard<Fn>;

    //==========================================================================
    // WeakReference / WeakMaster (type-erased so SafePointer<Derived> works with Component's WeakMaster)
    template <typename T>
    class WeakMaster
    {
    public:
        explicit WeakMaster (T* owner) : ptr (std::make_shared<std::atomic<void*>> (static_cast<void*> (owner))) {}
        ~WeakMaster() { clear(); }
        void clear() noexcept { if (ptr) ptr->store (nullptr, std::memory_order_release); }
        [[nodiscard]] std::shared_ptr<std::atomic<void*>> token() const { return ptr; }
    private:
        std::shared_ptr<std::atomic<void*>> ptr;
    };

    template <typename T>
    class WeakReference
    {
    public:
        WeakReference() = default;
        WeakReference (std::nullptr_t) noexcept {}
        WeakReference (T* obj) { if (obj) tok = obj->masterReference.token(); }

        WeakReference& operator= (T* obj)
        {
            tok = obj ? obj->masterReference.token() : nullptr;
            return *this;
        }
        WeakReference& operator= (std::nullptr_t) noexcept { tok.reset(); return *this; }

        [[nodiscard]] T* get() const noexcept { return tok ? static_cast<T*> (tok->load (std::memory_order_acquire)) : nullptr; }
        [[nodiscard]] operator T*() const noexcept { return get(); }
        [[nodiscard]] T* operator->() const noexcept { return get(); }
        [[nodiscard]] T& operator*() const noexcept  { return *get(); }
        [[nodiscard]] bool wasObjectDeleted() const noexcept { return tok != nullptr && get() == nullptr; }
        [[nodiscard]] explicit operator bool() const noexcept { return get() != nullptr; }
        bool operator== (const WeakReference& o) const noexcept { return get() == o.get(); }
        bool operator!= (const WeakReference& o) const noexcept { return get() != o.get(); }
        bool operator== (const T* p) const noexcept { return get() == p; }
        bool operator!= (const T* p) const noexcept { return get() != p; }
        bool operator== (std::nullptr_t) const noexcept { return get() == nullptr; }
        bool operator!= (std::nullptr_t) const noexcept { return get() != nullptr; }

    private:
        std::shared_ptr<std::atomic<void*>> tok;
    };

    //==========================================================================
    // Character functions & CharPointer wrappers
    namespace CharacterFunctions
    {
        [[nodiscard]] inline bool isLetterOrDigit (torq_wchar c) noexcept { return c < 128 && std::isalnum (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline bool isLetter (torq_wchar c) noexcept        { return c < 128 && std::isalpha (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline bool isDigit (torq_wchar c) noexcept         { return c < 128 && std::isdigit (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline bool isWhitespace (torq_wchar c) noexcept    { return c < 128 && std::isspace (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline bool isPrintable (torq_wchar c) noexcept     { return c >= 32 && c != 127; }
        [[nodiscard]] inline bool isUpperCase (torq_wchar c) noexcept     { return c < 128 && std::isupper (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline bool isLowerCase (torq_wchar c) noexcept     { return c < 128 && std::islower (static_cast<unsigned char> (c)) != 0; }
        [[nodiscard]] inline torq_wchar toLowerCase (torq_wchar c) noexcept
        {
            return c < 128 ? static_cast<torq_wchar> (std::tolower (static_cast<unsigned char> (c))) : c;
        }
        [[nodiscard]] inline torq_wchar toUpperCase (torq_wchar c) noexcept
        {
            return c < 128 ? static_cast<torq_wchar> (std::toupper (static_cast<unsigned char> (c))) : c;
        }
        [[nodiscard]] inline int getHexDigitValue (torq_wchar c) noexcept
        {
            if (c >= '0' && c <= '9') return static_cast<int> (c - '0');
            if (c >= 'a' && c <= 'f') return static_cast<int> (c - 'a' + 10);
            if (c >= 'A' && c <= 'F') return static_cast<int> (c - 'A' + 10);
            return -1;
        }
    }

    struct CharPointer_UTF8
    {
        using value_type = torq_wchar;
        using difference_type = ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;
        const char* data = "";
        explicit CharPointer_UTF8 (const char* p = "") noexcept : data (p ? p : "") {}
        [[nodiscard]] const char* getAddress() const noexcept { return data; }
        [[nodiscard]] operator const char*() const noexcept   { return data; }
        [[nodiscard]] bool isEmpty() const noexcept { return data[0] == '\0'; }
        [[nodiscard]] torq_wchar operator*() const noexcept
        {
            const auto b0 = static_cast<uint8_t> (data[0]);
            if (b0 < 0x80) return b0;
            if ((b0 & 0xe0) == 0xc0 && data[1])
                return ((static_cast<torq_wchar> (b0 & 0x1f) << 6) | (static_cast<uint8_t> (data[1]) & 0x3f));
            if ((b0 & 0xf0) == 0xe0 && data[1] && data[2])
                return ((static_cast<torq_wchar> (b0 & 0x0f) << 12)
                        | ((static_cast<torq_wchar> (static_cast<uint8_t> (data[1]) & 0x3f)) << 6)
                        | (static_cast<uint8_t> (data[2]) & 0x3f));
            if ((b0 & 0xf8) == 0xf0 && data[1] && data[2] && data[3])
                return ((static_cast<torq_wchar> (b0 & 0x07) << 18)
                        | ((static_cast<torq_wchar> (static_cast<uint8_t> (data[1]) & 0x3f)) << 12)
                        | ((static_cast<torq_wchar> (static_cast<uint8_t> (data[2]) & 0x3f)) << 6)
                        | (static_cast<uint8_t> (data[3]) & 0x3f));
            return b0;
        }
        CharPointer_UTF8& operator++() noexcept
        {
            const auto b0 = static_cast<uint8_t> (data[0]);
            if (b0 == 0) return *this;
            if (b0 < 0x80) data += 1;
            else if ((b0 & 0xe0) == 0xc0 && data[1]) data += 2;
            else if ((b0 & 0xf0) == 0xe0 && data[1] && data[2]) data += 3;
            else if ((b0 & 0xf8) == 0xf0 && data[1] && data[2] && data[3]) data += 4;
            else data += 1;
            return *this;
        }
        [[nodiscard]] torq_wchar getAndAdvance() noexcept { const auto c = **this; ++(*this); return c; }
        [[nodiscard]] CharPointer_UTF8 operator+ (int delta) const noexcept
        {
            CharPointer_UTF8 p (*this);
            for (int i = 0; i < delta && ! p.isEmpty(); ++i) ++p;
            return p;
        }
        [[nodiscard]] ptrdiff_t operator- (const CharPointer_UTF8& o) const noexcept { return data - o.data; }
        bool operator== (const CharPointer_UTF8& o) const noexcept { return data == o.data; }
        bool operator!= (const CharPointer_UTF8& o) const noexcept { return data != o.data; }
        static bool isValidString (const char* s, int maxBytes) noexcept
        {
            if (! s) return false;
            int i = 0;
            while (i < maxBytes && s[i] != '\0')
            {
                const auto b = static_cast<uint8_t> (s[i]);
                if (b < 0x80) { ++i; continue; }
                int need = 0;
                if ((b & 0xe0) == 0xc0) need = 1;
                else if ((b & 0xf0) == 0xe0) need = 2;
                else if ((b & 0xf8) == 0xf0) need = 3;
                else return false;
                if (i + need >= maxBytes) return false;
                for (int k = 1; k <= need; ++k)
                    if ((static_cast<uint8_t> (s[i + k]) & 0xc0) != 0x80) return false;
                i += need + 1;
            }
            return true;
        }
    };

    struct CharPointer_UTF16
    {
        const char16_t* data = nullptr;
        explicit CharPointer_UTF16 (const char16_t* p = nullptr) noexcept : data (p) {}
        [[nodiscard]] const char16_t* getAddress() const noexcept { return data; }
        [[nodiscard]] operator const char16_t*() const noexcept   { return data; }
        [[nodiscard]] static size_t getBytesRequiredFor (CharPointer_UTF8 src) noexcept
        {
            size_t units = 0;
            while (! src.isEmpty())
            {
                const auto cp = src.getAndAdvance();
                units += (cp >= 0x10000u) ? 2u : 1u;
            }
            return units * 2u;
        }
    };
    struct CharPointer_UTF32
    {
        const torq_wchar* data = nullptr;
        explicit CharPointer_UTF32 (const torq_wchar* p = nullptr) noexcept : data (p) {}
        [[nodiscard]] const torq_wchar* getAddress() const noexcept { return data; }
        [[nodiscard]] operator const torq_wchar*() const noexcept   { return data; }
    };
    struct CharPointer_ASCII
    {
        const char* data = "";
        explicit CharPointer_ASCII (const char* p = "") noexcept : data (p ? p : "") {}
        [[nodiscard]] const char* getAddress() const noexcept { return data; }
        [[nodiscard]] operator const char*() const noexcept   { return data; }
    };

    struct Utf16Buffer
    {
        std::vector<char16_t> buf;
        [[nodiscard]] const char16_t* getAddress() const noexcept { return buf.data(); }
        [[nodiscard]] operator const char16_t*() const noexcept   { return buf.data(); }
        [[nodiscard]] char16_t operator[] (size_t i) const noexcept { return buf[i]; }
        [[nodiscard]] size_t sizeInBytes() const noexcept { return buf.empty() ? 0 : (buf.size() - 1) * 2; }
    };

    struct Utf32Buffer
    {
        std::vector<torq_wchar> buf;
        [[nodiscard]] const torq_wchar* getAddress() const noexcept { return buf.data(); }
        [[nodiscard]] operator const torq_wchar*() const noexcept   { return buf.data(); }
        [[nodiscard]] torq_wchar operator[] (int i) const noexcept  { return buf[static_cast<size_t> (i)]; }
        [[nodiscard]] torq_wchar operator[] (size_t i) const noexcept { return buf[i]; }
    };

    //==========================================================================
    // Clean-room UTF-8 String
    class String
    {
    public:
        String() = default;
        String (const char* s) : data (s ? s : "") {}
        String (const char* s, size_t maxChars) : data (s ? std::string (s, strnlen (s, maxChars)) : std::string()) {}
        String (const char* start, const char* end) : data ((start && end && end > start) ? std::string (start, end) : std::string()) {}
        String (std::string s) : data (std::move (s)) {}
        String (std::string_view sv) : data (sv) {}
        String (CharPointer_UTF8 p) : data (p.data ? p.data : "") {}
        String (CharPointer_ASCII p) : data (p.data ? p.data : "") {}
        String (CharPointer_ASCII p, size_t maxChars) : data (p.data ? std::string (p.data, strnlen (p.data, maxChars)) : std::string()) {}
        String (CharPointer_UTF16 p, size_t maxChars = 1048576)
        {
            if (! p.data) return;
            for (size_t i = 0; i < maxChars && p.data[i] != 0; ++i)
                *this += charToString (static_cast<torq_wchar> (p.data[i]));
        }
        String (CharPointer_UTF32 p, size_t maxChars = 1048576)
        {
            if (! p.data) return;
            for (size_t i = 0; i < maxChars && p.data[i] != 0; ++i)
                *this += charToString (static_cast<torq_wchar> (p.data[i]));
        }
        explicit String (char c) : data (1, c) {}
        explicit String (int v) : data (std::to_string (v)) {}
        explicit String (unsigned int v) : data (std::to_string (v)) {}
        explicit String (long v) : data (std::to_string (v)) {}
        explicit String (unsigned long v) : data (std::to_string (v)) {}
        explicit String (long long v) : data (std::to_string (v)) {}
        explicit String (unsigned long long v) : data (std::to_string (v)) {}
        explicit String (float v) { formatFloat (static_cast<double> (v), 9); }
        explicit String (double v) { formatFloat (v, 15); }
        String (double v, int decimalPlaces, bool useScientific = false)
        {
            std::ostringstream os;
            if (useScientific) os << std::scientific;
            else os << std::fixed;
            os << std::setprecision (jmax (0, decimalPlaces)) << v;
            data = os.str();
        }
        String (float v, int decimalPlaces, bool useScientific = false)
            : String (static_cast<double> (v), decimalPlaces, useScientific) {}

        [[nodiscard]] static String fromUTF8 (const char* s, int maxBytes = -1)
        {
            if (! s) return {};
            if (maxBytes < 0) return String (s);
            return String (std::string (s, strnlen (s, static_cast<size_t> (maxBytes))));
        }

        [[nodiscard]] static String createStringFromData (const void* ptr, int numBytes)
        {
            if (! ptr || numBytes <= 0) return {};
            return String (std::string (static_cast<const char*> (ptr), static_cast<size_t> (numBytes)));
        }

        [[nodiscard]] static String charToString (torq_wchar c)
        {
            std::string s;
            if (c < 0x80) s.push_back (static_cast<char> (c));
            else if (c < 0x800)
            {
                s.push_back (static_cast<char> (0xc0 | (c >> 6)));
                s.push_back (static_cast<char> (0x80 | (c & 0x3f)));
            }
            else if (c < 0x10000)
            {
                s.push_back (static_cast<char> (0xe0 | (c >> 12)));
                s.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f)));
                s.push_back (static_cast<char> (0x80 | (c & 0x3f)));
            }
            else
            {
                s.push_back (static_cast<char> (0xf0 | (c >> 18)));
                s.push_back (static_cast<char> (0x80 | ((c >> 12) & 0x3f)));
                s.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f)));
                s.push_back (static_cast<char> (0x80 | (c & 0x3f)));
            }
            return String (std::move (s));
        }

        [[nodiscard]] static String formatted (const char* fmt, ...)
        {
            if (! fmt) return {};
            va_list args;
            va_start (args, fmt);
            va_list copy;
            va_copy (copy, args);
            const int n = std::vsnprintf (nullptr, 0, fmt, args);
            va_end (args);
            if (n <= 0) { va_end (copy); return {}; }
            std::string out (static_cast<size_t> (n), '\0');
            std::vsnprintf (out.data(), static_cast<size_t> (n) + 1, fmt, copy);
            va_end (copy);
            return String (std::move (out));
        }

        [[nodiscard]] static String repeatedString (const String& s, int times)
        {
            std::string out;
            if (times > 0)
            {
                out.reserve (s.data.size() * static_cast<size_t> (times));
                for (int i = 0; i < times; ++i) out += s.data;
            }
            return String (std::move (out));
        }

        template <typename Int, std::enable_if_t<std::is_integral_v<Int>, int> = 0>
        [[nodiscard]] static String toHexString (Int v)
        {
            std::ostringstream os;
            os << std::hex << static_cast<std::make_unsigned_t<Int>> (v);
            return String (os.str());
        }
        [[nodiscard]] static String toHexString (const void* ptr, int numBytes, int groupSize = 1)
        {
            static constexpr char kHex[] = "0123456789abcdef";
            const auto* b = static_cast<const uint8_t*> (ptr);
            std::string out;
            for (int i = 0; i < numBytes; ++i)
            {
                if (i > 0 && groupSize > 0 && (i % groupSize) == 0) out.push_back (' ');
                out.push_back (kHex[(b[i] >> 4) & 0xf]);
                out.push_back (kHex[b[i] & 0xf]);
            }
            return String (std::move (out));
        }

        [[nodiscard]] bool isEmpty() const noexcept            { return data.empty(); }
        [[nodiscard]] bool isNotEmpty() const noexcept         { return ! data.empty(); }
        [[nodiscard]] int length() const noexcept              { return static_cast<int> (utf8CodePointCount()); }
        [[nodiscard]] size_t getNumBytesAsUTF8() const noexcept { return data.size(); }
        [[nodiscard]] const char* toRawUTF8() const noexcept   { return data.c_str(); }
        [[nodiscard]] CharPointer_UTF8 toUTF8() const noexcept { return CharPointer_UTF8 (data.c_str()); }
        [[nodiscard]] Utf16Buffer toUTF16() const
        {
            Utf16Buffer out;
            CharPointer_UTF8 p (data.c_str());
            while (! p.isEmpty())
            {
                const auto cp = p.getAndAdvance();
                if (cp < 0x10000u)
                {
                    out.buf.push_back (static_cast<char16_t> (cp));
                }
                else
                {
                    const uint32_t u = cp - 0x10000u;
                    out.buf.push_back (static_cast<char16_t> (0xd800u + (u >> 10)));
                    out.buf.push_back (static_cast<char16_t> (0xdc00u + (u & 0x3ffu)));
                }
            }
            out.buf.push_back (0);
            return out;
        }
        [[nodiscard]] Utf32Buffer toUTF32() const
        {
            Utf32Buffer out;
            CharPointer_UTF8 p (data.c_str());
            while (! p.isEmpty())
                out.buf.push_back (p.getAndAdvance());
            out.buf.push_back (0);
            return out;
        }
        void preallocateBytes (size_t numBytes) { data.reserve (numBytes); }
        [[nodiscard]] CharPointer_UTF8 getCharPointer() const noexcept { return CharPointer_UTF8 (data.c_str()); }
        [[nodiscard]] const std::string& toStdString() const noexcept  { return data; }
        [[nodiscard]] std::string_view view() const noexcept   { return data; }
        void clear() { data.clear(); }
        [[nodiscard]] CharPointer_UTF8 begin() const noexcept { return CharPointer_UTF8 (data.c_str()); }
        [[nodiscard]] CharPointer_UTF8 end() const noexcept   { return CharPointer_UTF8 (data.c_str() + data.size()); }

        [[nodiscard]] torq_wchar operator[] (int idx) const noexcept
        {
            if (idx < 0) return 0;
            CharPointer_UTF8 p (data.c_str());
            for (int i = 0; i < idx && ! p.isEmpty(); ++i) ++p;
            return *p;
        }

        [[nodiscard]] torq_wchar getLastCharacter() const noexcept
        {
            if (data.empty()) return 0;
            const int n = length();
            return n > 0 ? (*this)[n - 1] : 0;
        }

        [[nodiscard]] String toLowerCase() const { return String (tq::Str::toLower (data)); }
        [[nodiscard]] String toUpperCase() const { return String (tq::Str::toUpper (data)); }
        [[nodiscard]] String trim() const        { return String (tq::Str::trim (data)); }
        [[nodiscard]] String trimStart() const
        {
            size_t a = 0;
            while (a < data.size() && std::isspace (static_cast<unsigned char> (data[a]))) ++a;
            return String (data.substr (a));
        }
        [[nodiscard]] String trimEnd() const
        {
            size_t b = data.size();
            while (b > 0 && std::isspace (static_cast<unsigned char> (data[b - 1]))) --b;
            return String (data.substr (0, b));
        }
        [[nodiscard]] String trimCharactersAtStart (const String& chars) const
        {
            const auto pos = data.find_first_not_of (chars.data);
            return pos == std::string::npos ? String() : String (data.substr (pos));
        }
        [[nodiscard]] String trimCharactersAtEnd (const String& chars) const
        {
            const auto pos = data.find_last_not_of (chars.data);
            return pos == std::string::npos ? String() : String (data.substr (0, pos + 1));
        }

        [[nodiscard]] bool equalsIgnoreCase (const String& o) const noexcept { return tq::Str::equalsIgnoreCase (data, o.data); }
        [[nodiscard]] bool startsWith (const String& p) const noexcept       { return tq::Str::startsWith (data, p.data); }
        [[nodiscard]] bool startsWithChar (torq_wchar c) const noexcept      { return ! data.empty() && (*this)[0] == c; }
        [[nodiscard]] bool startsWithIgnoreCase (const String& p) const noexcept
        {
            return data.size() >= p.data.size() && tq::Str::equalsIgnoreCase (std::string_view (data).substr (0, p.data.size()), p.data);
        }
        [[nodiscard]] bool endsWith (const String& s) const noexcept           { return tq::Str::endsWith (data, s.data); }
        [[nodiscard]] bool endsWithChar (torq_wchar c) const noexcept          { return ! data.empty() && getLastCharacter() == c; }
        [[nodiscard]] bool endsWithIgnoreCase (const String& s) const noexcept { return tq::Str::endsWithIgnoreCase (data, s.data); }
        [[nodiscard]] bool contains (const String& sub) const noexcept         { return data.find (sub.data) != std::string::npos; }
        [[nodiscard]] bool containsIgnoreCase (const String& sub) const noexcept { return tq::Str::containsIgnoreCase (data, sub.data); }
        [[nodiscard]] bool containsWholeWordIgnoreCase (const String& word) const noexcept
        {
            if (word.isEmpty()) return false;
            const std::string hay = tq::Str::toLower (data);
            const std::string ndl = tq::Str::toLower (word.data);
            size_t pos = 0;
            while ((pos = hay.find (ndl, pos)) != std::string::npos)
            {
                const bool leftOk = (pos == 0 || ! std::isalnum (static_cast<unsigned char> (hay[pos - 1])));
                const size_t end = pos + ndl.size();
                const bool rightOk = (end >= hay.size() || ! std::isalnum (static_cast<unsigned char> (hay[end])));
                if (leftOk && rightOk) return true;
                pos += 1;
            }
            return false;
        }
        [[nodiscard]] bool containsChar (torq_wchar c) const noexcept
        {
            if (c < 128) return data.find (static_cast<char> (c)) != std::string::npos;
            return contains (charToString (c));
        }
        [[nodiscard]] bool containsAnyOf (const String& chars) const noexcept { return data.find_first_of (chars.data) != std::string::npos; }
        [[nodiscard]] bool containsOnly (const String& chars) const noexcept  { return data.find_first_not_of (chars.data) == std::string::npos; }
        [[nodiscard]] bool containsNonWhitespaceChars() const noexcept
        {
            for (char c : data) if (! std::isspace (static_cast<unsigned char> (c))) return true;
            return false;
        }

        [[nodiscard]] int indexOf (const String& sub) const noexcept { return indexOf (0, sub); }
        [[nodiscard]] int indexOf (int startIdx, const String& sub) const noexcept
        {
            const size_t byteStart = codePointToByteOffset (jmax (0, startIdx));
            if (byteStart > data.size()) return -1;
            const auto p = data.find (sub.data, byteStart);
            return p == std::string::npos ? -1 : byteOffsetToCodePoint (p);
        }
        [[nodiscard]] int indexOfIgnoreCase (const String& sub) const noexcept { return toLowerCase().indexOf (sub.toLowerCase()); }
        [[nodiscard]] int indexOfIgnoreCase (int startIdx, const String& sub) const noexcept { return toLowerCase().indexOf (startIdx, sub.toLowerCase()); }
        [[nodiscard]] int lastIndexOf (const String& sub) const noexcept
        {
            const auto p = data.rfind (sub.data);
            return p == std::string::npos ? -1 : byteOffsetToCodePoint (p);
        }
        [[nodiscard]] int indexOfChar (torq_wchar c) const noexcept { return indexOf (charToString (c)); }
        [[nodiscard]] int indexOfChar (int startIdx, torq_wchar c) const noexcept { return indexOf (startIdx, charToString (c)); }
        [[nodiscard]] int lastIndexOfChar (torq_wchar c) const noexcept { return lastIndexOf (charToString (c)); }
        [[nodiscard]] int indexOfAnyOf (const String& chars, int startIdx = 0) const noexcept
        {
            const size_t bs = codePointToByteOffset (jmax (0, startIdx));
            const auto p = data.find_first_of (chars.data, bs);
            return p == std::string::npos ? -1 : byteOffsetToCodePoint (p);
        }

        [[nodiscard]] String substring (int startIdx) const
        {
            if (startIdx <= 0) return *this;
            const size_t bs = codePointToByteOffset (startIdx);
            return bs >= data.size() ? String() : String (data.substr (bs));
        }
        [[nodiscard]] String substring (int startIdx, int endIdx) const
        {
            const int len = length();
            const int s = jlimit (0, len, startIdx);
            const int e = jlimit (0, len, endIdx);
            if (e <= s) return {};
            const size_t bs = codePointToByteOffset (s);
            const size_t be = codePointToByteOffset (e);
            return String (data.substr (bs, be - bs));
        }
        [[nodiscard]] String dropLastCharacters (int n) const { return substring (0, jmax (0, length() - n)); }
        [[nodiscard]] String getLastCharacters (int n) const  { return substring (jmax (0, length() - n)); }
        [[nodiscard]] String initialSectionContainingOnly (const String& chars) const
        {
            const auto p = data.find_first_not_of (chars.data);
            return p == std::string::npos ? *this : String (data.substr (0, p));
        }
        [[nodiscard]] String initialSectionNotContaining (const String& chars) const
        {
            const auto p = data.find_first_of (chars.data);
            return p == std::string::npos ? *this : String (data.substr (0, p));
        }

        [[nodiscard]] String upToFirstOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? indexOfIgnoreCase (sub) : indexOf (sub);
            if (idx < 0) return *this;
            return substring (0, includeSub ? idx + sub.length() : idx);
        }
        [[nodiscard]] String upToLastOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? toLowerCase().lastIndexOf (sub.toLowerCase()) : lastIndexOf (sub);
            if (idx < 0) return *this;
            return substring (0, includeSub ? idx + sub.length() : idx);
        }
        [[nodiscard]] String fromFirstOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? indexOfIgnoreCase (sub) : indexOf (sub);
            if (idx < 0) return {};
            return substring (includeSub ? idx : idx + sub.length());
        }
        [[nodiscard]] String fromLastOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? toLowerCase().lastIndexOf (sub.toLowerCase()) : lastIndexOf (sub);
            if (idx < 0) return *this;
            return substring (includeSub ? idx : idx + sub.length());
        }

        [[nodiscard]] String replace (const String& from, const String& to, bool ignoreCase = false) const
        {
            if (from.isEmpty()) return *this;
            if (! ignoreCase) return String (tq::Str::replaceAll (data, from.data, to.data));
            std::string hay = data;
            std::string lowerHay = tq::Str::toLower (data);
            const std::string lowerFrom = tq::Str::toLower (from.data);
            std::string out;
            size_t pos = 0;
            while (pos < hay.size())
            {
                const auto hit = lowerHay.find (lowerFrom, pos);
                if (hit == std::string::npos) { out.append (hay, pos, std::string::npos); break; }
                out.append (hay, pos, hit - pos);
                out.append (to.data);
                pos = hit + from.data.size();
            }
            return String (std::move (out));
        }
        [[nodiscard]] String replaceFirstOccurrenceOf (const String& from, const String& to, bool ignoreCase = false) const
        {
            if (from.isEmpty()) return *this;
            const int idx = ignoreCase ? indexOfIgnoreCase (from) : indexOf (from);
            if (idx < 0) return *this;
            return substring (0, idx) + to + substring (idx + from.length());
        }
        [[nodiscard]] String replaceCharacter (torq_wchar from, torq_wchar to) const { return replace (charToString (from), charToString (to)); }
        [[nodiscard]] String replaceCharacters (const String& charsToReplace, const String& replacementChars) const
        {
            std::string out = data;
            for (char& c : out)
            {
                const auto p = charsToReplace.data.find (c);
                if (p != std::string::npos && p < replacementChars.data.size())
                    c = replacementChars.data[p];
            }
            return String (std::move (out));
        }
        [[nodiscard]] String removeCharacters (const String& charsToRemove) const
        {
            std::string out;
            out.reserve (data.size());
            for (char c : data)
                if (charsToRemove.data.find (c) == std::string::npos) out.push_back (c);
            return String (std::move (out));
        }
        [[nodiscard]] String retainCharacters (const String& charsToRetain) const
        {
            std::string out;
            out.reserve (data.size());
            for (char c : data)
                if (charsToRetain.data.find (c) != std::string::npos) out.push_back (c);
            return String (std::move (out));
        }
        [[nodiscard]] String replaceSection (int startIdx, int numChars, const String& replacement) const
        {
            return substring (0, startIdx) + replacement + substring (startIdx + jmax (0, numChars));
        }

        [[nodiscard]] String paddedLeft (char padChar, int minLength) const
        {
            const int l = length();
            if (l >= minLength) return *this;
            return String (std::string (static_cast<size_t> (minLength - l), padChar) + data);
        }
        [[nodiscard]] String paddedRight (char padChar, int minLength) const
        {
            const int l = length();
            if (l >= minLength) return *this;
            return String (data + std::string (static_cast<size_t> (minLength - l), padChar));
        }
        [[nodiscard]] String quoted (char q = '"') const { return String (std::string (1, q) + data + std::string (1, q)); }
        [[nodiscard]] String unquoted() const
        {
            if (data.size() >= 2 && ((data.front() == '"' && data.back() == '"') || (data.front() == '\'' && data.back() == '\'')))
                return String (data.substr (1, data.size() - 2));
            return *this;
        }
        [[nodiscard]] bool matchesWildcard (const String& wildcard, bool ignoreCase) const
        {
            const std::string s = ignoreCase ? tq::Str::toLower (data) : data;
            const std::string p = ignoreCase ? tq::Str::toLower (wildcard.data) : wildcard.data;
            size_t si = 0, pi = 0, star = std::string::npos, match = 0;
            while (si < s.size())
            {
                if (pi < p.size() && (p[pi] == '?' || p[pi] == s[si])) { ++si; ++pi; }
                else if (pi < p.size() && p[pi] == '*') { star = pi++; match = si; }
                else if (star != std::string::npos) { pi = star + 1; si = ++match; }
                else return false;
            }
            while (pi < p.size() && p[pi] == '*') ++pi;
            return pi == p.size();
        }

        [[nodiscard]] int getIntValue() const noexcept         { return static_cast<int> (tq::Str::toInt64 (data, 0)); }
        [[nodiscard]] int64 getLargeIntValue() const noexcept  { return tq::Str::toInt64 (data, 0); }
        [[nodiscard]] float getFloatValue() const noexcept     { return static_cast<float> (tq::Str::toDouble (data, 0.0)); }
        [[nodiscard]] double getDoubleValue() const noexcept   { return tq::Str::toDouble (data, 0.0); }
        [[nodiscard]] int getHexValue32() const noexcept
        {
            char* end = nullptr;
            return static_cast<int> (std::strtoul (data.c_str(), &end, 16));
        }
        [[nodiscard]] int64 getHexValue64() const noexcept
        {
            char* end = nullptr;
            return static_cast<int64> (std::strtoull (data.c_str(), &end, 16));
        }
        [[nodiscard]] int compare (const String& o) const noexcept { return data.compare (o.data); }
        [[nodiscard]] int compareIgnoreCase (const String& o) const noexcept
        {
            return tq::Str::toLower (data).compare (tq::Str::toLower (o.data));
        }
        [[nodiscard]] int compareNatural (const String& o, bool isCaseSensitive = false) const noexcept
        {
            const std::string a = isCaseSensitive ? data : tq::Str::toLower (data);
            const std::string b = isCaseSensitive ? o.data : tq::Str::toLower (o.data);
            size_t i = 0, j = 0;
            while (i < a.size() && j < b.size())
            {
                if (std::isdigit (static_cast<unsigned char> (a[i])) && std::isdigit (static_cast<unsigned char> (b[j])))
                {
                    uint64_t na = 0, nb = 0;
                    while (i < a.size() && std::isdigit (static_cast<unsigned char> (a[i]))) na = na * 10 + static_cast<uint64_t> (a[i++] - '0');
                    while (j < b.size() && std::isdigit (static_cast<unsigned char> (b[j]))) nb = nb * 10 + static_cast<uint64_t> (b[j++] - '0');
                    if (na != nb) return na < nb ? -1 : 1;
                }
                else
                {
                    if (a[i] != b[j]) return static_cast<unsigned char> (a[i]) < static_cast<unsigned char> (b[j]) ? -1 : 1;
                    ++i; ++j;
                }
            }
            return (i < a.size()) ? 1 : (j < b.size() ? -1 : 0);
        }
        [[nodiscard]] size_t hashCode() const noexcept { return std::hash<std::string>{} (data); }
        [[nodiscard]] int64 hashCode64() const noexcept
        {
            uint64_t h = 14695981039346656037ull;
            for (unsigned char c : data) { h ^= c; h *= 1099511628211ull; }
            return static_cast<int64> (h);
        }

        String& operator+= (const String& o) { data += o.data; return *this; }
        String& operator+= (const char* s)   { if (s) data += s; return *this; }
        String& operator+= (char c)          { data.push_back (c); return *this; }
        String& operator+= (torq_wchar c)    { *this += charToString (c); return *this; }
        String& operator<< (const String& o) { data += o.data; return *this; }
        String& operator<< (const char* s)   { if (s) data += s; return *this; }
        String& operator<< (char c)          { data.push_back (c); return *this; }
        String& operator<< (torq_wchar c)    { *this += charToString (c); return *this; }
        String& operator<< (int v)           { data += std::to_string (v); return *this; }
        String& operator<< (int64 v)         { data += std::to_string (v); return *this; }
        String& operator<< (uint32 v)        { data += std::to_string (v); return *this; }
        String& operator<< (size_t v)        { data += std::to_string (v); return *this; }
        String& operator<< (double v)        { data += String (v).data; return *this; }

        friend String operator+ (const String& a, const String& b) { return String (a.data + b.data); }
        friend String operator+ (const char* a, const String& b)   { return String (std::string (a ? a : "") + b.data); }
        friend String operator+ (const String& a, const char* b)   { return String (a.data + std::string (b ? b : "")); }
        friend String operator+ (const String& a, char b)          { return String (a.data + b); }
        friend String operator+ (char a, const String& b)          { return String (std::string (1, a) + b.data); }
        friend bool operator== (const String& a, const String& b) noexcept { return a.data == b.data; }
        friend bool operator!= (const String& a, const String& b) noexcept { return a.data != b.data; }
        friend bool operator== (const String& a, const char* b) noexcept   { return a.data == (b ? b : ""); }
        friend bool operator!= (const String& a, const char* b) noexcept   { return a.data != (b ? b : ""); }
        friend bool operator== (const char* a, const String& b) noexcept   { return (a ? a : "") == b.data; }
        friend bool operator!= (const char* a, const String& b) noexcept   { return (a ? a : "") != b.data; }
        friend bool operator<  (const String& a, const String& b) noexcept { return a.data < b.data; }
        friend bool operator<= (const String& a, const String& b) noexcept { return a.data <= b.data; }
        friend bool operator>  (const String& a, const String& b) noexcept { return a.data > b.data; }
        friend bool operator>= (const String& a, const String& b) noexcept { return a.data >= b.data; }
        friend std::ostream& operator<< (std::ostream& os, const String& s) { return os << s.data; }

    private:
        std::string data;

        void formatFloat (double v, int precision = 15)
        {
            if (std::isnan (v)) { data = "nan"; return; }
            if (std::isinf (v)) { data = v < 0 ? "-inf" : "inf"; return; }
            std::ostringstream os;
            os << std::setprecision (precision) << v;
            data = os.str();
        }

        [[nodiscard]] size_t utf8CodePointCount() const noexcept
        {
            size_t count = 0;
            for (unsigned char c : data)
                if ((c & 0xc0) != 0x80) ++count;
            return count;
        }

        [[nodiscard]] size_t codePointToByteOffset (int cpIndex) const noexcept
        {
            size_t bytePos = 0;
            int cp = 0;
            while (bytePos < data.size() && cp < cpIndex)
            {
                ++bytePos;
                while (bytePos < data.size() && (static_cast<unsigned char> (data[bytePos]) & 0xc0) == 0x80)
                    ++bytePos;
                ++cp;
            }
            return bytePos;
        }

        [[nodiscard]] int byteOffsetToCodePoint (size_t bytePos) const noexcept
        {
            int cp = 0;
            const size_t lim = std::min (bytePos, data.size());
            for (size_t i = 0; i < lim; ++i)
                if ((static_cast<unsigned char> (data[i]) & 0xc0) != 0x80) ++cp;
            return cp;
        }
    };
}

namespace std
{
    template <>
    struct hash<torq::String>
    {
        size_t operator() (const torq::String& s) const noexcept { return s.hashCode(); }
    };
}

namespace torq
{

    //==========================================================================
    // Containers: Array, OwnedArray, StringArray, StringPairArray, MemoryBlock, BigInteger, SparseSet, HeapBlock
    template <typename T>
    class Array
    {
    public:
        Array() = default;
        Array (std::initializer_list<T> init) : vec (init) {}
        template <typename It> Array (It first, It last) : vec (first, last) {}

        void add (T v) { vec.push_back (std::move (v)); }
        template <typename... Args>
        void add (T first, Args&&... rest) { vec.push_back (std::move (first)); (vec.push_back (std::forward<Args> (rest)), ...); }
        bool addIfNotAlreadyThere (const T& v) { if (contains (v)) return false; vec.push_back (v); return true; }
        void addArray (const Array& o) { vec.insert (vec.end(), o.vec.begin(), o.vec.end()); }
        void addArray (const T* ptr, int count) { if (ptr && count > 0) vec.insert (vec.end(), ptr, ptr + count); }
        void insert (int idx, T v) { vec.insert (vec.begin() + jlimit (0, size(), idx), std::move (v)); }
        void set (int idx, T v)
        {
            if (idx >= 0 && idx < size()) vec[static_cast<size_t> (idx)] = std::move (v);
            else if (idx == size()) vec.push_back (std::move (v));
        }
        void remove (int idx) { if (idx >= 0 && idx < size()) vec.erase (vec.begin() + idx); }
        void removeRange (int start, int count)
        {
            const int s = jlimit (0, size(), start);
            const int e = jlimit (s, size(), start + jmax (0, count));
            vec.erase (vec.begin() + s, vec.begin() + e);
        }
        void removeFirstMatchingValue (const T& v)
        {
            if (auto it = std::find (vec.begin(), vec.end(), v); it != vec.end()) vec.erase (it);
        }
        void removeAllInstancesOf (const T& v)
        {
            vec.erase (std::remove (vec.begin(), vec.end(), v), vec.end());
        }
        void removeLast (int n = 1)
        {
            n = jlimit (0, size(), n);
            vec.resize (static_cast<size_t> (size() - n));
        }
        void swap (int a, int b) { if (isPositiveAndBelow (a, size()) && isPositiveAndBelow (b, size())) std::swap (vec[static_cast<size_t> (a)], vec[static_cast<size_t> (b)]); }
        void swapWith (Array& o) noexcept { vec.swap (o.vec); }
        void clear() { vec.clear(); }
        void clearQuick() { vec.clear(); }
        void resize (int n) { vec.resize (static_cast<size_t> (jmax (0, n))); }
        void ensureStorageAllocated (int n) { vec.reserve (static_cast<size_t> (jmax (0, n))); }
        void sort() { std::sort (vec.begin(), vec.end()); }
        template <typename Cmp> void sort (Cmp&& cmp)
        {
            std::sort (vec.begin(), vec.end(), [&cmp] (const T& a, const T& b) { return cmp.compareElements (a, b) < 0; });
        }

        [[nodiscard]] int size() const noexcept    { return static_cast<int> (vec.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return vec.empty(); }
        [[nodiscard]] bool contains (const T& v) const { return std::find (vec.begin(), vec.end(), v) != vec.end(); }
        [[nodiscard]] int indexOf (const T& v) const
        {
            auto it = std::find (vec.begin(), vec.end(), v);
            return it == vec.end() ? -1 : static_cast<int> (it - vec.begin());
        }
        [[nodiscard]] T& getReference (int idx)             { return vec[static_cast<size_t> (idx)]; }
        [[nodiscard]] const T& getReference (int idx) const { return vec[static_cast<size_t> (idx)]; }
        [[nodiscard]] T getUnchecked (int idx) const        { return vec[static_cast<size_t> (idx)]; }
        [[nodiscard]] T operator[] (int idx) const          { return (idx >= 0 && idx < size()) ? vec[static_cast<size_t> (idx)] : T {}; }
        [[nodiscard]] T getFirst() const                    { return vec.empty() ? T {} : vec.front(); }
        [[nodiscard]] T getLast() const                     { return vec.empty() ? T {} : vec.back(); }
        [[nodiscard]] T* getRawDataPointer() noexcept       { return vec.data(); }
        [[nodiscard]] const T* getRawDataPointer() const noexcept { return vec.data(); }

        auto begin() noexcept       { return vec.begin(); }
        auto end() noexcept         { return vec.end(); }
        auto begin() const noexcept { return vec.begin(); }
        auto end() const noexcept   { return vec.end(); }
        bool operator== (const Array& o) const { return vec == o.vec; }
        bool operator!= (const Array& o) const { return vec != o.vec; }

    private:
        std::vector<T> vec;
    };

    template <typename T>
    class OwnedArray
    {
    public:
        OwnedArray() = default;
        OwnedArray (const OwnedArray&) = delete;
        OwnedArray& operator= (const OwnedArray&) = delete;
        OwnedArray (OwnedArray&&) noexcept = default;
        OwnedArray& operator= (OwnedArray&&) noexcept = default;

        T* add (T* ptr) { vec.push_back (ptr); return ptr; }
        T* add (std::unique_ptr<T> ptr) { T* raw = ptr.release(); vec.push_back (raw); return raw; }
        T* insert (int idx, T* ptr) { vec.insert (vec.begin() + jlimit (0, size(), idx), ptr); return ptr; }
        T* set (int idx, T* ptr, bool deleteOld = true)
        {
            if (isPositiveAndBelow (idx, size()))
            {
                if (deleteOld) delete vec[static_cast<size_t> (idx)];
                vec[static_cast<size_t> (idx)] = ptr;
            }
            else vec.push_back (ptr);
            return ptr;
        }
        void remove (int idx, bool deleteObj = true)
        {
            if (! isPositiveAndBelow (idx, size())) return;
            if (deleteObj) delete vec[static_cast<size_t> (idx)];
            vec.erase (vec.begin() + idx);
        }
        void removeObject (const T* ptr, bool deleteObj = true)
        {
            const int idx = indexOf (ptr);
            if (idx >= 0) remove (idx, deleteObj);
        }
        void clear (bool deleteObjects = true)
        {
            if (deleteObjects) for (T* p : vec) delete p;
            vec.clear();
        }
        ~OwnedArray() { clear (true); }

        [[nodiscard]] int size() const noexcept    { return static_cast<int> (vec.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return vec.empty(); }
        [[nodiscard]] int indexOf (const T* ptr) const noexcept
        {
            for (size_t i = 0; i < vec.size(); ++i) if (vec[i] == ptr) return static_cast<int> (i);
            return -1;
        }
        [[nodiscard]] bool contains (const T* ptr) const noexcept { return indexOf (ptr) >= 0; }
        [[nodiscard]] T* operator[] (int idx) const noexcept   { return isPositiveAndBelow (idx, size()) ? vec[static_cast<size_t> (idx)] : nullptr; }
        [[nodiscard]] T* getUnchecked (int idx) const noexcept { return vec[static_cast<size_t> (idx)]; }
        [[nodiscard]] T* getFirst() const noexcept { return vec.empty() ? nullptr : vec.front(); }
        [[nodiscard]] T* getLast() const noexcept  { return vec.empty() ? nullptr : vec.back(); }

        auto begin() noexcept       { return vec.begin(); }
        auto end() noexcept         { return vec.end(); }
        auto begin() const noexcept { return vec.begin(); }
        auto end() const noexcept   { return vec.end(); }

    private:
        std::vector<T*> vec;
    };

    class StringArray
    {
    public:
        StringArray() = default;
        StringArray (std::initializer_list<String> init) : items (init) {}
        StringArray (const String& single) { items.push_back (single); }
        StringArray (const char* const* ptr, int count) { for (int i = 0; i < count; ++i) items.emplace_back (ptr[i]); }
        StringArray (const String* ptr, int count) { for (int i = 0; i < count; ++i) items.push_back (ptr[i]); }

        static StringArray fromTokens (const String& text, bool preserveQuotedStrings)
        {
            StringArray out;
            out.addTokens (text, preserveQuotedStrings);
            return out;
        }
        static StringArray fromTokens (const String& text, const String& breakChars, const String& quoteChars)
        {
            StringArray out;
            out.addTokens (text, breakChars, quoteChars);
            return out;
        }
        static StringArray fromLines (const String& text)
        {
            StringArray out;
            for (const auto& l : tq::Str::splitLines (text.toStdString()))
                out.add (String (l));
            return out;
        }

        void add (String s) { items.push_back (std::move (s)); }
        bool addIfNotAlreadyThere (const String& s, bool ignoreCase = false)
        {
            if (contains (s, ignoreCase)) return false;
            items.push_back (s);
            return true;
        }
        void addArray (const StringArray& o) { items.insert (items.end(), o.items.begin(), o.items.end()); }
        void addArray (std::initializer_list<String> list) { items.insert (items.end(), list.begin(), list.end()); }
        void insert (int idx, String s) { items.insert (items.begin() + jlimit (0, size(), idx), std::move (s)); }
        void set (int idx, String s)
        {
            if (isPositiveAndBelow (idx, size())) items[static_cast<size_t> (idx)] = std::move (s);
            else if (idx == size()) items.push_back (std::move (s));
        }
        void clear() { items.clear(); }
        void remove (int idx) { if (isPositiveAndBelow (idx, size())) items.erase (items.begin() + idx); }
        void removeRange (int startIdx, int numberToRemove)
        {
            if (numberToRemove <= 0) return;
            const int s = jlimit (0, size(), startIdx);
            const int e = jlimit (s, size(), s + numberToRemove);
            items.erase (items.begin() + s, items.begin() + e);
        }
        void removeString (const String& s, bool ignoreCase = false)
        {
            items.erase (std::remove_if (items.begin(), items.end(), [&] (const String& it) {
                return ignoreCase ? it.equalsIgnoreCase (s) : (it == s);
            }), items.end());
        }
        void removeEmptyStrings (bool removeWhitespace = true)
        {
            items.erase (std::remove_if (items.begin(), items.end(), [removeWhitespace] (const String& s) {
                return removeWhitespace ? s.trim().isEmpty() : s.isEmpty();
            }), items.end());
        }
        void removeDuplicates (bool ignoreCase)
        {
            std::vector<String> uniq;
            for (const auto& s : items)
            {
                bool found = false;
                for (const auto& u : uniq)
                    if (ignoreCase ? u.equalsIgnoreCase (s) : (u == s)) { found = true; break; }
                if (! found) uniq.push_back (s);
            }
            items = std::move (uniq);
        }
        void trim() { for (auto& s : items) s = s.trim(); }
        void sort (bool ignoreCase)
        {
            std::sort (items.begin(), items.end(), [ignoreCase] (const String& a, const String& b) {
                return ignoreCase ? (a.compareIgnoreCase (b) < 0) : (a < b);
            });
        }
        void sortNatural()
        {
            std::sort (items.begin(), items.end(), [] (const String& a, const String& b) { return a.compareNatural (b) < 0; });
        }

        void addTokens (const String& text, bool preserveQuotedStrings)
        {
            const auto& s = text.toStdString();
            size_t i = 0;
            while (i < s.size())
            {
                while (i < s.size() && std::isspace (static_cast<unsigned char> (s[i]))) ++i;
                if (i >= s.size()) break;
                std::string tok;
                if (preserveQuotedStrings && (s[i] == '"' || s[i] == '\''))
                {
                    const char q = s[i];
                    tok.push_back (s[i++]);
                    while (i < s.size() && s[i] != q) tok.push_back (s[i++]);
                    if (i < s.size()) tok.push_back (s[i++]);
                }
                else
                {
                    while (i < s.size() && ! std::isspace (static_cast<unsigned char> (s[i]))) tok.push_back (s[i++]);
                }
                items.emplace_back (std::move (tok));
            }
        }

        void addTokens (const String& text, const String& breakChars, const String& quoteChars)
        {
            const auto& s = text.toStdString();
            const auto& brk = breakChars.toStdString();
            const auto& qt  = quoteChars.toStdString();
            std::string cur;
            char inQuote = 0;
            for (char c : s)
            {
                if (inQuote != 0)
                {
                    if (c == inQuote) inQuote = 0;
                    else cur.push_back (c);
                }
                else if (! qt.empty() && qt.find (c) != std::string::npos)
                {
                    inQuote = c;
                }
                else if (brk.find (c) != std::string::npos)
                {
                    items.emplace_back (std::move (cur));
                    cur.clear();
                }
                else
                {
                    cur.push_back (c);
                }
            }
            if (! cur.empty() || ! items.empty())
                items.emplace_back (std::move (cur));
        }

        void addLines (const String& text)
        {
            for (const auto& l : tq::Str::splitLines (text.toStdString()))
                items.emplace_back (l);
        }

        [[nodiscard]] int size() const noexcept     { return static_cast<int> (items.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return items.empty(); }
        [[nodiscard]] bool contains (const String& s, bool ignoreCase = false) const
        {
            for (const auto& it : items)
                if (ignoreCase ? it.equalsIgnoreCase (s) : (it == s)) return true;
            return false;
        }
        [[nodiscard]] int indexOf (const String& s, bool ignoreCase = false, int startIdx = 0) const
        {
            for (int i = jmax (0, startIdx); i < size(); ++i)
                if (ignoreCase ? items[static_cast<size_t> (i)].equalsIgnoreCase (s) : (items[static_cast<size_t> (i)] == s))
                    return i;
            return -1;
        }
        [[nodiscard]] String operator[] (int idx) const { return isPositiveAndBelow (idx, size()) ? items[static_cast<size_t> (idx)] : String(); }
        [[nodiscard]] String& getReference (int idx)             { return items[static_cast<size_t> (idx)]; }
        [[nodiscard]] const String& getReference (int idx) const { return items[static_cast<size_t> (idx)]; }
        [[nodiscard]] String joinIntoString (const String& sep, int startIdx = 0, int numItems = -1) const
        {
            std::string out;
            const int end = (numItems < 0) ? size() : jmin (size(), startIdx + numItems);
            for (int i = jmax (0, startIdx); i < end; ++i)
            {
                if (i > startIdx) out += sep.toStdString();
                out += items[static_cast<size_t> (i)].toStdString();
            }
            return String (std::move (out));
        }

        auto begin() noexcept       { return items.begin(); }
        auto end() noexcept         { return items.end(); }
        auto begin() const noexcept { return items.begin(); }
        auto end() const noexcept   { return items.end(); }
        bool operator== (const StringArray& o) const { return items == o.items; }
        bool operator!= (const StringArray& o) const { return items != o.items; }

    private:
        std::vector<String> items;
    };

    class StringPairArray
    {
    public:
        StringPairArray() noexcept : ignoreCase (true) {}
        explicit StringPairArray (bool ignoreCaseKeys) noexcept : ignoreCase (ignoreCaseKeys) {}
        StringPairArray (std::initializer_list<std::pair<String, String>> init) : ignoreCase (true)
        {
            for (const auto& [k, v] : init) set (k, v);
        }
        StringPairArray (const std::unordered_map<String, String>& m) : ignoreCase (true)
        {
            for (const auto& [k, v] : m) set (k, v);
        }
        StringPairArray (const std::map<String, String>& m) : ignoreCase (true)
        {
            for (const auto& [k, v] : m) set (k, v);
        }

        void set (const String& key, const String& val)
        {
            const int idx = keys.indexOf (key, ignoreCase);
            if (idx >= 0) values.getReference (idx) = val;
            else { keys.add (key); values.add (val); }
        }
        void remove (const String& key)
        {
            const int idx = keys.indexOf (key, ignoreCase);
            if (idx >= 0) { keys.remove (idx); values.remove (idx); }
        }
        [[nodiscard]] bool containsKey (const String& key) const { return keys.indexOf (key, ignoreCase) >= 0; }
        [[nodiscard]] String getValue (const String& key, const String& def) const
        {
            const int idx = keys.indexOf (key, ignoreCase);
            return idx >= 0 ? values[idx] : def;
        }
        [[nodiscard]] String operator[] (const String& key) const { return getValue (key, {}); }
        [[nodiscard]] int size() const noexcept { return keys.size(); }
        [[nodiscard]] const StringArray& getAllKeys() const noexcept { return keys; }
        [[nodiscard]] const StringArray& getAllValues() const noexcept { return values; }
        void clear() { keys.clear(); values.clear(); }

        struct Entry { String key; String value; };
        [[nodiscard]] std::vector<Entry> entries() const
        {
            std::vector<Entry> out;
            out.reserve (static_cast<size_t> (size()));
            for (int i = 0; i < size(); ++i) out.push_back ({ keys[i], values[i] });
            return out;
        }
        bool operator== (const StringPairArray& o) const { return keys == o.keys && values == o.values; }
        bool operator!= (const StringPairArray& o) const { return ! (*this == o); }

    private:
        bool ignoreCase = true;
        StringArray keys;
        StringArray values;
    };

    class MemoryBlock
    {
    public:
        MemoryBlock() = default;
        explicit MemoryBlock (size_t initialSize, bool zeroInit = false) : buf (initialSize, zeroInit ? 0 : 0) {}
        MemoryBlock (const void* data, size_t size)
        {
            if (data && size > 0)
            {
                buf.resize (size);
                std::memcpy (buf.data(), data, size);
            }
        }

        [[nodiscard]] void* getData() noexcept             { return buf.data(); }
        [[nodiscard]] const void* getData() const noexcept { return buf.data(); }
        [[nodiscard]] size_t getSize() const noexcept      { return buf.size(); }
        [[nodiscard]] bool isEmpty() const noexcept        { return buf.empty(); }
        [[nodiscard]] char& operator[] (size_t i) noexcept { return reinterpret_cast<char&> (buf[i]); }
        [[nodiscard]] char operator[] (size_t i) const noexcept { return static_cast<char> (buf[i]); }
        [[nodiscard]] char* begin() noexcept { return reinterpret_cast<char*> (buf.data()); }
        [[nodiscard]] char* end() noexcept   { return reinterpret_cast<char*> (buf.data() + buf.size()); }
        [[nodiscard]] const char* begin() const noexcept { return reinterpret_cast<const char*> (buf.data()); }
        [[nodiscard]] const char* end() const noexcept   { return reinterpret_cast<const char*> (buf.data() + buf.size()); }
        void setSize (size_t newSize, bool zeroNew = false) { buf.resize (newSize, zeroNew ? 0 : 0); }
        void ensureSize (size_t minSize, bool zeroNew = false) { if (buf.size() < minSize) setSize (minSize, zeroNew); }
        void reset() { buf.clear(); }
        void fillWith (uint8 v) { std::fill (buf.begin(), buf.end(), v); }
        void append (const void* data, size_t n)
        {
            if (! data || n == 0) return;
            const auto* b = static_cast<const uint8*> (data);
            buf.insert (buf.end(), b, b + n);
        }
        void replaceAll (const void* data, size_t n) { buf.clear(); append (data, n); }
        void copyFrom (const void* src, int destOff, size_t n)
        {
            if (! src || destOff < 0 || static_cast<size_t> (destOff) + n > buf.size()) return;
            std::memcpy (buf.data() + destOff, src, n);
        }
        void copyTo (void* dst, int srcOff, size_t n) const
        {
            if (! dst || srcOff < 0 || static_cast<size_t> (srcOff) + n > buf.size()) return;
            std::memcpy (dst, buf.data() + srcOff, n);
        }
        [[nodiscard]] String toString() const
        {
            if (buf.empty()) return {};
            const char* p = reinterpret_cast<const char*> (buf.data());
            size_t len = 0;
            while (len < buf.size() && p[len] != '\0') ++len;
            return String (p, len);
        }
        [[nodiscard]] String toBase64Encoding() const { return String (tq::WireFormat::encodeLegacyBase64 (buf)); }
        bool fromBase64Encoding (const String& s)
        {
            auto decoded = tq::WireFormat::decodeLegacyBase64 (s.toStdString());
            if (! decoded) return false;
            buf = std::move (*decoded);
            return true;
        }
        bool operator== (const MemoryBlock& o) const { return buf == o.buf; }
        bool operator!= (const MemoryBlock& o) const { return buf != o.buf; }

    private:
        std::vector<uint8> buf;
    };

    namespace Base64
    {
        [[nodiscard]] inline String toBase64 (const void* data, size_t numBytes)
        {
            return String (tq::WireFormat::encodeBase64 (std::span<const uint8_t> (static_cast<const uint8_t*> (data), numBytes)));
        }
        [[nodiscard]] inline String toBase64 (const String& text)
        {
            return toBase64 (text.toRawUTF8(), text.getNumBytesAsUTF8());
        }
        [[nodiscard]] inline bool convertFromBase64 (MemoryBlock& dest, const String& base64)
        {
            auto dec = tq::WireFormat::decodeBase64 (base64.toStdString());
            if (! dec) return false;
            dest.replaceAll (dec->data(), dec->size());
            return true;
        }
    }

    class BigInteger
    {
    public:
        BigInteger() = default;
        BigInteger (uint32 v) { if (v) words = { v }; }
        BigInteger (int v) { if (v > 0) words = { static_cast<uint32> (v) }; }
        BigInteger (uint64 v)
        {
            if (v)
            {
                words.push_back (static_cast<uint32> (v & 0xffffffffu));
                if (v >> 32) words.push_back (static_cast<uint32> (v >> 32));
            }
        }

        void clear() noexcept { words.clear(); }
        void setBit (int b, bool on = true)
        {
            if (b < 0) return;
            const size_t w = static_cast<size_t> (b >> 5);
            const uint32 mask = 1u << (b & 31);
            if (on)
            {
                if (w >= words.size()) words.resize (w + 1, 0);
                words[w] |= mask;
            }
            else if (w < words.size())
            {
                words[w] &= ~mask;
            }
        }
        void clearBit (int b) { setBit (b, false); }
        void setRange (int startBit, int numBits, bool on)
        {
            for (int i = 0; i < numBits; ++i) setBit (startBit + i, on);
        }
        [[nodiscard]] bool operator[] (int b) const noexcept
        {
            if (b < 0) return false;
            const size_t w = static_cast<size_t> (b >> 5);
            return w < words.size() && ((words[w] >> (b & 31)) & 1u) != 0;
        }
        [[nodiscard]] int countNumberOfSetBits() const noexcept
        {
            int c = 0;
            for (uint32 w : words) while (w) { w &= (w - 1); ++c; }
            return c;
        }
        [[nodiscard]] int getHighestBit() const noexcept
        {
            for (int w = static_cast<int> (words.size()) - 1; w >= 0; --w)
                if (words[static_cast<size_t> (w)] != 0)
                    for (int b = 31; b >= 0; --b)
                        if ((words[static_cast<size_t> (w)] >> b) & 1u) return w * 32 + b;
            return -1;
        }
        [[nodiscard]] int findNextSetBit (int startBit) const noexcept
        {
            const int hi = getHighestBit();
            for (int b = jmax (0, startBit); b <= hi; ++b)
                if ((*this)[b]) return b;
            return -1;
        }
        [[nodiscard]] bool isZero() const noexcept { return getHighestBit() < 0; }
        [[nodiscard]] uint64 toUint64() const noexcept
        {
            uint64 r = words.empty() ? 0 : words[0];
            if (words.size() > 1) r |= static_cast<uint64> (words[1]) << 32;
            return r;
        }
        [[nodiscard]] int toInteger() const noexcept { return static_cast<int> (toUint64()); }
        [[nodiscard]] String toString (int base) const
        {
            if (base == 2)
            {
                const int hi = getHighestBit();
                if (hi < 0) return "0";
                std::string s;
                for (int b = hi; b >= 0; --b) s.push_back ((*this)[b] ? '1' : '0');
                return String (std::move (s));
            }
            return String::toHexString (toUint64());
        }
        void parseString (const String& text, int base)
        {
            clear();
            if (base == 2)
            {
                const auto& s = text.toStdString();
                for (size_t i = 0; i < s.size(); ++i)
                    if (s[s.size() - 1 - i] == '1') setBit (static_cast<int> (i), true);
            }
            else
            {
                *this = BigInteger (static_cast<uint64> (text.getHexValue64()));
            }
        }
        bool operator== (const BigInteger& o) const noexcept
        {
            const int hi = jmax (getHighestBit(), o.getHighestBit());
            for (int b = 0; b <= hi; ++b) if ((*this)[b] != o[b]) return false;
            return true;
        }
        bool operator!= (const BigInteger& o) const noexcept { return ! (*this == o); }
        BigInteger& operator|= (const BigInteger& o)
        {
            if (o.words.size() > words.size()) words.resize (o.words.size(), 0);
            for (size_t i = 0; i < o.words.size(); ++i) words[i] |= o.words[i];
            return *this;
        }
        BigInteger& operator&= (const BigInteger& o)
        {
            const size_t n = jmin (words.size(), o.words.size());
            words.resize (n);
            for (size_t i = 0; i < n; ++i) words[i] &= o.words[i];
            return *this;
        }
        [[nodiscard]] BigInteger operator| (const BigInteger& o) const { BigInteger r (*this); r |= o; return r; }
        [[nodiscard]] BigInteger operator& (const BigInteger& o) const { BigInteger r (*this); r &= o; return r; }

    private:
        std::vector<uint32> words;
    };

    template <typename T>
    class SparseSet
    {
    public:
        void clear() { ranges.clear(); }
        [[nodiscard]] bool isEmpty() const noexcept { return ranges.empty(); }
        [[nodiscard]] int size() const noexcept
        {
            int total = 0;
            for (const auto& r : ranges) total += static_cast<int> (r.getLength());
            return total;
        }
        [[nodiscard]] int getNumRanges() const noexcept { return static_cast<int> (ranges.size()); }
        [[nodiscard]] Range<T> getRange (int idx) const noexcept { return ranges[static_cast<size_t> (idx)]; }
        [[nodiscard]] Range<T> getTotalRange() const noexcept
        {
            return ranges.empty() ? Range<T>() : Range<T> (ranges.front().getStart(), ranges.back().getEnd());
        }
        [[nodiscard]] bool contains (T v) const noexcept
        {
            for (const auto& r : ranges) if (r.contains (v)) return true;
            return false;
        }
        [[nodiscard]] T operator[] (int index) const noexcept
        {
            int cur = index;
            for (const auto& r : ranges)
            {
                const int len = static_cast<int> (r.getLength());
                if (cur < len) return static_cast<T> (r.getStart() + cur);
                cur -= len;
            }
            return T {};
        }
        void addRange (Range<T> r)
        {
            if (r.isEmpty()) return;
            ranges.push_back (r);
            normalize();
        }
        void removeRange (Range<T> r)
        {
            if (r.isEmpty()) return;
            std::vector<Range<T>> next;
            for (const auto& x : ranges)
            {
                if (x.getEnd() <= r.getStart() || x.getStart() >= r.getEnd()) { next.push_back (x); continue; }
                if (x.getStart() < r.getStart()) next.push_back ({ x.getStart(), r.getStart() });
                if (x.getEnd() > r.getEnd()) next.push_back ({ r.getEnd(), x.getEnd() });
            }
            ranges = std::move (next);
        }
        bool operator== (const SparseSet& o) const noexcept { return ranges == o.ranges; }
        bool operator!= (const SparseSet& o) const noexcept { return ranges != o.ranges; }

    private:
        std::vector<Range<T>> ranges;
        void normalize()
        {
            std::sort (ranges.begin(), ranges.end(), [] (const Range<T>& a, const Range<T>& b) { return a.getStart() < b.getStart(); });
            std::vector<Range<T>> merged;
            for (const auto& r : ranges)
            {
                if (! merged.empty() && r.getStart() <= merged.back().getEnd())
                    merged.back() = Range<T> (merged.back().getStart(), jmax (merged.back().getEnd(), r.getEnd()));
                else
                    merged.push_back (r);
            }
            ranges = std::move (merged);
        }
    };

    template <typename T>
    class HeapBlock
    {
    public:
        HeapBlock() = default;
        explicit HeapBlock (size_t count, bool clearMem = false) { allocate (count, clearMem); }
        void allocate (size_t count, bool clearMem) { buf.resize (count); if (clearMem) std::fill (buf.begin(), buf.end(), T {}); }
        void realloc (size_t count) { buf.resize (count); }
        void free() { buf.clear(); }
        [[nodiscard]] T* getData() noexcept { return buf.data(); }
        [[nodiscard]] const T* getData() const noexcept { return buf.data(); }
        operator T*() noexcept { return buf.data(); }
        operator const T*() const noexcept { return buf.data(); }
        T& operator[] (size_t i) noexcept { return buf[i]; }
        const T& operator[] (size_t i) const noexcept { return buf[i]; }
    private:
        std::vector<T> buf;
    };

    //==========================================================================
    // Result
    class Result
    {
    public:
        static Result ok() { return {}; }
        static Result fail (const String& err) { Result r; r.error = err.isEmpty() ? String ("Unknown error") : err; return r; }
        [[nodiscard]] bool wasOk() const noexcept { return error.isEmpty(); }
        [[nodiscard]] bool failed() const noexcept { return ! error.isEmpty(); }
        [[nodiscard]] explicit operator bool() const noexcept { return wasOk(); }
        [[nodiscard]] const String& getErrorMessage() const noexcept { return error; }
    private:
        String error;
    };

    //==========================================================================
    // Identifier, NamedValueSet, DynamicObject, var, JSON (backed by tq::JsonValue)
    class Identifier
    {
    public:
        Identifier() = default;
        Identifier (const char* s) : name (s ? s : "") {}
        Identifier (const String& s) : name (s) {}
        [[nodiscard]] const String& toString() const noexcept { return name; }
        [[nodiscard]] bool isValid() const noexcept { return name.isNotEmpty(); }
        [[nodiscard]] bool isNull() const noexcept  { return name.isEmpty(); }
        bool operator== (const Identifier& o) const noexcept { return name == o.name; }
        bool operator!= (const Identifier& o) const noexcept { return name != o.name; }
        bool operator<  (const Identifier& o) const noexcept { return name < o.name; }
    private:
        String name;
    };

    class DynamicObject;
    class NamedValueSet;

    class var
    {
    public:
        struct VoidTag {};
        using Storage = std::variant<VoidTag, bool, int, int64, double, String, Array<var>, std::shared_ptr<DynamicObject>>;

        var() = default;
        var (bool b) : val (b) {}
        var (int v) : val (v) {}
        var (int64 v) : val (v) {}
        var (float v) : val (static_cast<double> (v)) {}
        var (double v) : val (v) {}
        var (const char* s) : val (String (s)) {}
        var (const String& s) : val (s) {}
        var (String&& s) : val (std::move (s)) {}
        var (const StringArray& sa)
        {
            Array<var> arr;
            for (const auto& s : sa) arr.add (var (s));
            val = std::move (arr);
        }
        var (const Array<var>& arr) : val (arr) {}
        var (Array<var>&& arr) : val (std::move (arr)) {}
        var (DynamicObject* obj) : val (std::shared_ptr<DynamicObject> (obj)) {}
        var (std::shared_ptr<DynamicObject> obj) : val (std::move (obj)) {}

        static var undefined() { return {}; }

        [[nodiscard]] bool isVoid() const noexcept      { return std::holds_alternative<VoidTag> (val); }
        [[nodiscard]] bool isUndefined() const noexcept { return isVoid(); }
        [[nodiscard]] bool isBool() const noexcept      { return std::holds_alternative<bool> (val); }
        [[nodiscard]] bool isInt() const noexcept       { return std::holds_alternative<int> (val); }
        [[nodiscard]] bool isInt64() const noexcept     { return std::holds_alternative<int64> (val); }
        [[nodiscard]] bool isDouble() const noexcept    { return std::holds_alternative<double> (val); }
        [[nodiscard]] bool isString() const noexcept    { return std::holds_alternative<String> (val); }
        [[nodiscard]] bool isArray() const noexcept     { return std::holds_alternative<Array<var>> (val); }
        [[nodiscard]] bool isObject() const noexcept    { return std::holds_alternative<std::shared_ptr<DynamicObject>> (val) && std::get<std::shared_ptr<DynamicObject>> (val) != nullptr; }

        operator bool() const noexcept
        {
            if (auto* b = std::get_if<bool> (&val)) return *b;
            if (auto* i = std::get_if<int> (&val)) return *i != 0;
            if (auto* i64 = std::get_if<int64> (&val)) return *i64 != 0;
            if (auto* d = std::get_if<double> (&val)) return *d != 0.0;
            if (auto* s = std::get_if<String> (&val)) return s->isNotEmpty() && ! s->equalsIgnoreCase ("false") && *s != "0";
            return false;
        }
        operator int() const noexcept
        {
            if (auto* i = std::get_if<int> (&val)) return *i;
            if (auto* i64 = std::get_if<int64> (&val)) return static_cast<int> (*i64);
            if (auto* d = std::get_if<double> (&val)) return static_cast<int> (*d);
            if (auto* b = std::get_if<bool> (&val)) return *b ? 1 : 0;
            if (auto* s = std::get_if<String> (&val)) return s->getIntValue();
            return 0;
        }
        operator int64() const noexcept
        {
            if (auto* i64 = std::get_if<int64> (&val)) return *i64;
            if (auto* i = std::get_if<int> (&val)) return *i;
            if (auto* d = std::get_if<double> (&val)) return static_cast<int64> (*d);
            if (auto* b = std::get_if<bool> (&val)) return *b ? 1 : 0;
            if (auto* s = std::get_if<String> (&val)) return s->getLargeIntValue();
            return 0;
        }
        operator double() const noexcept
        {
            if (auto* d = std::get_if<double> (&val)) return *d;
            if (auto* i = std::get_if<int> (&val)) return static_cast<double> (*i);
            if (auto* i64 = std::get_if<int64> (&val)) return static_cast<double> (*i64);
            if (auto* b = std::get_if<bool> (&val)) return *b ? 1.0 : 0.0;
            if (auto* s = std::get_if<String> (&val)) return s->getDoubleValue();
            return 0.0;
        }
        operator float() const noexcept { return static_cast<float> (static_cast<double> (*this)); }
        operator String() const { return toString(); }

        [[nodiscard]] String toString() const
        {
            if (auto* s = std::get_if<String> (&val)) return *s;
            if (auto* b = std::get_if<bool> (&val)) return *b ? "true" : "false";
            if (auto* i = std::get_if<int> (&val)) return String (*i);
            if (auto* i64 = std::get_if<int64> (&val)) return String (*i64);
            if (auto* d = std::get_if<double> (&val)) return String (*d);
            return {};
        }

        [[nodiscard]] Array<var>* getArray() noexcept { return std::get_if<Array<var>> (&val); }
        [[nodiscard]] const Array<var>* getArray() const noexcept { return std::get_if<Array<var>> (&val); }
        [[nodiscard]] DynamicObject* getDynamicObject() const noexcept
        {
            auto* p = std::get_if<std::shared_ptr<DynamicObject>> (&val);
            return p ? p->get() : nullptr;
        }

        [[nodiscard]] int size() const noexcept
        {
            if (auto* a = getArray()) return a->size();
            return 0;
        }
        void append (const var& item)
        {
            if (! isArray()) val = Array<var>();
            getArray()->add (item);
        }

        [[nodiscard]] const var& operator[] (int index) const noexcept
        {
            static const var empty;
            if (auto* a = getArray())
                if (isPositiveAndBelow (index, a->size()))
                    return a->getReference (index);
            return empty;
        }
        [[nodiscard]] const var& operator[] (const Identifier& prop) const noexcept;
        [[nodiscard]] const var& operator[] (const char* prop) const noexcept;
        [[nodiscard]] const var& operator[] (const String& prop) const noexcept;

        [[nodiscard]] bool hasProperty (const Identifier& prop) const noexcept;
        [[nodiscard]] const var& getProperty (const Identifier& prop, const var& def) const noexcept;

        bool equals (const var& o) const
        {
            if (isVoid() && o.isVoid()) return true;
            if (isString() && o.isString()) return toString() == o.toString();
            if (isBool() && o.isBool()) return static_cast<bool> (*this) == static_cast<bool> (o);
            if ((isInt() || isInt64() || isDouble()) && (o.isInt() || o.isInt64() || o.isDouble()))
                return exactlyEqual (static_cast<double> (*this), static_cast<double> (o));
            return false;
        }
        bool operator== (const var& o) const { return equals (o); }
        bool operator!= (const var& o) const { return ! equals (o); }

        static const var& emptyVar() noexcept { static const var e; return e; }

    private:
        Storage val { VoidTag {} };
    };

    class NamedValueSet
    {
    public:
        struct NamedValue
        {
            Identifier name;
            var value;
        };

        void set (const Identifier& name, const var& val)
        {
            for (auto& e : entries)
                if (e.name == name) { e.value = val; return; }
            entries.push_back ({ name, val });
        }
        [[nodiscard]] bool contains (const Identifier& name) const noexcept
        {
            for (const auto& e : entries) if (e.name == name) return true;
            return false;
        }
        [[nodiscard]] const var& operator[] (const Identifier& name) const noexcept
        {
            for (const auto& e : entries) if (e.name == name) return e.value;
            return var::emptyVar();
        }
        [[nodiscard]] int size() const noexcept { return static_cast<int> (entries.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return entries.empty(); }
        [[nodiscard]] Identifier getName (int index) const noexcept { return entries[static_cast<size_t> (index)].name; }
        [[nodiscard]] const var& getValueAt (int index) const noexcept { return entries[static_cast<size_t> (index)].value; }
        void clear() { entries.clear(); }

        [[nodiscard]] auto begin() noexcept       { return entries.begin(); }
        [[nodiscard]] auto end() noexcept         { return entries.end(); }
        [[nodiscard]] auto begin() const noexcept { return entries.begin(); }
        [[nodiscard]] auto end() const noexcept   { return entries.end(); }
        [[nodiscard]] std::vector<NamedValue>& raw() noexcept { return entries; }
        [[nodiscard]] const std::vector<NamedValue>& raw() const noexcept { return entries; }

    private:
        std::vector<NamedValue> entries;
    };

    class DynamicObject
    {
    public:
        struct Ptr : public std::shared_ptr<DynamicObject>
        {
            using std::shared_ptr<DynamicObject>::shared_ptr;
            Ptr() noexcept = default;
            Ptr (std::nullptr_t) noexcept : std::shared_ptr<DynamicObject> (nullptr) {}
            Ptr (DynamicObject* raw) : std::shared_ptr<DynamicObject> (raw) {}
            Ptr (std::shared_ptr<DynamicObject> sp) noexcept : std::shared_ptr<DynamicObject> (std::move (sp)) {}
        };

        DynamicObject() = default;
        virtual ~DynamicObject() = default;

        void setProperty (const Identifier& name, const var& value) { props.set (name, value); }
        [[nodiscard]] bool hasProperty (const Identifier& name) const noexcept { return props.contains (name); }
        [[nodiscard]] const var& getProperty (const Identifier& name) const noexcept { return props[name]; }
        [[nodiscard]] NamedValueSet& getProperties() noexcept { return props; }
        [[nodiscard]] const NamedValueSet& getProperties() const noexcept { return props; }
        void removeProperty (const Identifier& name)
        {
            auto& raw = props.raw();
            raw.erase (std::remove_if (raw.begin(), raw.end(), [&] (const auto& e) { return e.name == name; }), raw.end());
        }
        void clear() { props.clear(); }

    private:
        NamedValueSet props;
    };

    inline const var& var::operator[] (const Identifier& prop) const noexcept { return getProperty (prop, emptyVar()); }
    inline const var& var::operator[] (const char* prop) const noexcept       { return getProperty (Identifier (prop), emptyVar()); }
    inline const var& var::operator[] (const String& prop) const noexcept     { return getProperty (Identifier (prop), emptyVar()); }
    inline bool var::hasProperty (const Identifier& prop) const noexcept
    {
        if (auto* o = getDynamicObject()) return o->hasProperty (prop);
        return false;
    }
    inline const var& var::getProperty (const Identifier& prop, const var& def) const noexcept
    {
        if (auto* o = getDynamicObject())
            if (o->hasProperty (prop)) return o->getProperty (prop);
        return def;
    }

    namespace JSON
    {
        inline var fromJsonValue (const tq::JsonValue& j)
        {
            if (j.isNull()) return {};
            if (j.isBool()) return var (j.asBool());
            if (j.isInt())
            {
                const int64 i = j.asInt64();
                if (i >= std::numeric_limits<int>::min() && i <= std::numeric_limits<int>::max())
                    return var (static_cast<int> (i));
                return var (i);
            }
            if (j.isDouble()) return var (j.asDouble());
            if (j.isString()) return var (String (j.asString()));
            if (j.isArray())
            {
                Array<var> arr;
                for (const auto& el : j.asArray()) arr.add (fromJsonValue (el));
                return var (std::move (arr));
            }
            if (j.isObject())
            {
                auto obj = std::make_shared<DynamicObject>();
                for (const auto& [k, v] : j.asObject())
                    obj->setProperty (Identifier (String (k)), fromJsonValue (v));
                return var (std::move (obj));
            }
            return {};
        }

        inline tq::JsonValue toJsonValue (const var& v)
        {
            if (v.isVoid()) return tq::JsonValue (nullptr);
            if (v.isBool()) return tq::JsonValue (static_cast<bool> (v));
            if (v.isInt() || v.isInt64() || v.isDouble()) return tq::JsonValue (static_cast<double> (v));
            if (v.isString()) return tq::JsonValue (v.toString().toStdString());
            if (auto* arr = v.getArray())
            {
                tq::JsonValue::Array a;
                for (const auto& el : *arr) a.push_back (toJsonValue (el));
                return tq::JsonValue (std::move (a));
            }
            if (auto* obj = v.getDynamicObject())
            {
                tq::JsonValue::Object o;
                for (const auto& e : obj->getProperties().raw())
                    o.emplace_back (e.name.toString().toStdString(), toJsonValue (e.value));
                return tq::JsonValue (std::move (o));
            }
            return tq::JsonValue (nullptr);
        }

        [[nodiscard]] inline var parse (const String& text)
        {
            auto parsed = tq::JsonValue::parse (text.toStdString());
            return parsed ? fromJsonValue (*parsed) : var();
        }
        inline Result parse (const String& text, var& resultOut)
        {
            std::string err;
            auto parsed = tq::JsonValue::parse (text.toStdString(), &err);
            if (! parsed) return Result::fail (String (err.empty() ? "Invalid JSON" : err));
            resultOut = fromJsonValue (*parsed);
            return Result::ok();
        }
        [[nodiscard]] inline var fromString (const String& text) { return parse (text); }
        [[nodiscard]] inline String toString (const var& v, bool allOnOneLine = false)
        {
            return String (toJsonValue (v).toString (allOnOneLine ? 0 : 2));
        }
    }
}
