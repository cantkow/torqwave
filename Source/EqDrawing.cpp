#include "EqDrawing.h"
#include "Analysis.h"
#include "Theme.h"
#include <cmath>

namespace EqDrawing
{
torq::Colour bandColour (int index)
{
    // Five hues spread round the wheel, bright enough to read on a dark or a light drawing.
    static const torq::Colour colours[] { torq::Colour (0xffff7a59), torq::Colour (0xfff2c14e), torq::Colour (0xff5fd38d),
                                          torq::Colour (0xff4fb3f6), torq::Colour (0xffb58cf5) };
    return colours[(size_t) (torq::jmax (0, index) % 5)];
}

float xForFrequency (torq::Rectangle<float> area, double frequency)
{
    const auto f = torq::jlimit (minHz, maxHz, frequency);
    return area.getX() + area.getWidth() * (float) (std::log (f / minHz) / std::log (maxHz / minHz));
}

double frequencyForX (torq::Rectangle<float> area, float x)
{
    const auto t = torq::jlimit (0.0f, 1.0f, (x - area.getX()) / torq::jmax (1.0f, area.getWidth()));
    return minHz * std::pow (maxHz / minHz, (double) t);
}

torq::String noteNameForFrequency (double frequency)
{
    if (frequency <= 0.0 || ! std::isfinite (frequency))
        return {};

    static constexpr const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (frequency / 440.0));
    const int note = ((midi % 12) + 12) % 12;
    const int octave = (midi / 12) - 1;
    return torq::String (names[note]) + torq::String (octave);
}

torq::Colour heatColour (float normalized)
{
    const float t = torq::jlimit (0.0f, 1.0f, normalized);
    if (t <= 0.01f)
        return torq::Colours::transparentBlack;

    // Multi-stop optical thermal palette:
    // dark plum/violet -> rich magenta-crimson -> vibrant hot ruby/rose -> incandescent pink-white core
    const auto c0 = torq::Colour (0x001b1028);
    const auto c1 = torq::Colour (0x6e4a1448);   // deep plum violet
    const auto c2 = torq::Colour (0xb89f1b52);   // rich crimson magenta
    const auto c3 = torq::Colour (0xe0e83a6d);   // glowing hot ruby-coral
    const auto c4 = torq::Colour (0xf5ffb5cb);   // incandescent rose-white peak

    if (t < 0.25f) return c0.interpolatedWith (c1, t / 0.25f);
    if (t < 0.55f) return c1.interpolatedWith (c2, (t - 0.25f) / 0.30f);
    if (t < 0.82f) return c2.interpolatedWith (c3, (t - 0.55f) / 0.27f);
    return c3.interpolatedWith (c4, (t - 0.82f) / 0.18f);
}

void HeldSpectrum::take (const std::vector<float>& reading, double sampleRate)
{
    if (levels.size() != reading.size() || ! torq::exactlyEqual (rate, sampleRate))
        levels.assign (reading.size(), -150.0f);

    rate = sampleRate;

    for (size_t i = 0; i < reading.size(); ++i)
        levels[i] = torq::jmax (reading[i], levels[i] - 0.6f);
}

bool HeldSpectrum::read (const std::function<double (torq::AudioBuffer<float>&)>& reader, torq::AudioBuffer<float>& scratch)
{
    if (reader == nullptr)
        return false;

    scratch.setSize (2, Analysis::fftSize, false, false, true);
    const auto sampleRate = reader (scratch);

    if (sampleRate <= 0.0)
        return false;

    std::vector<float> mono ((size_t) Analysis::fftSize);

    for (int i = 0; i < Analysis::fftSize; ++i)
        mono[(size_t) i] = 0.5f * (scratch.getSample (0, i) + scratch.getSample (1, i));

    take (Analysis::spectrumDb (mono.data(), Analysis::fftSize), sampleRate);
    return true;
}

void paintWell (torq::Graphics& g, torq::Rectangle<float> area)
{
    g.setGradientFill (torq::ColourGradient (Theme::canvas.darker (0.08f), area.getX(), area.getY(),
                                             Theme::canvas.darker (0.34f), area.getX(), area.getBottom(), false));
    g.fillRoundedRectangle (area, 6.0f);
}

