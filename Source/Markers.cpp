#include "Markers.h"

#include <cmath>
#include <limits>
#include <set>

namespace MarkerEdits
{
namespace
{
    torq::String clean (const torq::String& text)
    {
        // Label text is stored with a terminating null; a torq::String already stops there.
        return text.trim();
    }
}

void sort (Markers& markers)
{
    std::stable_sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b)
    {
        return a.start != b.start ? a.start < b.start : a.length < b.length;
    });
}

Markers afterReplace (const Markers& markers, torq::int64 start, torq::int64 end, torq::int64 newLength)
{
    const auto delta = newLength - (end - start);
    Markers result;

    for (auto m : markers)
    {
        if (! m.isRegion())
        {
            if (m.start <= start)
                result.push_back (m);
            else if (m.start >= end)
                result.push_back ({ m.start + delta, 0, m.name, m.colour });

            continue;
        }

        // A start inside the replaced range moves to the end of the new material; an end inside it
        // moves to the start of the range. Whatever is left (if anything) is the region.
        const auto a = m.start <= start ? m.start : m.start >= end ? m.start + delta : start + newLength;
        const auto b = m.getEnd() <= start ? m.getEnd() : m.getEnd() >= end ? m.getEnd() + delta : start;

        if (b > a)
            result.push_back ({ a, b - a, m.name, m.colour });
    }

    sort (result);
    return result;
}

Markers afterStretch (const Markers& markers, torq::int64 start, torq::int64 end, torq::int64 newLength)
{
    const auto length = end - start;
    const auto place = [&] (torq::int64 frame)
    {
        if (frame <= start || length <= 0)
            return frame;

        if (frame >= end)
            return frame + newLength - length;

        return start + (torq::int64) std::llround ((double) (frame - start) * (double) newLength / (double) length);
    };

    Markers result;

    for (auto m : markers)
    {
        const auto a = place (m.start);
        result.push_back ({ a, m.isRegion() ? torq::jmax ((torq::int64) 1, place (m.getEnd()) - a) : 0, m.name, m.colour });
    }

    sort (result);
    return result;
}

Markers afterCrop (const Markers& markers, torq::int64 start, torq::int64 end)
{
    Markers result;

    for (const auto& m : markers)
    {
        if (! m.isRegion())
        {
            if (m.start >= start && m.start <= end)
                result.push_back ({ m.start - start, 0, m.name, m.colour });

            continue;
        }

        const auto a = torq::jmax (m.start, start);
        const auto b = torq::jmin (m.getEnd(), end);

        if (b > a)
            result.push_back ({ a - start, b - a, m.name, m.colour });
    }

    sort (result);
    return result;
}

std::optional<torq::int64> nextStop (const Markers& markers, torq::int64 from, bool forwards)
{
    std::optional<torq::int64> target;

    for (const auto& m : markers)
        for (auto frame : { m.start, m.getEnd() })
            if (forwards ? frame > from && (! target || frame < *target)
                         : frame < from && (! target || frame > *target))
                target = frame;

    return target;
}

int regionsFromPoints (Markers& markers, torq::int64 end)
{
    std::vector<torq::int64> points;

    for (auto& m : markers)
        if (! m.isRegion())
            points.push_back (m.start);

    std::sort (points.begin(), points.end());
    auto turned = 0;

    for (auto& m : markers)
    {
        if (m.isRegion() || m.start >= end)
            continue;

        const auto next = std::upper_bound (points.begin(), points.end(), m.start);
        m.length = (next != points.end() ? torq::jmin (*next, end) : end) - m.start;
        ++turned;
    }

    sort (markers);
    return turned;
}

