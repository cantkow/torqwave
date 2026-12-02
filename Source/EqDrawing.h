#pragma once

#include <torq/TorqHeader.h>
#include "Equalizer.h"

/** What the EQ drawings share: the well they are drawn in, the musical octave and mix-band header,
    the frequency and gain grid, the thermal heatmap + frosted histogram spectrum of what is playing
    behind the curves, the glowing curve and the numbered handles. Frequency runs across on a log
    scale from 20 Hz to 20 kHz; each drawing gives its own scales. */
namespace EqDrawing
{
    constexpr double minHz = 20.0, maxHz = 20000.0;
    constexpr float headerHeight = 30.0f;   // dual top ruler: C1..C9 octaves + SUB..PRESENCE mix bands

    enum class SpectrumStyle
    {
        heatHistogram = 0,   // vertical thermal heatmap ribbons + frosted slate-blue histogram curve
        heatmap,             // vertical thermal heatmap ribbons alone
        histogram,           // frosted histogram curve alone
        off
    };

    /** Each band's colour, the same in every theme (five, then round again). */
    torq::Colour bandColour (int index);

    /** The drawing's frequency scale across an area: 20 Hz at its left edge, 20 kHz at its right. */
    float xForFrequency (torq::Rectangle<float> area, double frequency);
    double frequencyForX (torq::Rectangle<float> area, float x);

    /** Nearest musical note name (e.g. "A4", "C2", "F#3") for a frequency in Hz. */
    torq::String noteNameForFrequency (double frequency);

    /** Thermal heatmap colour for normalized spectral intensity in [0, 1] (transparent dark slate
        through deep violet/plum and hot crimson-magenta to bright luminous rose-white peaks). */
    torq::Colour heatColour (float normalized);

    /** A spectrum held for drawing: each new reading's bins, or the held ones fallen back 0.6 dB (15 dB
        a second at 25 readings), whichever is louder, so peaks linger long enough to read. */
    struct HeldSpectrum
    {
        std::vector<float> levels;   // dB by bin, as Analysis::spectrumDb
        double rate = 0.0;

        void take (const std::vector<float>& reading, double sampleRate);

        /** Reads the newest output through read (2 channels, Analysis::fftSize frames; it returns the
            rate, 0 for none) into the held spectrum. False when there was nothing to read. */
        bool read (const std::function<double (torq::AudioBuffer<float>&)>& read, torq::AudioBuffer<float>& scratch);
    };

    /** The well, darker toward the bottom. */
    void paintWell (torq::Graphics&, torq::Rectangle<float> area);

    /** Dual top musical header strip: Row 1 shows C1..C9 octave cells; Row 2 shows SUB, BASS,
        LOW MID, MID, HIGH MID, HIGH, and PRESENCE mixing frequency regions aligned to log Hz. */
    void paintSpectrumHeader (torq::Graphics&, torq::Rectangle<float> headerArea);

    /** Draws the live spectrum inside area using vertical thermal heatmap ribbons and/or a frosted
        translucent histogram curve, with optional perceptual tilt (+3 dB/oct around 1 kHz so sub
        bass and high-end shimmer read with balanced visual energy). */
    void paintSpectrum (torq::Graphics&, torq::Rectangle<float> area, const HeldSpectrum&,
                        SpectrumStyle style = SpectrumStyle::heatHistogram, float tiltDbPerOctave = 3.0f);

    /** Convenience overload that renders raw bin levels directly (used by SpectrumPanel). */
    void paintSpectrumLevels (torq::Graphics&, torq::Rectangle<float> area, const std::vector<float>& levels,
                              double sampleRate, SpectrumStyle style = SpectrumStyle::heatHistogram,
                              float tiltDbPerOctave = 3.0f, float floorDb = -90.0f);

    /** Lines at 30 Hz to 10 kHz with their frequencies, and every 6 dB within rangeDb (labelled at
        each 12), the 0 dB line stronger. */
    void paintGrid (torq::Graphics&, torq::Rectangle<float> area, double rangeDb);

    /** A curve glowing in the accent colour. */
    void paintGlow (torq::Graphics&, const torq::Path&);

    /** A numbered handle: a disc in its band's colour with a halo, larger when strong, ringed when
        picked out. */
    void paintHandle (torq::Graphics&, torq::Point<float>, int index, bool strong, bool picked);

    /** A small tag by a handle (its upper right) naming the channel a band works on: M, S, L or R;
        nothing for a band on every channel. */
    void paintChannelTag (torq::Graphics&, torq::Point<float> handle, int index, Equalizer::Channel);

    /** A band switched off: a ring with its number. */
    void paintOffRing (torq::Graphics&, torq::Point<float>, int index, bool strong);

    /** A box of text beside a point (above it, or under it near the top), kept inside the area. */
    void paintReadout (torq::Graphics&, torq::Rectangle<float> area, torq::Point<float> at, const torq::String& text, torq::Colour edge);
}