void paintSpectrumHeader (torq::Graphics& g, torq::Rectangle<float> headerArea)
{
    if (headerArea.getWidth() < 40.0f || headerArea.getHeight() < 18.0f)
        return;

    auto topRow = headerArea.withHeight (headerArea.getHeight() * 0.46f);
    auto botRow = headerArea.withTrimmedTop (topRow.getHeight());

    // Subtle dark slate header strip
    g.setColour (Theme::inset.darker (0.12f));
    g.fillRect (headerArea);
    g.setColour (Theme::lineStrong.withAlpha (0.55f));
    g.drawHorizontalLine ((int) topRow.getBottom(), headerArea.getX(), headerArea.getRight());
    g.drawHorizontalLine ((int) headerArea.getBottom() - 1, headerArea.getX(), headerArea.getRight());

    // Row 1: Musical octave cells (C1 .. C9)
    struct Octave { const char* name; double hz; };
    static constexpr Octave octaves[] = {
        { "C1", 32.703 }, { "C2", 65.406 }, { "C3", 130.813 }, { "C4", 261.626 },
        { "C5", 523.251 }, { "C6", 1046.502 }, { "C7", 2093.005 }, { "C8", 4186.009 }, { "C9", 8372.018 }
    };

    g.setFont (torq::FontOptions (9.0f));
    for (size_t i = 0; i < std::size (octaves); ++i)
    {
        const float x0 = xForFrequency (headerArea, octaves[i].hz);
        const float x1 = (i + 1 < std::size (octaves)) ? xForFrequency (headerArea, octaves[i + 1].hz) : headerArea.getRight();
        const float cellW = x1 - x0;

        g.setColour (Theme::overlay.withAlpha (0.14f));
        g.drawVerticalLine ((int) x0, topRow.getY() + 1.0f, topRow.getBottom() - 1.0f);

        if (cellW >= 18.0f)
        {
            g.setColour (Theme::dimText.brighter (0.15f));
            g.drawText (octaves[i].name, torq::Rectangle<float> (x0 + 3.0f, topRow.getY(), cellW - 4.0f, topRow.getHeight()),
                        torq::Justification::centredLeft);
        }
    }

    // Row 2: Named mixing frequency regions (SUB | BASS | LOW MID | MID | HIGH MID | HIGH | PRESENCE)
    struct BandRegion { const char* name; double loHz, hiHz; };
    static constexpr BandRegion regions[] = {
        { "SUB",      20.0,    60.0 },
        { "BASS",     60.0,   250.0 },
        { "LOW MID", 250.0,   500.0 },
        { "MID",     500.0,  2000.0 },
        { "HIGH MID", 2000.0, 4000.0 },
        { "HIGH",    4000.0, 6000.0 },
        { "PRESENCE", 6000.0, 20000.0 }
    };

    g.setFont (torq::FontOptions (8.5f, torq::Font::bold));
    for (size_t i = 0; i < std::size (regions); ++i)
    {
        const float x0 = xForFrequency (headerArea, regions[i].loHz);
        const float x1 = xForFrequency (headerArea, regions[i].hiHz);
        const float w  = x1 - x0;

        if (i % 2 == 1)
        {
            g.setColour (Theme::overlay.withAlpha (0.045f));
            g.fillRect (x0, botRow.getY(), w, botRow.getHeight());
        }

        if (i > 0)
        {
            g.setColour (Theme::overlay.withAlpha (0.16f));
            g.drawVerticalLine ((int) x0, botRow.getY() + 1.0f, botRow.getBottom() - 1.0f);
        }

        if (w >= 24.0f)
        {
            g.setColour (Theme::dimText.brighter (0.22f));
            g.drawText (regions[i].name, torq::Rectangle<float> (x0 + 1.0f, botRow.getY(), w - 2.0f, botRow.getHeight()),
                        torq::Justification::centred);
        }
    }
}

