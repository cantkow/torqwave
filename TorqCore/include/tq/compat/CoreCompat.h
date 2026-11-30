#pragma once

#include "tq/CoreTypes.h"
#include "tq/Deflate.h"
#include "tq/Events.h"
#include "tq/Json.h"
#include "tq/Math.h"
#include "tq/Socket.h"
#include "tq/WireFormat.h"
#include "tq/Xml.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>

#if defined(__APPLE__)
 #define TQ_MAC 1
 #define TQ_WINDOWS 0
 #define TQ_LINUX 0
#elif defined(_WIN32)
 #define TQ_MAC 0
 #define TQ_WINDOWS 1
 #define TQ_LINUX 0
#else
 #define TQ_MAC 0
 #define TQ_WINDOWS 0
 #define TQ_LINUX 1
#endif

#if defined(__aarch64__) || defined(_M_ARM64)
 #define TQ_ARM 1
#else
 #define TQ_ARM 0
#endif

#if !defined(NDEBUG)
 #define TQ_DEBUG 1
#else
 #define TQ_DEBUG 0
#endif

#define TQ_DECLARE_NON_COPYABLE(ClassName) \
    ClassName (const ClassName&) = delete; \
    ClassName& operator= (const ClassName&) = delete;

#define TQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ClassName) \
    TQ_DECLARE_NON_COPYABLE (ClassName)

#define TQ_DECLARE_WEAK_REFERENCEABLE(ClassName) \
    struct WeakRefMarker {};

#define TQ_ASSERT_MESSAGE_THREAD ((void) 0)