Markers piecesBetweenPoints (const Markers& markers, torq::int64 end)
{
    Markers pieces;

    for (const auto& m : markers)
        if (! m.isRegion() && m.start >= 0 && m.start < end)
            pieces.push_back (m);

    if (pieces.empty())
        return {};

    sort (pieces);

    if (pieces.front().start > 0)
        pieces.insert (pieces.begin(), Marker { 0, 0, "Start" });

    regionsFromPoints (pieces, end);
    pieces.erase (std::remove_if (pieces.begin(), pieces.end(), [] (const Marker& m) { return ! m.isRegion(); }), pieces.end());
    return pieces;
}

int removeStartingIn (Markers& markers, torq::Range<torq::int64> range)
{
    const auto before = markers.size();
    markers.erase (std::remove_if (markers.begin(), markers.end(), [range] (const Marker& m) { return range.contains (m.start); }), markers.end());
    return (int) (before - markers.size());
}

int moveStartingIn (Markers& markers, torq::Range<torq::int64> range, torq::int64 offset, torq::int64 total)
{
    const auto inside = [range] (const Marker& m) { return range.contains (m.start); };

    if (offset == 0 || std::any_of (markers.begin(), markers.end(), [&] (const Marker& m)
                                    { return inside (m) && (m.start + offset < 0 || m.getEnd() + offset > total); }))
        return 0;

    auto moved = 0;

    for (auto& m : markers)
        if (inside (m))
        {
            m.start += offset;
            ++moved;
        }

    sort (markers);
    return moved;
}

bool renameInSequence (Markers& markers, const torq::String& base)
{
    const auto trimmed = base.trim();

    if (trimmed.isEmpty() || markers.empty())
        return false;

    sort (markers);
    const auto digits = torq::jmax (2, (int) torq::String ((int) markers.size()).length());

    for (size_t i = 0; i < markers.size(); ++i)
        markers[i].name = trimmed + " " + torq::String ((int) i + 1).paddedLeft ('0', digits);

    return true;
}

int addAtIntervals (Markers& markers, torq::Range<torq::int64> range, torq::int64 step)
{
    if (step <= 0 || range.isEmpty() || (range.getLength() + step - 1) / step > maxIntervalMarkers)
        return 0;

    std::set<torq::int64> taken;

    for (auto& m : markers)
        if (! m.isRegion())
            taken.insert (m.start);

    auto added = 0;

    for (auto frame = range.getStart(); frame < range.getEnd(); frame += step)
    {
        if (taken.count (frame) > 0)
            continue;

        markers.push_back ({ frame, 0, nextName (markers, false) });
        ++added;
    }

    sort (markers);
    return added;
}

std::optional<torq::Range<torq::int64>> adjacentRegion (const Markers& markers, torq::int64 from, bool forwards)
{
    std::optional<torq::Range<torq::int64>> found;

    for (auto& m : markers)
    {
        if (! m.isRegion() || (forwards ? m.start <= from : m.start >= from))
            continue;

        const auto better = ! found || (forwards ? m.start < found->getStart() : m.start > found->getStart())
                            || (m.start == found->getStart() && m.length < found->getLength());

        if (better)
            found = torq::Range<torq::int64> (m.start, m.getEnd());
    }

    return found;
}

std::optional<torq::Range<torq::int64>> regionAt (const Markers& markers, torq::int64 frame)
{
    std::optional<torq::Range<torq::int64>> found;

    for (auto& m : markers)
        if (m.isRegion() && m.start <= frame && frame < m.getEnd() && (! found || m.length < found->getLength()))
            found = torq::Range<torq::int64> (m.start, m.getEnd());

    return found;
}

std::optional<torq::Range<torq::int64>> spanAround (const Markers& markers, torq::int64 frame, torq::int64 end)
{
    if (markers.empty())
        return {};

    const auto from = nextStop (markers, frame + 1, false).value_or (0);
    const auto to = nextStop (markers, frame, true).value_or (end);

    if (to <= from || frame >= to)
        return {};

    return torq::Range<torq::int64> (from, to);
}