void paintSpectrumLevels (torq::Graphics& g, torq::Rectangle<float> area, const std::vector<float>& spectrum,
                          double sampleRate, SpectrumStyle style, float tiltDbPerOctave, float floorDb)
{
    if (style == SpectrumStyle::off || spectrum.empty() || sampleRate <= 0.0 || area.getWidth() < 8.0f || area.getHeight() < 8.0f)
        return;

    const auto binOf = [sampleRate] (double hz) { return hz * Analysis::fftSize / sampleRate; };
    const auto last = (int) spectrum.size() - 1;
    const bool drawHeat = (style == SpectrumStyle::heatHistogram || style == SpectrumStyle::heatmap);
    const bool drawCurve = (style == SpectrumStyle::heatHistogram || style == SpectrumStyle::histogram);

    constexpr float colStep = 1.0f;
    torq::Path shape;
    if (drawCurve)
        shape.startNewSubPath (area.getX(), area.getBottom());

    const float heatFloor = torq::jmax (floorDb, -78.0f);
    const float heatCeil  = -6.0f;

    for (float x = area.getX(); x < area.getRight(); x += colStep)
    {
        const double f0 = frequencyForX (area, x);
        const double f1 = frequencyForX (area, x + colStep);
        const double from = binOf (f0);
        const double to   = binOf (f1);

        float level = -150.0f;
        if (to - from < 1.0)
        {
            const int below = torq::jlimit (0, last, (int) std::floor (from));
            const int above = torq::jmin (last, below + 1);
            level = torq::jmap ((float) (from - std::floor (from)), spectrum[(size_t) below], spectrum[(size_t) above]);
        }
        else
        {
            const int b0 = torq::jlimit (0, last, (int) std::floor (from));
            const int b1 = torq::jlimit (0, last, (int) std::ceil (to));
            for (int b = b0; b <= b1; ++b)
                level = torq::jmax (level, spectrum[(size_t) b]);
        }

        // Perceptual tilt around 1 kHz so sub bass, mids, and airy highs read with balanced intensity.
        const float tilted = (tiltDbPerOctave != 0.0f && level > -149.0f)
                                 ? (level + tiltDbPerOctave * (float) std::log2 (torq::jmax (20.0, f0) / 1000.0))
                                 : level;

        if (drawHeat && tilted > heatFloor)
        {
            const float norm = torq::jlimit (0.0f, 1.0f, (tilted - heatFloor) / (heatCeil - heatFloor));
            // Subtle gamma boost so harmonics and fundamentals bloom as distinct vertical ribbons.
            const float shaped = std::pow (norm, 1.25f);
            g.setColour (heatColour (shaped));
            g.fillRect (x, area.getY(), colStep, area.getHeight());
        }

        if (drawCurve)
        {
            const float normY = torq::jlimit (0.0f, 1.0f, (tilted - floorDb) / -floorDb);
            shape.lineTo (x, area.getBottom() - area.getHeight() * normY);
        }
    }

    // Optical top & bottom dark vignette over the vertical thermal beams so they glow inside the display.
    if (drawHeat)
    {
        const float vigH = torq::jmin (30.0f, area.getHeight() * 0.22f);
        g.setGradientFill (torq::ColourGradient (torq::Colour (0x900d1118), area.getX(), area.getY(),
                                                 torq::Colour (0x000d1118), area.getX(), area.getY() + vigH, false));
        g.fillRect (area.withHeight (vigH));
        g.setGradientFill (torq::ColourGradient (torq::Colour (0x000d1118), area.getX(), area.getBottom() - vigH,
                                                 torq::Colour (0x900d1118), area.getX(), area.getBottom(), false));
        g.fillRect (area.withTop (area.getBottom() - vigH));
    }

    // Layered frosted slate-blue filled FFT curve + luminous silver outline over the thermal beams.
    if (drawCurve)
    {
        shape.lineTo (area.getRight(), area.getBottom());
        shape.closeSubPath();

        const auto topFill = drawHeat ? torq::Colour (0x5c9fc0df) : Theme::overlay.withAlpha (0.24f);
        const auto botFill = drawHeat ? torq::Colour (0x2648607a) : Theme::overlay.withAlpha (0.04f);
        const auto outline = drawHeat ? torq::Colour (0xc4dbeaf8) : Theme::overlay.withAlpha (0.48f);

        g.setGradientFill (torq::ColourGradient (topFill, area.getX(), area.getY(),
                                                 botFill, area.getX(), area.getBottom(), false));
        g.fillPath (shape);
        g.setColour (outline);
        g.strokePath (shape, torq::PathStrokeType (1.25f));
    }
}

void paintSpectrum (torq::Graphics& g, torq::Rectangle<float> area, const HeldSpectrum& held,
                    SpectrumStyle style, float tiltDbPerOctave)
{
    paintSpectrumLevels (g, area, held.levels, held.rate, style, tiltDbPerOctave, -90.0f);
}

