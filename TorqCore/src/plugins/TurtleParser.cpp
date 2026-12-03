#include "tq/Turtle.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace tq
{
namespace
{
    constexpr std::string_view kRdfType  = "http://www.w3.org/1999/02/22-rdf-syntax-ns#type";
    constexpr std::string_view kRdfFirst = "http://www.w3.org/1999/02/22-rdf-syntax-ns#first";
    constexpr std::string_view kRdfRest  = "http://www.w3.org/1999/02/22-rdf-syntax-ns#rest";
    constexpr std::string_view kRdfNil   = "http://www.w3.org/1999/02/22-rdf-syntax-ns#nil";
    constexpr std::string_view kXsdInt   = "http://www.w3.org/2001/XMLSchema#integer";
    constexpr std::string_view kXsdDec   = "http://www.w3.org/2001/XMLSchema#decimal";
    constexpr std::string_view kXsdDbl   = "http://www.w3.org/2001/XMLSchema#double";
    constexpr std::string_view kXsdBool  = "http://www.w3.org/2001/XMLSchema#boolean";

    std::string resolveIri (std::string_view rel, std::string_view base)
    {
        if (rel.find ("://") != std::string_view::npos || rel.starts_with ("urn:") || rel.starts_with ("file:"))
            return std::string (rel);
        if (base.empty())
            return std::string (rel);
        if (rel.empty())
            return std::string (base);
        if (rel[0] == '#')
        {
            const size_t hash = base.find ('#');
            return std::string (base.substr (0, hash)) + std::string (rel);
        }
        const size_t slash = base.rfind ('/');
        if (slash != std::string_view::npos)
            return std::string (base.substr (0, slash + 1)) + std::string (rel);
        return std::string (base) + std::string (rel);
    }

    class TurtleParser
    {
    public:
        TurtleParser (std::string_view input, std::string_view baseIri,
                      std::vector<RdfTriple>& outTriples, int& blankCounter)
            : src (input), base (baseIri), triples (outTriples), blankId (blankCounter) {}

        bool parse (std::string* errorOut)
        {
            while (true)
            {
                skipWsAndComments();
                if (pos >= src.size())
                    return true;

                if (matchKeyword ("@prefix") || matchKeywordCI ("PREFIX"))
                {
                    if (! parsePrefix (errorOut))
                        return false;
                    continue;
                }
                if (matchKeyword ("@base") || matchKeywordCI ("BASE"))
                {
                    skipWsAndComments();
                    RdfTerm b;
                    if (! parseIriRef (b, errorOut))
                        return false;
                    base = b.value;
                    skipWsAndComments();
                    if (pos < src.size() && src[pos] == '.') ++pos;
                    continue;
                }

                RdfTerm subj;
                if (! parseTerm (subj, errorOut))
                    return false;

                skipWsAndComments();
                if (pos < src.size() && src[pos] == '.')
                {
                    ++pos;
                    continue;
                }

                if (! parsePredicateObjectList (subj, errorOut))
                    return false;

                skipWsAndComments();
                if (pos < src.size() && src[pos] == '.')
                    ++pos;
            }
        }

    private:
        std::string_view src;
        std::string base;
        std::map<std::string, std::string> prefixes;
        std::vector<RdfTriple>& triples;
        int& blankId;
        size_t pos = 0;
        int depth = 0;
        static constexpr int kMaxDepth = 64;

        RdfTerm makeBlank() { return { RdfTerm::Kind::blank, "_:b" + std::to_string (blankId++), {}, {} }; }

        void skipWsAndComments() noexcept
        {
            while (pos < src.size())
            {
                const char c = src[pos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                {
                    ++pos;
                }
                else if (c == '#')
                {
                    while (pos < src.size() && src[pos] != '\n')
                        ++pos;
                }
                else
                {
                    break;
                }
            }
        }

        bool matchKeyword (std::string_view kw) noexcept
        {
            if (pos + kw.size() > src.size() || src.substr (pos, kw.size()) != kw)
                return false;
            if (pos + kw.size() < src.size() && ! std::isspace (static_cast<unsigned char> (src[pos + kw.size()])))
                return false;
            pos += kw.size();
            return true;
        }

        bool matchKeywordCI (std::string_view kw) noexcept
        {
            if (pos + kw.size() > src.size()) return false;
            for (size_t i = 0; i < kw.size(); ++i)
                if (std::toupper (static_cast<unsigned char> (src[pos + i])) != kw[i])
                    return false;
            if (pos + kw.size() < src.size() && ! std::isspace (static_cast<unsigned char> (src[pos + kw.size()])))
                return false;
            pos += kw.size();
            return true;
        }

        bool parsePrefix (std::string* err)
        {
            skipWsAndComments();
            const size_t start = pos;
            while (pos < src.size() && src[pos] != ':' && ! std::isspace (static_cast<unsigned char> (src[pos])))
                ++pos;
            if (pos >= src.size() || src[pos] != ':')
            {
                if (err) *err = "Expected ':' in @prefix";
                return false;
            }
            std::string pfx (src.substr (start, pos - start));
            ++pos;
            skipWsAndComments();
            RdfTerm iri;
            if (! parseIriRef (iri, err))
                return false;
            prefixes[std::move (pfx)] = iri.value;
            skipWsAndComments();
            if (pos < src.size() && src[pos] == '.') ++pos;
            return true;
        }

        bool parseIriRef (RdfTerm& out, std::string* err)
        {
            if (pos >= src.size() || src[pos] != '<')
            {
                if (err) *err = "Expected '<' for IRI";
                return false;
            }
            ++pos;
            const size_t start = pos;
            while (pos < src.size() && src[pos] != '>')
                ++pos;
            if (pos >= src.size())
            {
                if (err) *err = "Unterminated <IRI>";
                return false;
            }
            const std::string_view raw = src.substr (start, pos - start);
            ++pos;
            out = { RdfTerm::Kind::iri, resolveIri (raw, base), {}, {} };
            return true;
        }

        bool parseStringLiteral (RdfTerm& out, std::string* err)
        {
            const char q = src[pos];
            bool triple = (pos + 2 < src.size() && src[pos + 1] == q && src[pos + 2] == q);
            pos += triple ? 3 : 1;

            std::string val;
            while (pos < src.size())
            {
                if (triple && pos + 2 < src.size() && src[pos] == q && src[pos + 1] == q && src[pos + 2] == q)
                {
                    pos += 3;
                    break;
                }
                if (! triple && src[pos] == q)
                {
                    ++pos;
                    break;
                }
                if (src[pos] == '\\' && pos + 1 < src.size())
                {
                    ++pos;
                    const char esc = src[pos++];
                    switch (esc)
                    {
                        case 'n': val.push_back ('\n'); break;
                        case 'r': val.push_back ('\r'); break;
                        case 't': val.push_back ('\t'); break;
                        case '"': val.push_back ('"');  break;
                        case '\'': val.push_back ('\''); break;
                        case '\\': val.push_back ('\\'); break;
                        default:  val.push_back (esc);  break;
                    }
                }
                else
                {
                    val.push_back (src[pos++]);
                }
            }

            out = { RdfTerm::Kind::literal, std::move (val), {}, {} };
            if (pos < src.size() && src[pos] == '@')
            {
                ++pos;
                const size_t ls = pos;
                while (pos < src.size() && (std::isalnum (static_cast<unsigned char> (src[pos])) || src[pos] == '-'))
                    ++pos;
                out.language = std::string (src.substr (ls, pos - ls));
            }
            else if (pos + 1 < src.size() && src[pos] == '^' && src[pos + 1] == '^')
            {
                pos += 2;
                RdfTerm dt;
                if (! parseTerm (dt, err))
                    return false;
                out.datatype = dt.value;
            }
            return true;
        }

        bool parseTerm (RdfTerm& out, std::string* err)
        {
            if (depth >= kMaxDepth)
            {
                if (err) *err = "Maximum Turtle nesting depth exceeded";
                return false;
            }
            struct DepthGuard
            {
                int& d;
                explicit DepthGuard (int& ref) noexcept : d (ref) { ++d; }
                ~DepthGuard() noexcept { --d; }
            } guard (depth);

            skipWsAndComments();
            if (pos >= src.size())
            {
                if (err) *err = "Unexpected EOF in Turtle term";
                return false;
            }

            const char c = src[pos];
            if (c == '<')
                return parseIriRef (out, err);

            if (c == '"' || c == '\'')
                return parseStringLiteral (out, err);

            if (c == '[')
            {
                ++pos;
                out = makeBlank();
                skipWsAndComments();
                if (pos < src.size() && src[pos] == ']')
                {
                    ++pos;
                    return true;
                }
                if (! parsePredicateObjectList (out, err))
                    return false;
                skipWsAndComments();
                if (pos >= src.size() || src[pos] != ']')
                {
                    if (err) *err = "Expected ']' closing blank node";
                    return false;
                }
                ++pos;
                return true;
            }

            if (c == '(')
            {
                ++pos;
                skipWsAndComments();
                if (pos < src.size() && src[pos] == ')')
                {
                    ++pos;
                    out = { RdfTerm::Kind::iri, std::string (kRdfNil), {}, {} };
                    return true;
                }
                std::vector<RdfTerm> items;
                while (pos < src.size())
                {
                    skipWsAndComments();
                    if (pos < src.size() && src[pos] == ')') { ++pos; break; }
                    RdfTerm item;
                    if (! parseTerm (item, err)) return false;
                    items.push_back (std::move (item));
                }
                RdfTerm head = makeBlank();
                RdfTerm cur = head;
                for (size_t i = 0; i < items.size(); ++i)
                {
                    triples.push_back ({ cur, { RdfTerm::Kind::iri, std::string (kRdfFirst), {}, {} }, items[i] });
                    RdfTerm next = (i + 1 < items.size()) ? makeBlank()
                                                          : RdfTerm { RdfTerm::Kind::iri, std::string (kRdfNil), {}, {} };
                    triples.push_back ({ cur, { RdfTerm::Kind::iri, std::string (kRdfRest), {}, {} }, next });
                    cur = next;
                }
                out = head;
                return true;
            }

            // Number literal
            if (c == '+' || c == '-' || (c >= '0' && c <= '9') || (c == '.' && pos + 1 < src.size() && std::isdigit (static_cast<unsigned char> (src[pos + 1]))))
            {
                const size_t start = pos;
                bool hasDot = false, hasExp = false;
                if (src[pos] == '+' || src[pos] == '-') ++pos;
                while (pos < src.size())
                {
                    const char ch = src[pos];
                    if (std::isdigit (static_cast<unsigned char> (ch))) { ++pos; }
                    else if (ch == '.' && ! hasDot && pos + 1 < src.size() && std::isdigit (static_cast<unsigned char> (src[pos + 1]))) { hasDot = true; ++pos; }
                    else if ((ch == 'e' || ch == 'E') && ! hasExp)
                    {
                        hasExp = true; ++pos;
                        if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
                    }
                    else break;
                }
                out = { RdfTerm::Kind::literal, std::string (src.substr (start, pos - start)),
                        std::string (hasExp ? kXsdDbl : (hasDot ? kXsdDec : kXsdInt)), {} };
                return true;
            }

            // Blank node label _:name, keyword a/true/false, or prefixed:name
            const size_t start = pos;
            while (pos < src.size())
            {
                const char ch = src[pos];
                if (std::isspace (static_cast<unsigned char> (ch))
                    || ch == ';' || ch == ',' || ch == ']' || ch == ')' || ch == '#' || ch == '<' || ch == '"' || ch == '\'')
                    break;
                if (ch == '.' && (pos + 1 >= src.size() || std::isspace (static_cast<unsigned char> (src[pos + 1]))
                                  || src[pos + 1] == ';' || src[pos + 1] == ']' || src[pos + 1] == ')'))
                    break;
                ++pos;
            }
            const std::string_view tok = src.substr (start, pos - start);
            if (tok.empty())
            {
                if (err) *err = "Unexpected token in Turtle";
                return false;
            }
            if (tok == "a")
            {
                out = { RdfTerm::Kind::iri, std::string (kRdfType), {}, {} };
                return true;
            }
            if (tok == "true" || tok == "false")
            {
                out = { RdfTerm::Kind::literal, std::string (tok), std::string (kXsdBool), {} };
                return true;
            }
            if (tok.starts_with ("_:"))
            {
                out = { RdfTerm::Kind::blank, std::string (tok), {}, {} };
                return true;
            }

            const size_t colon = tok.find (':');
            if (colon == std::string_view::npos)
            {
                if (err) *err = "Expected prefixed name or IRI, got: " + std::string (tok);
                return false;
            }
            const std::string pfx (tok.substr (0, colon));
            const std::string_view local = tok.substr (colon + 1);
            const auto it = prefixes.find (pfx);
            if (it == prefixes.end())
            {
                if (err) *err = "Unknown Turtle prefix: " + pfx;
                return false;
            }
            out = { RdfTerm::Kind::iri, it->second + std::string (local), {}, {} };
            return true;
        }

        bool parsePredicateObjectList (const RdfTerm& subject, std::string* err)
        {
            while (true)
            {
                skipWsAndComments();
                if (pos >= src.size() || src[pos] == '.' || src[pos] == ']')
                    return true;
                if (src[pos] == ';') { ++pos; continue; }

                RdfTerm pred;
                if (! parseTerm (pred, err))
                    return false;

                while (true)
                {
                    RdfTerm obj;
                    if (! parseTerm (obj, err))
                        return false;
                    triples.push_back ({ subject, pred, std::move (obj) });

                    skipWsAndComments();
                    if (pos < src.size() && src[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    break;
                }

                skipWsAndComments();
                if (pos < src.size() && src[pos] == ';')
                {
                    ++pos;
                    continue;
                }
                return true;
            }
        }
    };
}

bool RdfGraph::parseTurtle (std::string_view turtleText, std::string_view baseIri, std::string* errorOut)
{
    TurtleParser parser (turtleText, baseIri, data, nextBlankId);
    return parser.parse (errorOut);
}

std::vector<RdfTerm> RdfGraph::findObjects (std::string_view subject, std::string_view predicate) const
{
    std::vector<RdfTerm> out;
    for (const auto& t : data)
        if (t.subject.value == subject && t.predicate.value == predicate)
            out.push_back (t.object);
    return out;
}

std::string RdfGraph::findFirstValue (std::string_view subject, std::string_view predicate) const
{
    for (const auto& t : data)
        if (t.subject.value == subject && t.predicate.value == predicate)
            return t.object.value;
    return {};
}

std::vector<std::string> RdfGraph::findSubjects (std::string_view predicate, std::string_view objectValue) const
{
    std::vector<std::string> out;
    for (const auto& t : data)
    {
        if (t.predicate.value == predicate && t.object.value == objectValue)
        {
            if (std::find (out.begin(), out.end(), t.subject.value) == out.end())
                out.push_back (t.subject.value);
        }
    }
    return out;
}
}