torq::String nextName (const Markers& markers, bool region)
{
    const torq::String base (region ? "Region " : "Marker ");

    for (int n = 1;; ++n)
    {
        const auto name = base + torq::String (n).paddedLeft ('0', 2);

        if (std::none_of (markers.begin(), markers.end(), [&] (const Marker& m) { return m.name == name; }))
            return name;
    }
}

Markers fromMetadata (const torq::StringPairArray& metadata, torq::int64 numFrames)
{
    auto value = [&] (const torq::String& key) { return metadata.getValue (key, {}); };

    // Labels and regions refer to cue points by identifier.
    // Clamp counts against metadata size so forged headers cannot trigger quadratic/cubic DoS.
    const int maxEntries = std::min (10000, metadata.size());
    const int numLabels  = torq::jlimit (0, maxEntries, value ("NumCueLabels").getIntValue());
    const int numRegions = torq::jlimit (0, maxEntries, value ("NumCueRegions").getIntValue());
    const int numCues    = torq::jlimit (0, maxEntries, value ("NumCuePoints").getIntValue());

    std::map<int, torq::String> labels;
    std::map<int, std::pair<torq::int64, torq::String>> regions;

    for (int i = 0; i < numLabels; ++i)
        labels[value ("CueLabel" + torq::String (i) + "Identifier").getIntValue()] = clean (value ("CueLabel" + torq::String (i) + "Text"));

    for (int i = 0; i < numRegions; ++i)
    {
        const auto prefix = "CueRegion" + torq::String (i);
        regions[value (prefix + "Identifier").getIntValue()] = { (torq::int64) value (prefix + "SampleLength").getLargeIntValue(),
                                                                 clean (value (prefix + "Text")) };
    }

    Markers markers;

    for (int i = 0; i < numCues; ++i)
    {
        const auto prefix = "Cue" + torq::String (i);
        const auto id = value (prefix + "Identifier").getIntValue();
        Marker m;
        m.start = torq::jlimit ((torq::int64) 0, numFrames, (torq::int64) value (prefix + "Offset").getLargeIntValue());

        if (const auto r = regions.find (id); r != regions.end())
        {
            m.length = torq::jlimit ((torq::int64) 0, numFrames - m.start, r->second.first);
            m.name = r->second.second;
        }

        if (const auto l = labels.find (id); l != labels.end() && l->second.isNotEmpty())
            m.name = l->second;

        if (m.name.isEmpty())
            m.name = nextName (markers, m.isRegion());

        markers.push_back (m);
    }

    sort (markers);
    return markers;
}

torq::String toCsv (const Markers& markers, double sampleRate)
{
    const auto seconds = [sampleRate] (torq::int64 frames) { return torq::String ((double) frames / sampleRate, 6); };
    torq::String csv ("Name,Start (s),End (s),Length (s),Start (frames),Length (frames)\r\n");

    for (auto& m : markers)
    {
        auto name = m.name;

        if (name.containsAnyOf (",\"\r\n"))
            name = "\"" + name.replace ("\"", "\"\"") + "\"";

        csv << name << "," << seconds (m.start) << "," << (m.isRegion() ? seconds (m.getEnd()) : torq::String()) << ","
            << (m.isRegion() ? seconds (m.length) : torq::String()) << "," << torq::String (m.start) << "," << torq::String (m.length) << "\r\n";
    }

    return csv;
}

