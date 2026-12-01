#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    /** Clean-room W3C Turtle (RDF 1.1) subset parser for LV2 manifest.ttl & plugin .ttl bundles.
        Handles @prefix, @base, <IRI>, prefixed:name, 'a' (rdf:type), triple-quoted & escaped strings,
        typed/language literals, numeric literals, blank nodes [...], collections (...), ';' and ',' lists.
        Zero third-party dependencies (replaces serd/sord/lilv). */
    struct RdfTerm
    {
        enum class Kind { iri, blank, literal };
        Kind kind = Kind::iri;
        std::string value;
        std::string datatype;   // optional IRI for typed literals
        std::string language;   // optional @lang tag

        bool operator== (const RdfTerm&) const = default;
    };

    struct RdfTriple
    {
        RdfTerm subject;
        RdfTerm predicate;
        RdfTerm object;
    };

    class RdfGraph
    {
    public:
        /** Parses Turtle text using baseIri to resolve relative <IRIs>, appending triples to this graph. */
        bool parseTurtle (std::string_view turtleText, std::string_view baseIri, std::string* errorOut = nullptr);

        [[nodiscard]] const std::vector<RdfTriple>& triples() const noexcept { return data; }

        /** Returns all object terms matching (subjectIri, predicateIri). */
        [[nodiscard]] std::vector<RdfTerm> findObjects (std::string_view subject, std::string_view predicate) const;

        /** Returns the first object's value string matching (subject, predicate), or empty string. */
        [[nodiscard]] std::string findFirstValue (std::string_view subject, std::string_view predicate) const;

        /** Returns all distinct subjects matching (predicate, objectValue). */
        [[nodiscard]] std::vector<std::string> findSubjects (std::string_view predicate, std::string_view objectValue) const;

    private:
        std::vector<RdfTriple> data;
        int nextBlankId = 1;
    };
}
