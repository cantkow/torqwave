#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace tq
{
    /** Clean-room RFC 8259 JSON value, parser, and serializer. */
    class JsonValue
    {
    public:
        using Array  = std::vector<JsonValue>;
        using Object = std::vector<std::pair<std::string, JsonValue>>;

        JsonValue() = default;
        JsonValue (std::nullptr_t) : data (std::monostate {}) {}
        JsonValue (bool b) : data (b) {}
        JsonValue (int i) : data (static_cast<int64_t> (i)) {}
        JsonValue (int64_t i) : data (i) {}
        JsonValue (double d) : data (d) {}
        JsonValue (const char* s) : data (std::string (s ? s : "")) {}
        JsonValue (std::string s) : data (std::move (s)) {}
        JsonValue (Array a) : data (std::move (a)) {}
        JsonValue (Object o) : data (std::move (o)) {}

        [[nodiscard]] bool isNull() const noexcept   { return std::holds_alternative<std::monostate> (data); }
        [[nodiscard]] bool isBool() const noexcept   { return std::holds_alternative<bool> (data); }
        [[nodiscard]] bool isInt() const noexcept    { return std::holds_alternative<int64_t> (data); }
        [[nodiscard]] bool isDouble() const noexcept { return std::holds_alternative<double> (data); }
        [[nodiscard]] bool isNumber() const noexcept { return isInt() || isDouble(); }
        [[nodiscard]] bool isString() const noexcept { return std::holds_alternative<std::string> (data); }
        [[nodiscard]] bool isArray() const noexcept  { return std::holds_alternative<Array> (data); }
        [[nodiscard]] bool isObject() const noexcept { return std::holds_alternative<Object> (data); }

        [[nodiscard]] bool asBool (bool def = false) const noexcept;
        [[nodiscard]] int64_t asInt64 (int64_t def = 0) const noexcept;
        [[nodiscard]] double asDouble (double def = 0.0) const noexcept;
        [[nodiscard]] const std::string& asString() const noexcept;
        [[nodiscard]] const Array& asArray() const noexcept;
        [[nodiscard]] const Object& asObject() const noexcept;
        [[nodiscard]] Array& asArrayMutable();
        [[nodiscard]] Object& asObjectMutable();

        [[nodiscard]] const JsonValue* find (std::string_view key) const noexcept;
        [[nodiscard]] JsonValue* find (std::string_view key) noexcept;
        void set (std::string key, JsonValue value);

        [[nodiscard]] static std::optional<JsonValue> parse (std::string_view text, std::string* errorOut = nullptr);
        [[nodiscard]] std::string toString (int indentSpaces = 0) const;

        bool operator== (const JsonValue& other) const = default;

    private:
        std::variant<std::monostate, bool, int64_t, double, std::string, Array, Object> data;

        void writeTo (std::string& out, int depth, int indentSpaces) const;
    };
}