std::optional<Markers> fromCsv (const torq::String& csv, double sampleRate, torq::int64 numFrames)
{
    // RFC 4180 rows: fields split at commas, quoted ones holding commas, doubled quotes and line breaks.
    std::vector<torq::StringArray> rows;
    torq::StringArray row;
    torq::String field;
    auto quoted = false, any = false;

    const auto endRow = [&]
    {
        if (any || field.isNotEmpty())
        {
            row.add (field);
            rows.push_back (row);
        }

        row.clear();
        field.clear();
        any = false;
    };

    for (auto p = csv.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto c = *p;

        if (quoted)
        {
            if (c == '"' && *(p + 1) == '"')      { field << '"'; ++p; }
            else if (c == '"')                    quoted = false;
            else                                  field << torq::String::charToString (c);
        }
        else if (c == '"')                        { quoted = true; any = true; }
        else if (c == ',')                        { row.add (field); field.clear(); any = true; }
        else if (c == '\n' || c == '\r')
        {
            endRow();
        }
        else
        {
            field << torq::String::charToString (c);
        }
    }

    endRow();

    if (quoted || rows.empty() || rows[0].size() < 4 || rows[0][0] != "Name" || rows[0][1] != "Start (s)" || rows[0][2] != "End (s)")
        return {};

    const auto seconds = [sampleRate] (const torq::String& text) -> std::optional<torq::int64>
    {
        if (! std::isfinite (sampleRate) || sampleRate <= 0.0)
            return {};

        const auto t = text.trim();

        if (t.isEmpty() || ! t.containsOnly ("0123456789.") || t.indexOfChar ('.') != t.lastIndexOfChar ('.'))
            return {};

        const double frames = t.getDoubleValue() * sampleRate;
        constexpr double maxSafeFrames = (double) (std::numeric_limits<torq::int64>::max() / 2);

        if (! std::isfinite (frames) || frames < 0.0 || frames > maxSafeFrames)
            return {};

        return (torq::int64) std::llround (frames);
    };

    Markers markers;

    for (size_t i = 1; i < rows.size(); ++i)
    {
        const auto& r = rows[i];
        const auto start = r.size() >= 3 ? seconds (r[1]) : std::nullopt;
        const auto endOpt = (r.size() >= 3 && r[2].trim().isNotEmpty()) ? seconds (r[2]) : std::nullopt;

        if (! start || (r[2].trim().isNotEmpty() && ! endOpt))
            return {};

        if (*start < 0 || *start > numFrames)
            continue;

        const auto end = endOpt ? torq::jmin (numFrames, *endOpt) : *start;
        markers.push_back ({ *start, end > *start ? end - *start : (torq::int64) 0, r[0] });
    }

    sort (markers);
    return markers;
}

int merge (Markers& into, const Markers& added)
{
    auto count = 0;

    for (auto& m : added)
    {
        if (std::any_of (into.begin(), into.end(), [&m] (const Marker& o) { return o.start == m.start && o.length == m.length && o.name == m.name; }))
            continue;

        into.push_back (m);
        ++count;
    }

    sort (into);
    return count;
}

std::unordered_map<torq::String, torq::String> toMetadata (const Markers& markers)
{
    std::unordered_map<torq::String, torq::String> values;

    if (markers.empty())
        return values;

    int regionIndex = 0;

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];
        const torq::String id ((int) i + 1);
        const auto cue = "Cue" + torq::String ((int) i);
        const auto label = "CueLabel" + torq::String ((int) i);

        values[cue + "Identifier"] = id;
        values[cue + "Order"] = id;
        values[cue + "Offset"] = torq::String (m.start);
        values[cue + "BlockStart"] = "0";
        values[cue + "ChunkStart"] = "0";
        values[label + "Identifier"] = id;
        values[label + "Text"] = m.name;

        if (m.isRegion())
        {
            const auto region = "CueRegion" + torq::String (regionIndex++);
            values[region + "Identifier"] = id;
            values[region + "SampleLength"] = torq::String (m.length);
            values[region + "Purpose"] = torq::String ((int) torq::ByteOrder::littleEndianInt ("rgn "));
            values[region + "Text"] = m.name;
        }
    }

    values["NumCuePoints"] = torq::String ((int) markers.size());
    values["NumCueLabels"] = torq::String ((int) markers.size());

    if (regionIndex > 0)
        values["NumCueRegions"] = torq::String (regionIndex);

    return values;
}
}
