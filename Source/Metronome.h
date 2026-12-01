#pragma once

#include <torq/TorqHeader.h>

/** The metronome's beat grid and click. Beats fall on the session's tempo from frame 0, each
    rounded to the nearest frame, so the grid never drifts. */
namespace Metronome
{
    /** How long a click sounds. */
    constexpr double clickSeconds = 0.03;

    /** The frame beat k starts on. */
    torq::int64 beatFrame (torq::int64 beat, double tempo, double rate);

    /** The beat sounding at a frame: the last one starting at or before it. */
    torq::int64 beatAt (torq::int64 frame, double tempo, double rate);

    /** The frames in a bar (beatsPerBar beats, rounded). */
    torq::int64 barFrames (double tempo, int beatsPerBar, double rate);

    /** A change of tempo, time signature or both at the start of a bar (counted from 0). */
    struct TempoChange
    {
        torq::int64 bar = 1;
        double tempo = 120.0;              // beats a minute
        int beatsPerBar = 4;

        bool operator== (const TempoChange& o) const noexcept
        {
            return bar == o.bar && torq::exactlyEqual (tempo, o.tempo) && beatsPerBar == o.beatsPerBar;
        }
    };

    /** Grid lines on the beat grid: the start of every bars-th bar; or, with bars 0, every beat
        cut into division equal parts (1: quarter notes, 2: eighths, 4: sixteenths, 3: eighth-note
        triplets, 6: sixteenth-note triplets). */
    struct Grid
    {
        int bars = 0;
        int division = 1;
    };

    /** A session's beats: its tempo and time signature from the start, then each change from its
        bar on (changes sorted by bar, each after the first bar). Beats count from 0 at frame 0
        and each is rounded to the nearest frame, so the grid never drifts; with no changes the
        beats are those of beatFrame() above. It refers to the changes rather than copying them, so
        it allocates nothing and may be used on the audio thread. */
    class TempoMap
    {
    public:
        TempoMap (double tempo, int beatsPerBar, const std::vector<TempoChange>& laterChanges, double sampleRate) noexcept
            : startTempo (tempo), startBeats (beatsPerBar), changes (laterChanges), rate (sampleRate) {}

        torq::int64 beatFrame (torq::int64 beat) const;
        torq::int64 beatAt (torq::int64 frame) const;

        /** A frame's place in beats, fractional: the beat it is in and how far through it; and
            the frame of such a place (a whole beat's is beatFrame's). */
        double beatPosition (torq::int64 frame) const;
        torq::int64 frameAtBeatPosition (double beats) const;

        /** The bar (from 0) a beat is in and the beat's place in it (from 0). */
        std::pair<torq::int64, int> barAndBeat (torq::int64 beat) const;
        torq::int64 barStartBeat (torq::int64 bar) const;
        torq::int64 barFrame (torq::int64 bar) const        { return beatFrame (barStartBeat (bar)); }
        torq::int64 barAt (torq::int64 frame) const         { return barAndBeat (beatAt (frame)).first; }

        double tempoAt (torq::int64 frame) const;
        int beatsPerBarAt (torq::int64 frame) const;

        /** The shortest beat and the shortest bar anywhere in the session, in frames. */
        double shortestBeat() const;
        double shortestBar() const;

        /** The grid line at or before frame and the one after it. */
        std::pair<torq::int64, torq::int64> linesAround (torq::int64 frame, Grid) const;

        /** Calls back with the frame of every grid line from first to last (frames), in order,
            and its beat (for a line between beats, the beat it is in). */
        void forEachLine (torq::int64 first, torq::int64 last, Grid, const std::function<void (torq::int64 frame, torq::int64 beat)>&) const;

    private:
        struct Segment
        {
            torq::int64 bar = 0, beat = 0;
            double frame = 0.0, beatLength = 0.0;
            int beatsPerBar = 4;
        };

        /** The segment holding what is looked for: the last one before a segment for which
            `before` is true. */
        template <typename Before>
        Segment find (Before before) const;

        /** The frame a segment's first beat is rounded to. */
        static torq::int64 startOf (const Segment& s)       { return (torq::int64) std::llround (s.frame); }

        double startTempo;
        int startBeats;
        const std::vector<TempoChange>& changes;
        double rate;
    };

    /** A frame as a place in bars, as Cubase shows it: bar, beat, sixteenth (each from 1) and
        ticks (0 to 119, 120 to a sixteenth), e.g. "1.3.4.116". A beat is a quarter note. */
    torq::String positionText (const TempoMap&, torq::int64 frame);

    /** A place typed as positionText shows one, or shorter ("5", "5.2", "5.2.3"; spaces around
        the parts are fine), as a frame; nothing when it isn't one (a beat past the bar's, say). */
    std::optional<torq::int64> parsePosition (const TempoMap&, const torq::String& text);

    /** A length from start, in whole bars, beats, sixteenths and ticks (each from 0), as Cubase
        shows a length: "2.1.0.0" is two bars and a beat. The bar is the bar at start's. */
    torq::String lengthText (const TempoMap&, torq::int64 start, torq::int64 length);

    /** A length typed as lengthText shows one, or shorter ("2", "0.3"), as frames from start;
        nothing when it isn't one. */
    std::optional<torq::int64> parseLength (const TempoMap&, torq::int64 start, const torq::String& text);

    /** The click, `offset` frames after its beat starts (0 once it has ended): a short sine that
        dies away, higher and louder on the first beat of a bar. */
    float sample (torq::int64 offset, bool accent, double rate);
}
