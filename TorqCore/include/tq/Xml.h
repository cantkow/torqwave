#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tq
{
    /** Clean-room XML 1.0 DOM element, parser, and serializer. */
    class XmlElement
    {
    public:
        struct Attribute
        {
            std::string name;
            std::string value;
        };

        explicit XmlElement (std::string tagName) : tag (std::move (tagName)) {}

        [[nodiscard]] const std::string& getTagName() const noexcept { return tag; }
        [[nodiscard]] bool hasTagName (std::string_view name) const noexcept { return tag == name; }

        // Attributes
        void setAttribute (std::string_view name, std::string_view value);
        void setAttribute (std::string_view name, int value);
        void setAttribute (std::string_view name, int64_t value);
        void setAttribute (std::string_view name, double value);
        void setAttribute (std::string_view name, bool value);

        [[nodiscard]] bool hasAttribute (std::string_view name) const noexcept;
        [[nodiscard]] std::string getStringAttribute (std::string_view name, std::string_view defaultValue = {}) const;
        [[nodiscard]] int getIntAttribute (std::string_view name, int defaultValue = 0) const noexcept;
        [[nodiscard]] int64_t getInt64Attribute (std::string_view name, int64_t defaultValue = 0) const noexcept;
        [[nodiscard]] double getDoubleAttribute (std::string_view name, double defaultValue = 0.0) const noexcept;
        [[nodiscard]] bool getBoolAttribute (std::string_view name, bool defaultValue = false) const noexcept;
        [[nodiscard]] const std::vector<Attribute>& getAttributes() const noexcept { return attributes; }

        // Text & children
        void addTextElement (std::string text);
        [[nodiscard]] bool isTextElement() const noexcept { return textNode; }
        [[nodiscard]] const std::string& getText() const noexcept { return textContent; }
        [[nodiscard]] std::string getAllSubText() const;

        XmlElement* addChild (std::unique_ptr<XmlElement> child);
        XmlElement* createChild (std::string tagName);
        [[nodiscard]] const std::vector<std::unique_ptr<XmlElement>>& getChildren() const noexcept { return children; }
        [[nodiscard]] const XmlElement* getChildByName (std::string_view name) const noexcept;
        [[nodiscard]] XmlElement* getChildByName (std::string_view name) noexcept;

        // Parsing & serialization
        [[nodiscard]] static std::unique_ptr<XmlElement> parse (std::string_view xmlText, std::string* errorOut = nullptr);
        [[nodiscard]] std::string toString (bool includeDeclaration = true, int indentSpaces = 2) const;

    private:
        std::string tag;
        bool textNode = false;
        std::string textContent;
        std::vector<Attribute> attributes;
        std::vector<std::unique_ptr<XmlElement>> children;

        void writeTo (std::string& out, int depth, int indentSpaces) const;
    };
}
