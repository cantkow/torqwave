#include "tq/Json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace tq
{
namespace
{
    const std::string kEmptyString;
    const JsonValue::Array kEmptyArray;
    const JsonValue::Object kEmptyObject;

    void appendUtf8 (std::string& out, uint32_t cp)
    {
        if (cp <= 0x7fu)
        {
            out.push_back (static_cast<char> (cp));
        }
        else if (cp <= 0x7ffu)
        {
            out.push_back (static_cast<char> (0xc0u | (cp >> 6)));
            out.push_back (static_cast<char> (0x80u | (cp & 0x3fu)));
        }
        else if (cp <= 0xffffu)
        {
            out.push_back (static_cast<char> (0xe0u | (cp >> 12)));
            out.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3fu)));
            out.push_back (static_cast<char> (0x80u | (cp & 0x3fu)));
        }
        else if (cp <= 0x10ffffu)
        {
            out.push_back (static_cast<char> (0xf0u | (cp >> 18)));
            out.push_back (static_cast<char> (0x80u | ((cp >> 12) & 0x3fu)));
            out.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3fu)));
            out.push_back (static_cast<char> (0x80u | (cp & 0x3fu)));
        }
    }

    void appendEscapedString (std::string& out, std::string_view s)
    {
        out.push_back ('"');
        for (unsigned char c : s)
        {
            switch (c)
            {
                case '"':  out.append ("\\\""); break;
                case '\\': out.append ("\\\\"); break;
                case '\b': out.append ("\\b");  break;
                case '\f': out.append ("\\f");  break;
                case '\n': out.append ("\\n");  break;
                case '\r': out.append ("\\r");  break;
                case '\t': out.append ("\\t");  break;
                default:
                    if (c < 0x20u)
                    {
                        char buf[8] {};
                        std::snprintf (buf, sizeof (buf), "\\u%04x", static_cast<unsigned> (c));
                        out.append (buf);
                    }
                    else
                    {
                        out.push_back (static_cast<char> (c));
                    }
                    break;
            }
        }
        out.push_back ('"');
    }

    class JsonParser
    {
    public:
        explicit JsonParser (std::string_view input) : src (input) {}

        std::optional<JsonValue> parseRoot (std::string* errorOut)
        {
            if (src.size() >= 3 && static_cast<uint8_t> (src[0]) == 0xef
                && static_cast<uint8_t> (src[1]) == 0xbb && static_cast<uint8_t> (src[2]) == 0xbf)
                pos = 3;

            skipWs();
            auto v = parseValue (errorOut, 0);
            if (! v)
                return std::nullopt;

            skipWs();
            if (pos != src.size())
            {
                if (errorOut) *errorOut = "Unexpected trailing characters after JSON root";
                return std::nullopt;
            }
            return v;
        }

    private:
        std::string_view src;
        size_t pos = 0;

        static constexpr int kMaxDepth = 512;

        void skipWs() noexcept
        {
            while (pos < src.size())
            {
                const char c = src[pos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                    ++pos;
                else
                    break;
            }
        }

        bool parseHex4 (uint16_t& out) noexcept
        {
            if (pos + 4 > src.size())
                return false;
            uint16_t val = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = src[pos + static_cast<size_t> (i)];
                val <<= 4;
                if (c >= '0' && c <= '9')      val |= static_cast<uint16_t> (c - '0');
                else if (c >= 'a' && c <= 'f') val |= static_cast<uint16_t> (10 + c - 'a');
                else if (c >= 'A' && c <= 'F') val |= static_cast<uint16_t> (10 + c - 'A');
                else return false;
            }
            pos += 4;
            out = val;
            return true;
        }

        std::optional<std::string> parseString (std::string* errorOut)
        {
            if (pos >= src.size() || src[pos] != '"')
            {
                if (errorOut) *errorOut = "Expected '\"'";
                return std::nullopt;
            }
            ++pos;
            std::string out;

            while (pos < src.size())
            {
                const unsigned char c = static_cast<unsigned char> (src[pos++]);
                if (c == '"')
                    return out;

                if (c < 0x20u)
                {
                    if (errorOut) *errorOut = "Unescaped control character in JSON string";
                    return std::nullopt;
                }

                if (c != '\\')
                {
                    out.push_back (static_cast<char> (c));
                    continue;
                }

                if (pos >= src.size())
                {
                    if (errorOut) *errorOut = "Unterminated escape in JSON string";
                    return std::nullopt;
                }

                const char esc = src[pos++];
                switch (esc)
                {
                    case '"':  out.push_back ('"');  break;
                    case '\\': out.push_back ('\\'); break;
                    case '/':  out.push_back ('/');  break;
                    case 'b':  out.push_back ('\b'); break;
                    case 'f':  out.push_back ('\f'); break;
                    case 'n':  out.push_back ('\n'); break;
                    case 'r':  out.push_back ('\r'); break;
                    case 't':  out.push_back ('\t'); break;
                    case 'u':
                    {
                        uint16_t u1 = 0;
                        if (! parseHex4 (u1))
                        {
                            if (errorOut) *errorOut = "Invalid \\uXXXX escape";
                            return std::nullopt;
                        }
                        if (u1 >= 0xd800u && u1 <= 0xdbffu)
                        {
                            if (pos + 2 > src.size() || src[pos] != '\\' || src[pos + 1] != 'u')
                            {
                                if (errorOut) *errorOut = "Missing low UTF-16 surrogate in JSON string";
                                return std::nullopt;
                            }
                            pos += 2;
                            uint16_t u2 = 0;
                            if (! parseHex4 (u2) || u2 < 0xdc00u || u2 > 0xdfffu)
                            {
                                if (errorOut) *errorOut = "Invalid low UTF-16 surrogate in JSON string";
                                return std::nullopt;
                            }
                            const uint32_t cp = 0x10000u + ((static_cast<uint32_t> (u1 - 0xd800u) << 10)
                                                            | static_cast<uint32_t> (u2 - 0xdc00u));
                            appendUtf8 (out, cp);
                        }
                        else
                        {
                            appendUtf8 (out, u1);
                        }
                        break;
                    }
                    default:
                        if (errorOut) *errorOut = "Invalid escape sequence in JSON string";
                        return std::nullopt;
                }
            }

            if (errorOut) *errorOut = "Unterminated JSON string";
            return std::nullopt;
        }

        std::optional<JsonValue> parseNumber (std::string* errorOut)
        {
            const size_t start = pos;
            if (pos < src.size() && src[pos] == '-')
                ++pos;

            if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
            {
                if (errorOut) *errorOut = "Invalid JSON number";
                return std::nullopt;
            }

            if (src[pos] == '0')
            {
                ++pos;
            }
            else
            {
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    ++pos;
            }

            bool isFloat = false;
            if (pos < src.size() && src[pos] == '.')
            {
                isFloat = true;
                ++pos;
                if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
                {
                    if (errorOut) *errorOut = "Expected digit after decimal point";
                    return std::nullopt;
                }
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    ++pos;
            }

            if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E'))
            {
                isFloat = true;
                ++pos;
                if (pos < src.size() && (src[pos] == '+' || src[pos] == '-'))
                    ++pos;
                if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
                {
                    if (errorOut) *errorOut = "Expected exponent digits";
                    return std::nullopt;
                }
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    ++pos;
            }

            const std::string_view token = src.substr (start, pos - start);
            if (! isFloat)
            {
                int64_t v = 0;
                auto res = std::from_chars (token.data(), token.data() + token.size(), v);
                if (res.ec == std::errc() && res.ptr == token.data() + token.size())
                    return JsonValue (v);
            }

            std::string tmp (token);
            char* end = nullptr;
            const double d = std::strtod (tmp.c_str(), &end);
            if (end != tmp.c_str() + tmp.size() || ! std::isfinite (d))
            {
                if (errorOut) *errorOut = "Numeric overflow in JSON";
                return std::nullopt;
            }
            return JsonValue (d);
        }

        std::optional<JsonValue> parseValue (std::string* errorOut, int depth)
        {
            if (depth > kMaxDepth)
            {
                if (errorOut) *errorOut = "JSON nesting depth exceeded";
                return std::nullopt;
            }

            skipWs();
            if (pos >= src.size())
            {
                if (errorOut) *errorOut = "Unexpected end of JSON input";
                return std::nullopt;
            }

            const char c = src[pos];
            if (c == '"')
            {
                auto s = parseString (errorOut);
                return s ? std::optional<JsonValue> (JsonValue (std::move (*s))) : std::nullopt;
            }
            if (c == '[')
            {
                ++pos;
                JsonValue::Array arr;
                skipWs();
                if (pos < src.size() && src[pos] == ']')
                {
                    ++pos;
                    return JsonValue (std::move (arr));
                }
                while (true)
                {
                    auto elem = parseValue (errorOut, depth + 1);
                    if (! elem)
                        return std::nullopt;
                    arr.push_back (std::move (*elem));
                    skipWs();
                    if (pos < src.size() && src[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < src.size() && src[pos] == ']')
                    {
                        ++pos;
                        return JsonValue (std::move (arr));
                    }
                    if (errorOut) *errorOut = "Expected ',' or ']' in JSON array";
                    return std::nullopt;
                }
            }
            if (c == '{')
            {
                ++pos;
                JsonValue::Object obj;
                skipWs();
                if (pos < src.size() && src[pos] == '}')
                {
                    ++pos;
                    return JsonValue (std::move (obj));
                }
                while (true)
                {
                    skipWs();
                    auto key = parseString (errorOut);
                    if (! key)
                        return std::nullopt;
                    skipWs();
                    if (pos >= src.size() || src[pos] != ':')
                    {
                        if (errorOut) *errorOut = "Expected ':' after JSON object key";
                        return std::nullopt;
                    }
                    ++pos;
                    auto val = parseValue (errorOut, depth + 1);
                    if (! val)
                        return std::nullopt;
                    obj.emplace_back (std::move (*key), std::move (*val));
                    skipWs();
                    if (pos < src.size() && src[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < src.size() && src[pos] == '}')
                    {
                        ++pos;
                        return JsonValue (std::move (obj));
                    }
                    if (errorOut) *errorOut = "Expected ',' or '}' in JSON object";
                    return std::nullopt;
                }
            }
            if (c == 't' && src.substr (pos, 4) == "true")  { pos += 4; return JsonValue (true); }
            if (c == 'f' && src.substr (pos, 5) == "false") { pos += 5; return JsonValue (false); }
            if (c == 'n' && src.substr (pos, 4) == "null")  { pos += 4; return JsonValue (nullptr); }
            if (c == '-' || (c >= '0' && c <= '9'))
                return parseNumber (errorOut);

            if (errorOut) *errorOut = "Unexpected character in JSON";
            return std::nullopt;
        }
    };
}

bool JsonValue::asBool (bool def) const noexcept
{
    if (const auto* b = std::get_if<bool> (&data)) return *b;
    return def;
}

int64_t JsonValue::asInt64 (int64_t def) const noexcept
{
    if (const auto* i = std::get_if<int64_t> (&data)) return *i;
    if (const auto* d = std::get_if<double> (&data))  return static_cast<int64_t> (*d);
    return def;
}

double JsonValue::asDouble (double def) const noexcept
{
    if (const auto* d = std::get_if<double> (&data))  return *d;
    if (const auto* i = std::get_if<int64_t> (&data)) return static_cast<double> (*i);
    return def;
}

const std::string& JsonValue::asString() const noexcept
{
    if (const auto* s = std::get_if<std::string> (&data)) return *s;
    return kEmptyString;
}

const JsonValue::Array& JsonValue::asArray() const noexcept
{
    if (const auto* a = std::get_if<Array> (&data)) return *a;
    return kEmptyArray;
}

const JsonValue::Object& JsonValue::asObject() const noexcept
{
    if (const auto* o = std::get_if<Object> (&data)) return *o;
    return kEmptyObject;
}

JsonValue::Array& JsonValue::asArrayMutable()
{
    if (! isArray()) data = Array {};
    return std::get<Array> (data);
}

JsonValue::Object& JsonValue::asObjectMutable()
{
    if (! isObject()) data = Object {};
    return std::get<Object> (data);
}

const JsonValue* JsonValue::find (std::string_view key) const noexcept
{
    if (const auto* o = std::get_if<Object> (&data))
        for (const auto& [k, v] : *o)
            if (k == key)
                return &v;
    return nullptr;
}

JsonValue* JsonValue::find (std::string_view key) noexcept
{
    if (auto* o = std::get_if<Object> (&data))
        for (auto& [k, v] : *o)
            if (k == key)
                return &v;
    return nullptr;
}

void JsonValue::set (std::string key, JsonValue value)
{
    auto& obj = asObjectMutable();
    for (auto& [k, v] : obj)
    {
        if (k == key)
        {
            v = std::move (value);
            return;
        }
    }
    obj.emplace_back (std::move (key), std::move (value));
}

std::optional<JsonValue> JsonValue::parse (std::string_view text, std::string* errorOut)
{
    JsonParser parser (text);
    return parser.parseRoot (errorOut);
}

void JsonValue::writeTo (std::string& out, int depth, int indentSpaces) const
{
    if (isNull())        { out.append ("null"); }
    else if (isBool())   { out.append (asBool() ? "true" : "false"); }
    else if (isInt())    { out.append (std::to_string (std::get<int64_t> (data))); }
    else if (isDouble())
    {
        const double d = std::get<double> (data);
        if (! std::isfinite (d)) { out.append ("null"); return; }
        char buf[64] {};
        std::snprintf (buf, sizeof (buf), "%.17g", d);
        out.append (buf);
    }
    else if (isString()) { appendEscapedString (out, std::get<std::string> (data)); }
    else if (isArray())
    {
        const auto& arr = std::get<Array> (data);
        out.push_back ('[');
        if (! arr.empty())
        {
            for (size_t i = 0; i < arr.size(); ++i)
            {
                if (i > 0) out.push_back (',');
                if (indentSpaces > 0)
                {
                    out.push_back ('\n');
                    out.append (static_cast<size_t> ((depth + 1) * indentSpaces), ' ');
                }
                arr[i].writeTo (out, depth + 1, indentSpaces);
            }
            if (indentSpaces > 0)
            {
                out.push_back ('\n');
                out.append (static_cast<size_t> (depth * indentSpaces), ' ');
            }
        }
        out.push_back (']');
    }
    else if (isObject())
    {
        const auto& obj = std::get<Object> (data);
        out.push_back ('{');
        if (! obj.empty())
        {
            for (size_t i = 0; i < obj.size(); ++i)
            {
                if (i > 0) out.push_back (',');
                if (indentSpaces > 0)
                {
                    out.push_back ('\n');
                    out.append (static_cast<size_t> ((depth + 1) * indentSpaces), ' ');
                }
                appendEscapedString (out, obj[i].first);
                out.append (indentSpaces > 0 ? ": " : ":");
                obj[i].second.writeTo (out, depth + 1, indentSpaces);
            }
            if (indentSpaces > 0)
            {
                out.push_back ('\n');
                out.append (static_cast<size_t> (depth * indentSpaces), ' ');
            }
        }
        out.push_back ('}');
    }
}

std::string JsonValue::toString (int indentSpaces) const
{
    std::string out;
    writeTo (out, 0, indentSpaces);
    return out;
}
}