void paintGrid (torq::Graphics& g, torq::Rectangle<float> area, double rangeDb)
{
    g.setFont (torq::FontOptions (10.0f));

    for (auto hz : { 30.0, 50.0, 100.0, 200.0, 300.0, 500.0, 1000.0, 2000.0, 3000.0, 5000.0, 10000.0 })
    {
        const auto x = xForFrequency (area, hz);
        const auto major = hz == 100.0 || hz == 1000.0 || hz == 10000.0;
        g.setColour (Theme::overlay.withAlpha (major ? 0.14f : 0.06f));
        g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
        g.setColour (Theme::dimText.brighter (0.15f));
        g.drawText (hz >= 1000.0 ? torq::String ((int) (hz / 1000.0)) + "k" : torq::String ((int) hz),
                    torq::Rectangle<float> (x - 15.0f, area.getBottom() - 15.0f, 30.0f, 12.0f), torq::Justification::centred);
    }

    for (auto db = -rangeDb + 6.0; db < rangeDb - 1.0; db += 6.0)
    {
        const auto y = area.getCentreY() - (float) (db / rangeDb) * area.getHeight() / 2.0f;
        g.setColour (Theme::overlay.withAlpha (std::abs (db) < 0.5 ? 0.28f : 0.07f));
        g.drawHorizontalLine ((int) y, area.getX(), area.getRight());

        if (std::abs (db) > 3.0 && std::fmod (std::abs (db), 12.0) < 0.5)
        {
            g.setColour (Theme::dimText.brighter (0.15f));
            g.drawText ((db > 0.0 ? "+" : "") + torq::String ((int) db), torq::Rectangle<float> (area.getRight() - 30.0f, y - 7.0f, 26.0f, 14.0f),
                        torq::Justification::right);
        }
    }
}

void paintGlow (torq::Graphics& g, const torq::Path& curve)
{
    const auto glow = Theme::accentLight;
    g.setColour (glow.withAlpha (0.10f));
    g.strokePath (curve, torq::PathStrokeType (9.0f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
    g.setColour (glow.withAlpha (0.22f));
    g.strokePath (curve, torq::PathStrokeType (4.5f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
    g.setColour (glow.interpolatedWith (torq::Colours::white, 0.5f));
    g.strokePath (curve, torq::PathStrokeType (2.0f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
}

void paintHandle (torq::Graphics& g, torq::Point<float> p, int index, bool strong, bool picked)
{
    const auto colour = bandColour (index);
    const auto radius = strong ? 9.5f : 8.0f;
    g.setColour (colour.withAlpha (strong ? 0.30f : 0.16f));
    g.fillEllipse (torq::Rectangle<float> (radius * 3.2f, radius * 3.2f).withCentre (p));
    g.setColour (colour);
    g.fillEllipse (torq::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (p));

    if (picked)
    {
        g.setColour (torq::Colours::white.withAlpha (0.9f));
        g.drawEllipse (torq::Rectangle<float> (radius * 2.0f + 5.0f, radius * 2.0f + 5.0f).withCentre (p), 1.5f);
    }

    g.setColour (torq::Colour (0xff15171c));
    g.setFont (torq::FontOptions (11.0f, torq::Font::bold));
    g.drawText (torq::String (index + 1), torq::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (p), torq::Justification::centred);
}

void paintChannelTag (torq::Graphics& g, torq::Point<float> p, int index, Equalizer::Channel channel)
{
    if (channel == Equalizer::Channel::all)
        return;

    const auto box = torq::Rectangle<float> (13.0f, 13.0f).withCentre (p.translated (11.0f, -11.0f));
    g.setColour (torq::Colour (0xff15171c).withAlpha (0.85f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (bandColour (index));
    g.setFont (torq::FontOptions (9.0f, torq::Font::bold));
    g.drawText (Equalizer::channelNames()[(int) channel].substring (0, 1), box, torq::Justification::centred);
}

void paintOffRing (torq::Graphics& g, torq::Point<float> p, int index, bool strong)
{
    g.setColour (bandColour (index).withAlpha (strong ? 0.8f : 0.35f));
    g.drawEllipse (torq::Rectangle<float> (14.0f, 14.0f).withCentre (p), 1.5f);
    g.setFont (torq::FontOptions (11.0f, torq::Font::bold));
    g.drawText (torq::String (index + 1), torq::Rectangle<float> (14.0f, 14.0f).withCentre (p), torq::Justification::centred);
}

void paintReadout (torq::Graphics& g, torq::Rectangle<float> area, torq::Point<float> at, const torq::String& text, torq::Colour edge)
{
    const torq::Font font (torq::FontOptions (12.0f));
    const auto width = torq::GlyphArrangement::getStringWidth (font, text) + 16.0f;
    auto box = torq::Rectangle<float> (width, 22.0f).withCentre (at.translated (0.0f, at.y - area.getY() > 40.0f ? -30.0f : 30.0f));
    box = box.withX (torq::jlimit (area.getX() + 2.0f, area.getRight() - width - 2.0f, box.getX()));

    g.setColour (Theme::inset.withAlpha (0.92f));
    g.fillRoundedRectangle (box, 5.0f);
    g.setColour (edge.withAlpha (0.8f));
    g.drawRoundedRectangle (box, 5.0f, 1.0f);
    g.setColour (Theme::textStrong);
    g.setFont (font);
    g.drawText (text, box, torq::Justification::centred);
}
}
