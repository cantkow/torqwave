#pragma once

#include <array>

#include "Session.h"

/** The colours tracks are shown in: one chosen from the palette, or by default one by the
    track's place in the list (buses grey). */
namespace TrackColours
{
    struct Choice
    {
        const char* name;
        torq::uint32 argb;
    };

    inline constexpr std::array<Choice, 8> palette { { { "Teal", 0xff4fc3a1 }, { "Blue", 0xff58a6ff }, { "Violet", 0xffd98cff },
                                                       { "Orange", 0xffffa657 }, { "Green", 0xff7ee787 }, { "Red", 0xffff7b72 },
                                                       { "Yellow", 0xffe3c74f }, { "Pink", 0xffff8ccf } } };

    /** Tracks without a colour of their own take the first six in turn. */
    inline constexpr int automaticCount = 6;

    inline torq::Colour of (const SessionTrack& t, int index)
    {
        if (torq::isPositiveAndBelow (t.colour, (int) palette.size()))
            return torq::Colour (palette[(size_t) t.colour].argb);

        return t.isBus ? torq::Colour (0xff9aa3ad) : torq::Colour (palette[(size_t) (torq::jmax (0, index) % automaticCount)].argb);
    }

    /** A clip's colour: its own, or else its track's. */
    inline torq::Colour of (const SessionClip& c, const SessionTrack& t, int index)
    {
        return torq::isPositiveAndBelow (c.colour, (int) palette.size()) ? torq::Colour (palette[(size_t) c.colour].argb) : of (t, index);
    }

    /** A marker's colour: its own, or else orange for a point and blue for a region. */
    inline torq::Colour of (const Marker& m)
    {
        if (torq::isPositiveAndBelow (m.colour, (int) palette.size()))
            return torq::Colour (palette[(size_t) m.colour].argb);

        return m.isRegion() ? torq::Colour (0xff58a6ff) : torq::Colour (0xffff8a3d);
    }
}