namespace tq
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
    using tq_wchar = uint32_t;

    template <typename T>
    [[nodiscard]] constexpr T jmin (T a, T b) noexcept { return a < b ? a : b; }
    template <typename T>
    [[nodiscard]] constexpr T jmin (T a, T b, T c) noexcept { return jmin (jmin (a, b), c); }
    template <typename T>
    [[nodiscard]] constexpr T jmax (T a, T b) noexcept { return a > b ? a : b; }
    template <typename T>
    [[nodiscard]] constexpr T jmax (T a, T b, T c) noexcept { return jmax (jmax (a, b), c); }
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
        static constexpr T pi      = static_cast<T> (3.14159265358979323846);
        static constexpr T twoPi   = static_cast<T> (6.28318530717958647692);
        static constexpr T halfPi  = static_cast<T> (1.57079632679489661923);
        static constexpr T euler   = static_cast<T> (2.71828182845904523536);
        static constexpr T sqrt2   = static_cast<T> (1.41421356237309504880);
    };

    namespace CharacterFunctions
    {
        [[nodiscard]] inline bool isLetterOrDigit (tq_wchar c) noexcept
        {
            return c < 128 && std::isalnum (static_cast<unsigned char> (c)) != 0;
        }
        [[nodiscard]] inline bool isDigit (tq_wchar c) noexcept
        {
            return c < 128 && std::isdigit (static_cast<unsigned char> (c)) != 0;
        }
        [[nodiscard]] inline bool isWhitespace (tq_wchar c) noexcept
        {
            return c < 128 && std::isspace (static_cast<unsigned char> (c)) != 0;
        }
        [[nodiscard]] inline tq_wchar toLowerCase (tq_wchar c) noexcept
        {
            return c < 128 ? static_cast<tq_wchar> (std::tolower (static_cast<unsigned char> (c))) : c;
        }
        [[nodiscard]] inline tq_wchar toUpperCase (tq_wchar c) noexcept
        {
            return c < 128 ? static_cast<tq_wchar> (std::toupper (static_cast<unsigned char> (c))) : c;
        }
    }

    //==========================================================================
    /** Clean-room UTF-8 String value type with rich ergonomic methods. */
    class String
    {
    public:
        String() = default;
        String (const char* s) : data (s ? s : "") {}
        String (const char* s, size_t n) : data (s ? std::string (s, n) : std::string()) {}
        String (std::string s) : data (std::move (s)) {}
        String (std::string_view sv) : data (sv) {}
        explicit String (int v) : data (std::to_string (v)) {}
        explicit String (unsigned int v) : data (std::to_string (v)) {}
        explicit String (long v) : data (std::to_string (v)) {}
        explicit String (unsigned long v) : data (std::to_string (v)) {}
        explicit String (long long v) : data (std::to_string (v)) {}
        explicit String (unsigned long long v) : data (std::to_string (v)) {}
        explicit String (float v) { std::ostringstream os; os << v; data = os.str(); }
        explicit String (double v) { std::ostringstream os; os << v; data = os.str(); }
        String (double v, int decimalPlaces)
        {
            std::ostringstream os;
            os << std::fixed << std::setprecision (jmax (0, decimalPlaces)) << v;
            data = os.str();
        }
        String (float v, int decimalPlaces) : String (static_cast<double> (v), decimalPlaces) {}

        [[nodiscard]] static String fromUTF8 (const char* s, int maxBytes = -1)
        {
            if (! s) return {};
            if (maxBytes < 0) return String (s);
            return String (std::string (s, strnlen (s, static_cast<size_t> (maxBytes))));
        }

        [[nodiscard]] static String charToString (tq_wchar c)
        {
            std::string s;
            if (c < 0x80) s.push_back (static_cast<char> (c));
            else if (c < 0x800) { s.push_back (static_cast<char> (0xc0 | (c >> 6))); s.push_back (static_cast<char> (0x80 | (c & 0x3f))); }
            else if (c < 0x10000) { s.push_back (static_cast<char> (0xe0 | (c >> 12))); s.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f))); s.push_back (static_cast<char> (0x80 | (c & 0x3f))); }
            else { s.push_back (static_cast<char> (0xf0 | (c >> 18))); s.push_back (static_cast<char> (0x80 | ((c >> 12) & 0x3f))); s.push_back (static_cast<char> (0x80 | ((c >> 6) & 0x3f))); s.push_back (static_cast<char> (0x80 | (c & 0x3f))); }
            return String (std::move (s));
        }

        [[nodiscard]] static String toHexString (int64 v) { std::ostringstream os; os << std::hex << v; return String (os.str()); }
        [[nodiscard]] static String toHexString (const void* ptr, int numBytes, int groupSize = 1)
        {
            static constexpr char kHex[] = "0123456789abcdef";
            const auto* b = static_cast<const uint8*> (ptr);
            std::string out;
            for (int i = 0; i < numBytes; ++i)
            {
                if (i > 0 && groupSize > 0 && (i % groupSize) == 0) out.push_back (' ');
                out.push_back (kHex[(b[i] >> 4) & 0xf]);
                out.push_back (kHex[b[i] & 0xf]);
            }
            return String (std::move (out));
        }

        [[nodiscard]] bool isEmpty() const noexcept    { return data.empty(); }
        [[nodiscard]] bool isNotEmpty() const noexcept { return ! data.empty(); }
        [[nodiscard]] int length() const noexcept      { return static_cast<int> (data.size()); }
        [[nodiscard]] size_t getNumBytesAsUTF8() const noexcept { return data.size(); }
        [[nodiscard]] const char* toRawUTF8() const noexcept    { return data.c_str(); }
        [[nodiscard]] const std::string& toStdString() const noexcept { return data; }
        [[nodiscard]] std::string_view view() const noexcept    { return data; }

        [[nodiscard]] char operator[] (int idx) const noexcept
        {
            return (idx >= 0 && static_cast<size_t> (idx) < data.size()) ? data[static_cast<size_t> (idx)] : '\0';
        }

        [[nodiscard]] String toLowerCase() const { return String (Str::toLower (data)); }
        [[nodiscard]] String toUpperCase() const { return String (Str::toUpper (data)); }
        [[nodiscard]] String trim() const        { return String (Str::trim (data)); }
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

        [[nodiscard]] bool equalsIgnoreCase (const String& o) const noexcept { return Str::equalsIgnoreCase (data, o.data); }
        [[nodiscard]] bool startsWith (const String& p) const noexcept       { return Str::startsWith (data, p.data); }
        [[nodiscard]] bool startsWithIgnoreCase (const String& p) const noexcept
        {
            return data.size() >= p.data.size() && Str::equalsIgnoreCase (std::string_view (data).substr (0, p.data.size()), p.data);
        }
        [[nodiscard]] bool endsWith (const String& s) const noexcept           { return Str::endsWith (data, s.data); }
        [[nodiscard]] bool endsWithIgnoreCase (const String& s) const noexcept { return Str::endsWithIgnoreCase (data, s.data); }
        [[nodiscard]] bool contains (const String& sub) const noexcept         { return data.find (sub.data) != std::string::npos; }
        [[nodiscard]] bool containsIgnoreCase (const String& sub) const noexcept { return Str::containsIgnoreCase (data, sub.data); }
        [[nodiscard]] bool containsChar (char c) const noexcept                { return data.find (c) != std::string::npos; }
        [[nodiscard]] bool containsAnyOf (const String& chars) const noexcept  { return data.find_first_of (chars.data) != std::string::npos; }
        [[nodiscard]] bool containsOnly (const String& chars) const noexcept   { return data.find_first_not_of (chars.data) == std::string::npos; }

        [[nodiscard]] int indexOf (const String& sub) const noexcept
        {
            const auto p = data.find (sub.data);
            return p == std::string::npos ? -1 : static_cast<int> (p);
        }
        [[nodiscard]] int indexOf (int startIdx, const String& sub) const noexcept
        {
            if (startIdx < 0 || static_cast<size_t> (startIdx) > data.size()) return -1;
            const auto p = data.find (sub.data, static_cast<size_t> (startIdx));
            return p == std::string::npos ? -1 : static_cast<int> (p);
        }
        [[nodiscard]] int indexOfChar (char c) const noexcept
        {
            const auto p = data.find (c);
            return p == std::string::npos ? -1 : static_cast<int> (p);
        }
        [[nodiscard]] int lastIndexOfChar (char c) const noexcept
        {
            const auto p = data.rfind (c);
            return p == std::string::npos ? -1 : static_cast<int> (p);
        }

        [[nodiscard]] String substring (int startIdx) const
        {
            if (startIdx <= 0) return *this;
            if (static_cast<size_t> (startIdx) >= data.size()) return {};
            return String (data.substr (static_cast<size_t> (startIdx)));
        }
        [[nodiscard]] String substring (int startIdx, int endIdx) const
        {
            const size_t s = static_cast<size_t> (jlimit (0, length(), startIdx));
            const size_t e = static_cast<size_t> (jlimit (0, length(), endIdx));
            if (e <= s) return {};
            return String (data.substr (s, e - s));
        }
        [[nodiscard]] String dropLastCharacters (int n) const { return substring (0, jmax (0, length() - n)); }
        [[nodiscard]] String upToFirstOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? toLowerCase().indexOf (sub.toLowerCase()) : indexOf (sub);
            if (idx < 0) return *this;
            return substring (0, includeSub ? idx + sub.length() : idx);
        }
        [[nodiscard]] String fromFirstOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const int idx = ignoreCase ? toLowerCase().indexOf (sub.toLowerCase()) : indexOf (sub);
            if (idx < 0) return {};
            return substring (includeSub ? idx : idx + sub.length());
        }
        [[nodiscard]] String fromLastOccurrenceOf (const String& sub, bool includeSub, bool ignoreCase) const
        {
            const std::string hay = ignoreCase ? Str::toLower (data) : data;
            const std::string ndl = ignoreCase ? Str::toLower (sub.data) : sub.data;
            const auto pos = hay.rfind (ndl);
            if (pos == std::string::npos) return *this;
            return substring (static_cast<int> (includeSub ? pos : pos + sub.data.size()));
        }
        [[nodiscard]] String replace (const String& from, const String& to) const
        {
            return String (Str::replaceAll (data, from.data, to.data));
        }
        [[nodiscard]] String paddedLeft (char padChar, int minLength) const
        {
            if (length() >= minLength) return *this;
            return String (std::string (static_cast<size_t> (minLength - length()), padChar) + data);
        }
        [[nodiscard]] String quoted (char q = '"') const { return String (std::string (1, q) + data + std::string (1, q)); }
        [[nodiscard]] String unquoted() const
        {
            if (data.size() >= 2 && ((data.front() == '"' && data.back() == '"') || (data.front() == '\'' && data.back() == '\'')))
                return String (data.substr (1, data.size() - 2));
            return *this;
        }

        [[nodiscard]] int getIntValue() const noexcept         { return static_cast<int> (Str::toInt64 (data, 0)); }
        [[nodiscard]] int64 getLargeIntValue() const noexcept  { return Str::toInt64 (data, 0); }
        [[nodiscard]] float getFloatValue() const noexcept     { return static_cast<float> (Str::toDouble (data, 0.0)); }
        [[nodiscard]] double getDoubleValue() const noexcept   { return Str::toDouble (data, 0.0); }
        [[nodiscard]] int getHexValue32() const noexcept
        {
            char* end = nullptr;
            return static_cast<int> (std::strtoul (data.c_str(), &end, 16));
        }
        [[nodiscard]] int compareNatural (const String& o) const noexcept
        {
            return Str::toLower (data).compare (Str::toLower (o.data));
        }

        String& operator+= (const String& o) { data += o.data; return *this; }
        String& operator+= (const char* s)   { if (s) data += s; return *this; }
        String& operator+= (char c)          { data.push_back (c); return *this; }
        String& operator<< (const String& o) { data += o.data; return *this; }
        String& operator<< (const char* s)   { if (s) data += s; return *this; }
        String& operator<< (char c)          { data.push_back (c); return *this; }
        String& operator<< (int v)           { data += std::to_string (v); return *this; }
        String& operator<< (int64 v)         { data += std::to_string (v); return *this; }
        String& operator<< (double v)        { data += String (v).data; return *this; }

        friend String operator+ (const String& a, const String& b) { return String (a.data + b.data); }
        friend String operator+ (const char* a, const String& b)   { return String (std::string (a ? a : "") + b.data); }
        friend String operator+ (const String& a, const char* b)   { return String (a.data + std::string (b ? b : "")); }
        friend bool operator== (const String& a, const String& b) noexcept { return a.data == b.data; }
        friend bool operator!= (const String& a, const String& b) noexcept { return a.data != b.data; }
        friend bool operator<  (const String& a, const String& b) noexcept { return a.data < b.data; }
        friend bool operator<= (const String& a, const String& b) noexcept { return a.data <= b.data; }
        friend bool operator>  (const String& a, const String& b) noexcept { return a.data > b.data; }
        friend bool operator>= (const String& a, const String& b) noexcept { return a.data >= b.data; }
        friend std::ostream& operator<< (std::ostream& os, const String& s) { return os << s.data; }

    private:
        std::string data;
    };

    //==========================================================================
    template <typename T>
    class Array
    {
    public:
        Array() = default;
        Array (std::initializer_list<T> init) : vec (init) {}

        void add (T v) { vec.push_back (std::move (v)); }
        void addIfNotAlreadyThere (const T& v) { if (! contains (v)) vec.push_back (v); }
        void addArray (const Array& o) { vec.insert (vec.end(), o.vec.begin(), o.vec.end()); }
        void insert (int idx, T v) { vec.insert (vec.begin() + jlimit (0, size(), idx), std::move (v)); }
        void set (int idx, T v)
        {
            if (idx >= 0 && idx < size()) vec[static_cast<size_t> (idx)] = std::move (v);
            else if (idx == size()) vec.push_back (std::move (v));
        }
        void remove (int idx) { if (idx >= 0 && idx < size()) vec.erase (vec.begin() + idx); }
        void removeFirstMatchingValue (const T& v)
        {
            if (auto it = std::find (vec.begin(), vec.end(), v); it != vec.end()) vec.erase (it);
        }
        void clear() { vec.clear(); }
        void resize (int n) { vec.resize (static_cast<size_t> (jmax (0, n))); }
        void ensureStorageAllocated (int n) { vec.reserve (static_cast<size_t> (jmax (0, n))); }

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

        T* add (T* ptr) { vec.emplace_back (ptr); return ptr; }
        T* add (std::unique_ptr<T> ptr) { T* raw = ptr.get(); vec.push_back (std::move (ptr)); return raw; }
        void remove (int idx) { if (idx >= 0 && idx < size()) vec.erase (vec.begin() + idx); }
        void clear() { vec.clear(); }
        [[nodiscard]] int size() const noexcept    { return static_cast<int> (vec.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return vec.empty(); }
        [[nodiscard]] T* operator[] (int idx) const noexcept { return (idx >= 0 && idx < size()) ? vec[static_cast<size_t> (idx)].get() : nullptr; }
        [[nodiscard]] T* getUnchecked (int idx) const noexcept { return vec[static_cast<size_t> (idx)].get(); }
        [[nodiscard]] T* getFirst() const noexcept { return vec.empty() ? nullptr : vec.front().get(); }
        [[nodiscard]] T* getLast() const noexcept  { return vec.empty() ? nullptr : vec.back().get(); }

        auto begin() noexcept       { return vec.begin(); }
        auto end() noexcept         { return vec.end(); }
        auto begin() const noexcept { return vec.begin(); }
        auto end() const noexcept   { return vec.end(); }

    private:
        std::vector<std::unique_ptr<T>> vec;
    };

    class StringArray
    {
    public:
        StringArray() = default;
        StringArray (std::initializer_list<String> init) : items (init) {}
        StringArray (const String& single) { items.push_back (single); }

        static StringArray fromTokens (const String& text, const String& breakChars, const String& quoteChars = {})
        {
            StringArray out;
            out.addTokens (text, breakChars, quoteChars);
            return out;
        }

        static StringArray fromLines (const String& text)
        {
            StringArray out;
            for (const auto& l : Str::splitLines (text.toStdString()))
                out.add (String (l));
            return out;
        }

        void add (String s) { items.push_back (std::move (s)); }
        void addIfNotAlreadyThere (const String& s, bool ignoreCase = false)
        {
            if (! contains (s, ignoreCase)) items.push_back (s);
        }
        void addArray (const StringArray& o) { items.insert (items.end(), o.items.begin(), o.items.end()); }
        void clear() { items.clear(); }
        void remove (int idx) { if (idx >= 0 && idx < size()) items.erase (items.begin() + idx); }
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
        void sort (bool ignoreCase)
        {
            std::sort (items.begin(), items.end(), [ignoreCase] (const String& a, const String& b) {
                return ignoreCase ? (Str::toLower (a.toStdString()) < Str::toLower (b.toStdString())) : (a < b);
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

        [[nodiscard]] int size() const noexcept     { return static_cast<int> (items.size()); }
        [[nodiscard]] bool isEmpty() const noexcept { return items.empty(); }
        [[nodiscard]] bool contains (const String& s, bool ignoreCase = false) const
        {
            for (const auto& it : items)
                if (ignoreCase ? it.equalsIgnoreCase (s) : (it == s)) return true;
            return false;
        }
        [[nodiscard]] int indexOf (const String& s, bool ignoreCase = false) const
        {
            for (size_t i = 0; i < items.size(); ++i)
                if (ignoreCase ? items[i].equalsIgnoreCase (s) : (items[i] == s)) return static_cast<int> (i);
            return -1;
        }
        [[nodiscard]] String operator[] (int idx) const { return (idx >= 0 && idx < size()) ? items[static_cast<size_t> (idx)] : String(); }
        [[nodiscard]] String& getReference (int idx) { return items[static_cast<size_t> (idx)]; }
        [[nodiscard]] String joinIntoString (const String& sep) const
        {
            std::string out;
            for (size_t i = 0; i < items.size(); ++i)
            {
                if (i > 0) out += sep.toStdString();
                out += items[i].toStdString();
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
        void set (const String& key, const String& val)
        {
            const int idx = keys.indexOf (key);
            if (idx >= 0) values.getReference (idx) = val;
            else { keys.add (key); values.add (val); }
        }
        [[nodiscard]] String getValue (const String& key, const String& def) const
        {
            const int idx = keys.indexOf (key);
            return idx >= 0 ? values[idx] : def;
        }
        [[nodiscard]] String operator[] (const String& key) const { return getValue (key, {}); }
        [[nodiscard]] int size() const noexcept { return keys.size(); }
        [[nodiscard]] const StringArray& getAllKeys() const noexcept { return keys; }
        [[nodiscard]] const StringArray& getAllValues() const noexcept { return values; }
        void clear() { keys.clear(); values.clear(); }

    private:
        StringArray keys;
        StringArray values;
    };

    //==========================================================================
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
        void setSize (size_t newSize, bool zeroNew = false) { buf.resize (newSize, zeroNew ? 0 : 0); }
        void reset() { buf.clear(); }
        void append (const void* data, size_t n)
        {
            if (! data || n == 0) return;
            const auto* b = static_cast<const uint8*> (data);
            buf.insert (buf.end(), b, b + n);
        }
        [[nodiscard]] String toString() const { return String (reinterpret_cast<const char*> (buf.data()), buf.size()); }
        [[nodiscard]] String toBase64Encoding() const { return String (WireFormat::encodeLegacyBase64 (buf)); }
        bool fromBase64Encoding (const String& s)
        {
            auto decoded = WireFormat::decodeLegacyBase64 (s.toStdString());
            if (! decoded) return false;
            buf = std::move (*decoded);
            return true;
        }
        bool operator== (const MemoryBlock& o) const { return buf == o.buf; }
        bool operator!= (const MemoryBlock& o) const { return buf != o.buf; }

    private:
        std::vector<uint8> buf;
    };

    //==========================================================================
    class BigInteger
    {
    public:
        BigInteger() = default;
        explicit BigInteger (uint64 v) : bits (v) {}

        void clear() noexcept { bits = 0; }
        void setBit (int b, bool on = true) noexcept
        {
            if (b >= 0 && b < 64) { if (on) bits |= (1ull << b); else bits &= ~(1ull << b); }
        }
        void setRange (int startBit, int numBits, bool on) noexcept
        {
            for (int i = 0; i < numBits; ++i) setBit (startBit + i, on);
        }
        [[nodiscard]] bool operator[] (int b) const noexcept { return b >= 0 && b < 64 && ((bits >> b) & 1ull) != 0; }
        [[nodiscard]] int countNumberOfSetBits() const noexcept
        {
            int c = 0; uint64 x = bits;
            while (x) { x &= (x - 1); ++c; }
            return c;
        }
        [[nodiscard]] int getHighestBit() const noexcept
        {
            for (int b = 63; b >= 0; --b) if ((*this)[b]) return b;
            return -1;
        }
        [[nodiscard]] bool isZero() const noexcept { return bits == 0; }
        [[nodiscard]] uint64 toUint64() const noexcept { return bits; }
        bool operator== (const BigInteger& o) const noexcept { return bits == o.bits; }
        bool operator!= (const BigInteger& o) const noexcept { return bits != o.bits; }

    private:
        uint64 bits = 0;
    };
}
