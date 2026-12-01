#pragma once

#include <torq/TorqHeader.h>

#include "Metronome.h"
#include "TimeFormat.h"

/** Times typed in by hand: "83.5" or "83.5 s" (seconds), "1:23.5" (minutes and seconds),
    "1:01:23.5" (hours too), or with a tempo map "5|3" or "5|3.5" (bar and beat, counted from 1,
    with a fraction of a beat). Spaces around the parts are ignored. With View > Time Format on
    Samples a whole number is samples ("83.5" or "5 s" is still seconds); on a timecode format
    "hh:mm:ss:ff" or "mm:ss:ff" is read at its frame rate. */
namespace TimeEntry
{
    /** The frame a typed time names, or nothing when it can't be read, is negative, or names a beat
        past the end of its bar. */
    inline std::optional<torq::int64> parse (const torq::String& typed, double sampleRate, const Metronome::TempoMap* beats = nullptr)
    {
        const auto text = typed.trim().toLowerCase();

        if (text.isEmpty() || sampleRate <= 0.0)
            return {};

        const auto number = [] (const torq::String& part) -> std::optional<double>
        {
            const auto t = part.trim();

            if (t.isEmpty() || ! t.containsOnly ("0123456789.") || t.indexOfChar ('.') != t.lastIndexOfChar ('.'))
                return {};

            return t.getDoubleValue();
        };

        if (text.containsChar ('|'))
        {
            if (beats == nullptr)
                return {};

            const auto parts = torq::StringArray::fromTokens (text, "|", {});
            const auto bar = parts.size() == 2 ? number (parts[0]) : std::nullopt;
            const auto beat = parts.size() == 2 ? number (parts[1]) : std::nullopt;

            if (! bar || ! beat || *bar < 1.0 || *beat < 1.0 || ! torq::exactlyEqual (*bar, std::floor (*bar)))
                return {};

            const auto barIndex = (torq::int64) *bar - 1;
            const auto first = beats->barStartBeat (barIndex);
            const auto whole = (torq::int64) std::floor (*beat) - 1;

            if (whole >= beats->barStartBeat (barIndex + 1) - first)
                return {};

            const auto at = beats->beatFrame (first + whole), next = beats->beatFrame (first + whole + 1);
            return at + (torq::int64) std::llround ((*beat - std::floor (*beat)) * (double) (next - at));
        }

        if (const auto kind = TimeFormat::get(); kind == TimeFormat::Kind::samples || TimeFormat::isSmpte (kind))
            if (const auto frame = TimeFormat::parse (text, sampleRate, kind))
                return frame;

        auto seconds = text.endsWithChar ('s') ? text.dropLastCharacters (1) : text;
        const auto parts = torq::StringArray::fromTokens (seconds, ":", {});

        if (parts.size() > 3)
            return {};

        double total = 0.0;

        for (int i = 0; i < parts.size(); ++i)
        {
            const auto value = number (parts[i]);

            // Only the last part may have a fraction; minutes and seconds after a colon stay below 60.
            if (! value || (i < parts.size() - 1 && parts[i].containsChar ('.')) || (i > 0 && *value >= 60.0))
                return {};

            total = total * 60.0 + *value;
        }

        return (torq::int64) std::llround (total * sampleRate);
    }

    /** A time as Go to Time reads it back, in the format in use (View > Time Format). */
    inline torq::String format (torq::int64 frames, double sampleRate)
    {
        return TimeFormat::format (frames, torq::jmax (1.0, sampleRate));
    }

    /** A time that may start with "-" (earlier) or "+" (later), as frames; otherwise as parse. */
    inline std::optional<torq::int64> parseOffset (const torq::String& typed, double sampleRate)
    {
        const auto text = typed.trim();
        const auto sign = text.startsWithChar ('-') ? -1 : 1;
        const auto frames = parse (text.startsWithChar ('-') || text.startsWithChar ('+') ? text.substring (1) : text, sampleRate);
        return frames ? std::optional<torq::int64> (sign * *frames) : std::nullopt;
    }

    /** A range as one line for the clipboard: start, end and length, tab-separated. */
    inline torq::String describe (torq::Range<torq::int64> range, double sampleRate)
    {
        return format (range.getStart(), sampleRate) + "\t" + format (range.getEnd(), sampleRate) + "\t" + format (range.getLength(), sampleRate);
    }

    /** The range a typed start and length name in a file `total` frames long, its end cut to the
        file's; nothing when either can't be read, the length is 0, or the start is at or past the end. */
    inline std::optional<torq::Range<torq::int64>> parseRange (const torq::String& start, const torq::String& length,
                                                                double sampleRate, torq::int64 total)
    {
        const auto from = parse (start, sampleRate), frames = parse (length, sampleRate);

        if (! from || ! frames || *frames <= 0 || *from >= total)
            return {};

        return torq::Range<torq::int64> (*from, torq::jmin (total, *from + *frames));
    }
}
