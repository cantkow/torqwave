#include "tq/Xml.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace tq
{
namespace
{
    bool isXmlSpace (char c) noexcept
    {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    bool isNameStart (unsigned char c) noexcept
    {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == ':' || c >= 0x80;
    }

    bool isNameChar (unsigned char c) noexcept
    {
        return isNameStart (c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
    }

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

    void appendEscaped (std::string& out, std::string_view text, bool isAttr)
    {
        for (char c : text)
        {
            switch (c)
            {
                case '&':  out.append ("&amp;");  break;
                case '<':  out.append ("&lt;");   break;
                case '>':  out.append ("&gt;");   break;
                case '"':  out.append (isAttr ? "&quot;" : "\""); break;
                case '\r': out.append ("&#13;");  break;
                case '\n': out.append (isAttr ? "&#10;" : "\n");  break;
                case '\t': out.append (isAttr ? "&#9;"  : "\t");  break;
                default:   out.push_back (c);     break;
            }
        }
    }

    class XmlParser
    {
    public:
        explicit XmlParser (std::string_view input) : src (input) {}

        std::unique_ptr<XmlElement> parseDocument (std::string* errorOut)
        {
            // Skip optional UTF-8 BOM
            if (src.size() >= 3 && static_cast<uint8_t> (src[0]) == 0xef
                && static_cast<uint8_t> (src[1]) == 0xbb && static_cast<uint8_t> (src[2]) == 0xbf)
                pos = 3;

            skipProlog();
            if (pos >= src.size() || src[pos] != '<')
                return fail (errorOut, "Expected root XML element");

            auto root = parseElement (errorOut, 0);
            if (! root)
                return nullptr;

            skipProlog();
            return root;
        }

    private:
        std::string_view src;
        size_t pos = 0;

        static constexpr int kMaxDepth = 512;

        std::unique_ptr<XmlElement> fail (std::string* errorOut, std::string msg)
        {
            if (errorOut != nullptr)
                *errorOut = std::move (msg);
            return nullptr;
        }

        void skipWhitespace()
        {
            while (pos < src.size() && isXmlSpace (src[pos]))
                ++pos;
        }

        bool startsWith (std::string_view prefix) const noexcept
        {
            return pos + prefix.size() <= src.size() && src.substr (pos, prefix.size()) == prefix;
        }

        void skipProlog()
        {
            while (pos < src.size())
            {
                skipWhitespace();
                if (startsWith ("<?"))
                {
                    const size_t end = src.find ("?>", pos + 2);
                    pos = (end == std::string_view::npos) ? src.size() : end + 2;
                }
                else if (startsWith ("<!--"))
                {
                    const size_t end = src.find ("-->", pos + 4);
                    pos = (end == std::string_view::npos) ? src.size() : end + 3;
                }
                else if (startsWith ("<!DOCTYPE"))
                {
                    int bracketDepth = 0;
                    pos += 9;
                    while (pos < src.size())
                    {
                        if (src[pos] == '[') ++bracketDepth;
                        else if (src[pos] == ']') --bracketDepth;
                        else if (src[pos] == '>' && bracketDepth <= 0) { ++pos; break; }
                        ++pos;
                    }
                }
                else
                {
                    break;
                }
            }
        }

        std::string parseName()
        {
            const size_t start = pos;
            if (pos < src.size() && isNameStart (static_cast<unsigned char> (src[pos])))
            {
                ++pos;
                while (pos < src.size() && isNameChar (static_cast<unsigned char> (src[pos])))
                    ++pos;
            }
            return std::string (src.substr (start, pos - start));
        }

        bool decodeEntity (std::string& out, std::string* errorOut)
        {
            // pos is at '&'
            const size_t semi = src.find (';', pos + 1);
            if (semi == std::string_view::npos || semi - pos > 16)
            {
                if (errorOut) *errorOut = "Unterminated XML entity";
                return false;
            }

            const std::string_view ent = src.substr (pos + 1, semi - pos - 1);
            if (ent == "amp")       out.push_back ('&');
            else if (ent == "lt")   out.push_back ('<');
            else if (ent == "gt")   out.push_back ('>');
            else if (ent == "quot") out.push_back ('"');
            else if (ent == "apos") out.push_back ('\'');
            else if (! ent.empty() && ent[0] == '#')
            {
                uint32_t cp = 0;
                int base = 10;
                size_t offset = 1;
                if (ent.size() >= 2 && (ent[1] == 'x' || ent[1] == 'X'))
                {
                    base = 16;
                    offset = 2;
                }
                const char* first = ent.data() + offset;
                const char* last  = ent.data() + ent.size();
                auto res = std::from_chars (first, last, cp, base);
                if (res.ec != std::errc() || res.ptr != last || cp == 0 || cp > 0x10ffffu)
                {
                    if (errorOut) *errorOut = "Invalid numeric XML character reference";
                    return false;
                }
                appendUtf8 (out, cp);
            }
            else
            {
                if (errorOut) *errorOut = "Unknown XML entity: &" + std::string (ent) + ";";
                return false;
            }

            pos = semi + 1;
            return true;
        }

        bool parseAttributeValue (std::string& out, std::string* errorOut)
        {
            if (pos >= src.size() || (src[pos] != '"' && src[pos] != '\''))
            {
                if (errorOut) *errorOut = "Expected quoted XML attribute value";
                return false;
            }
            const char quote = src[pos++];
            out.clear();

            while (pos < src.size() && src[pos] != quote)
            {
                if (src[pos] == '&')
                {
                    if (! decodeEntity (out, errorOut))
                        return false;
                }
                else
                {
                    out.push_back (src[pos++]);
                }
            }

            if (pos >= src.size() || src[pos] != quote)
            {
                if (errorOut) *errorOut = "Unterminated XML attribute value";
                return false;
            }
            ++pos;
            return true;
        }

        std::unique_ptr<XmlElement> parseElement (std::string* errorOut, int depth)
        {
            if (depth > kMaxDepth)
                return fail (errorOut, "XML nesting depth exceeded");

            if (pos >= src.size() || src[pos] != '<')
                return fail (errorOut, "Expected '<'");
            ++pos;

            auto name = parseName();
            if (name.empty())
                return fail (errorOut, "Expected XML tag name");

            auto elem = std::make_unique<XmlElement> (name);

            while (pos < src.size())
            {
                skipWhitespace();
                if (pos >= src.size())
                    return fail (errorOut, "Unexpected end of XML opening tag");
                if (startsWith ("/>"))
                {
                    pos += 2;
                    return elem;
                }
                if (src[pos] == '>')
                {
                    ++pos;
                    break;
                }

                auto attrName = parseName();
                if (attrName.empty())
                    return fail (errorOut, "Expected XML attribute name");

                skipWhitespace();
                if (pos >= src.size() || src[pos] != '=')
                    return fail (errorOut, "Expected '=' after XML attribute name");
                ++pos;
                skipWhitespace();

                std::string attrVal;
                if (! parseAttributeValue (attrVal, errorOut))
                    return nullptr;

                elem->setAttribute (attrName, attrVal);
            }

            // Parse children & text until matching </name>
            while (pos < src.size())
            {
                if (startsWith ("</"))
                {
                    pos += 2;
                    auto closeName = parseName();
                    skipWhitespace();
                    if (closeName != name || pos >= src.size() || src[pos] != '>')
                        return fail (errorOut, "Mismatched closing tag </" + closeName + "> for <" + name + ">");
                    ++pos;
                    return elem;
                }
                if (startsWith ("<!--"))
                {
                    const size_t end = src.find ("-->", pos + 4);
                    if (end == std::string_view::npos)
                        return fail (errorOut, "Unterminated XML comment");
                    pos = end + 3;
                }
                else if (startsWith ("<![CDATA["))
                {
                    const size_t end = src.find ("]]>", pos + 9);
                    if (end == std::string_view::npos)
                        return fail (errorOut, "Unterminated CDATA section");
                    elem->addTextElement (std::string (src.substr (pos + 9, end - (pos + 9))));
                    pos = end + 3;
                }
                else if (startsWith ("<?"))
                {
                    const size_t end = src.find ("?>", pos + 2);
                    if (end == std::string_view::npos)
                        return fail (errorOut, "Unterminated processing instruction");
                    pos = end + 2;
                }
                else if (src[pos] == '<')
                {
                    auto child = parseElement (errorOut, depth + 1);
                    if (! child)
                        return nullptr;
                    elem->addChild (std::move (child));
                }
                else
                {
                    std::string text;
                    while (pos < src.size() && src[pos] != '<')
                    {
                        if (src[pos] == '&')
                        {
                            if (! decodeEntity (text, errorOut))
                                return nullptr;
                        }
                        else
                        {
                            text.push_back (src[pos++]);
                        }
                    }

                    bool allSpace = true;
                    for (char c : text)
                    {
                        if (! isXmlSpace (c)) { allSpace = false; break; }
                    }
                    if (! allSpace)
                        elem->addTextElement (std::move (text));
                }
            }

            return fail (errorOut, "Unclosed XML element <" + name + ">");
        }
    };
}

void XmlElement::setAttribute (std::string_view name, std::string_view value)
{
    for (auto& a : attributes)
    {
        if (a.name == name)
        {
            a.value = std::string (value);
            return;
        }
    }
    attributes.push_back ({ std::string (name), std::string (value) });
}

void XmlElement::setAttribute (std::string_view name, int value)
{
    setAttribute (name, std::to_string (value));
}

void XmlElement::setAttribute (std::string_view name, int64_t value)
{
    setAttribute (name, std::to_string (value));
}

void XmlElement::setAttribute (std::string_view name, double value)
{
    char buf[64] {};
    std::snprintf (buf, sizeof (buf), "%.17g", value);
    setAttribute (name, std::string_view (buf));
}

void XmlElement::setAttribute (std::string_view name, bool value)
{
    setAttribute (name, value ? std::string_view ("1") : std::string_view ("0"));
}

bool XmlElement::hasAttribute (std::string_view name) const noexcept
{
    for (const auto& a : attributes)
        if (a.name == name)
            return true;
    return false;
}

std::string XmlElement::getStringAttribute (std::string_view name, std::string_view defaultValue) const
{
    for (const auto& a : attributes)
        if (a.name == name)
            return a.value;
    return std::string (defaultValue);
}

int XmlElement::getIntAttribute (std::string_view name, int defaultValue) const noexcept
{
    for (const auto& a : attributes)
    {
        if (a.name == name)
        {
            int v = defaultValue;
            auto res = std::from_chars (a.value.data(), a.value.data() + a.value.size(), v);
            return res.ec == std::errc() ? v : defaultValue;
        }
    }
    return defaultValue;
}

int64_t XmlElement::getInt64Attribute (std::string_view name, int64_t defaultValue) const noexcept
{
    for (const auto& a : attributes)
    {
        if (a.name == name)
        {
            int64_t v = defaultValue;
            auto res = std::from_chars (a.value.data(), a.value.data() + a.value.size(), v);
            return res.ec == std::errc() ? v : defaultValue;
        }
    }
    return defaultValue;
}

double XmlElement::getDoubleAttribute (std::string_view name, double defaultValue) const noexcept
{
    for (const auto& a : attributes)
    {
        if (a.name == name)
        {
            char* end = nullptr;
            const double v = std::strtod (a.value.c_str(), &end);
            return (end != a.value.c_str() && std::isfinite (v)) ? v : defaultValue;
        }
    }
    return defaultValue;
}

bool XmlElement::getBoolAttribute (std::string_view name, bool defaultValue) const noexcept
{
    for (const auto& a : attributes)
    {
        if (a.name == name)
        {
            if (a.value == "1" || a.value == "true" || a.value == "TRUE" || a.value == "yes")
                return true;
            if (a.value == "0" || a.value == "false" || a.value == "FALSE" || a.value == "no")
                return false;
            return defaultValue;
        }
    }
    return defaultValue;
}

void XmlElement::addTextElement (std::string text)
{
    auto node = std::make_unique<XmlElement> (std::string());
    node->textNode = true;
    node->textContent = std::move (text);
    children.push_back (std::move (node));
}

std::string XmlElement::getAllSubText() const
{
    std::string out;
    for (const auto& c : children)
    {
        if (c->isTextElement())
            out.append (c->textContent);
        else
            out.append (c->getAllSubText());
    }
    return out;
}

XmlElement* XmlElement::addChild (std::unique_ptr<XmlElement> child)
{
    auto* ptr = child.get();
    children.push_back (std::move (child));
    return ptr;
}

XmlElement* XmlElement::createChild (std::string tagName)
{
    return addChild (std::make_unique<XmlElement> (std::move (tagName)));
}

const XmlElement* XmlElement::getChildByName (std::string_view name) const noexcept
{
    for (const auto& c : children)
        if (! c->isTextElement() && c->tag == name)
            return c.get();
    return nullptr;
}

XmlElement* XmlElement::getChildByName (std::string_view name) noexcept
{
    for (auto& c : children)
        if (! c->isTextElement() && c->tag == name)
            return c.get();
    return nullptr;
}

std::unique_ptr<XmlElement> XmlElement::parse (std::string_view xmlText, std::string* errorOut)
{
    XmlParser parser (xmlText);
    return parser.parseDocument (errorOut);
}

void XmlElement::writeTo (std::string& out, int depth, int indentSpaces) const
{
    if (textNode)
    {
        appendEscaped (out, textContent, false);
        return;
    }

    if (indentSpaces > 0)
        out.append (static_cast<size_t> (depth * indentSpaces), ' ');

    out.push_back ('<');
    out.append (tag);

    for (const auto& a : attributes)
    {
        out.push_back (' ');
        out.append (a.name);
        out.append ("=\"");
        appendEscaped (out, a.value, true);
        out.push_back ('"');
    }

    if (children.empty())
    {
        out.append ("/>");
        if (indentSpaces > 0)
            out.push_back ('\n');
        return;
    }

    out.push_back ('>');

    const bool singleTextChild = (children.size() == 1 && children[0]->isTextElement());
    if (singleTextChild)
    {
        children[0]->writeTo (out, depth + 1, 0);
    }
    else
    {
        if (indentSpaces > 0)
            out.push_back ('\n');
        for (const auto& c : children)
            c->writeTo (out, depth + 1, indentSpaces);
        if (indentSpaces > 0)
            out.append (static_cast<size_t> (depth * indentSpaces), ' ');
    }

    out.append ("</");
    out.append (tag);
    out.push_back ('>');
    if (indentSpaces > 0)
        out.push_back ('\n');
}

std::string XmlElement::toString (bool includeDeclaration, int indentSpaces) const
{
    std::string out;
    if (includeDeclaration)
        out.append ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    writeTo (out, 0, indentSpaces);
    return out;
}
}
