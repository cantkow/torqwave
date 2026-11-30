#include "EqDrawing.h"
#include "Analysis.h"
#include "Theme.h"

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
    return area.getX() + area.getWidth() * (float) (std::log (frequency / minHz) / std::log (maxHz / minHz));
}

double frequencyForX (torq::Rectangle<float> area, float x)
{
    return minHz * std::pow (maxHz / minHz, (double) ((x - area.getX()) / area.getWidth()));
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
    g.setGradientFill (torq::ColourGradient (Theme::canvas.brighter (0.06f), area.getX(), area.getY(),
                                             Theme::canvas.darker (0.25f), area.getX(), area.getBottom(), false));
    g.fillRoundedRectangle (area, 6.0f);
}

void paintSpectrum (torq::Graphics& g, torq::Rectangle<float> area, const HeldSpectrum& held)
{
    const auto& spectrum = held.levels;

    if (spectrum.empty() || held.rate <= 0.0)
        return;

    constexpr float floorDb = -90.0f;
    torq::Path shape;
    shape.startNewSubPath (area.getX(), area.getBottom());

    const auto binOf = [&held] (double hz) { return hz * Analysis::fftSize / held.rate; };
    const auto last = (int) spectrum.size() - 1;

    for (auto x = area.getX(); x <= area.getRight(); x += 1.5f)
    {
        const auto from = binOf (frequencyForX (area, x)), to = binOf (frequencyForX (area, x + 1.5f));
        auto level = -150.0f;

        if (to - from < 1.0)
        {
            const auto below = torq::jlimit (0, last, (int) std::floor (from));
            const auto above = torq::jmin (last, below + 1);
            level = torq::jmap ((float) (from - std::floor (from)), spectrum[(size_t) below], spectrum[(size_t) above]);
        }
        else
        {
            for (auto b = torq::jlimit (0, last, (int) std::floor (from)); b <= torq::jlimit (0, last, (int) std::ceil (to)); ++b)
                level = torq::jmax (level, spectrum[(size_t) b]);
        }

        shape.lineTo (x, area.getBottom() - area.getHeight() * torq::jlimit (0.0f, 1.0f, (level - floorDb) / -floorDb));
    }

    shape.lineTo (area.getRight(), area.getBottom());
    shape.closeSubPath();
    g.setGradientFill (torq::ColourGradient (Theme::overlay.withAlpha (0.16f), area.getX(), area.getY(),
                                             Theme::overlay.withAlpha (0.03f), area.getX(), area.getBottom(), false));
    g.fillPath (shape);
    g.setColour (Theme::overlay.withAlpha (0.22f));
    g.strokePath (shape, torq::PathStrokeType (1.0f));
}

void paintGrid (torq::Graphics& g, torq::Rectangle<float> area, double rangeDb)
{
    g.setFont (torq::FontOptions (10.5f));

    for (auto hz : { 30.0, 50.0, 100.0, 200.0, 300.0, 500.0, 1000.0, 2000.0, 3000.0, 5000.0, 10000.0 })
    {
        const auto x = xForFrequency (area, hz);
        const auto major = hz == 100.0 || hz == 1000.0 || hz == 10000.0;
        g.setColour (Theme::overlay.withAlpha (major ? 0.12f : 0.06f));
        g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
        g.setColour (Theme::dimText);
        g.drawText (hz >= 1000.0 ? torq::String ((int) (hz / 1000.0)) + "k" : torq::String ((int) hz),
                    torq::Rectangle<float> (x - 15.0f, area.getBottom() - 15.0f, 30.0f, 12.0f), torq::Justification::centred);
    }

    for (auto db = -rangeDb + 6.0; db < rangeDb - 1.0; db += 6.0)
    {
        const auto y = area.getCentreY() - (float) (db / rangeDb) * area.getHeight() / 2.0f;
        g.setColour (Theme::overlay.withAlpha (std::abs (db) < 0.5 ? 0.22f : 0.06f));
        g.drawHorizontalLine ((int) y, area.getX(), area.getRight());

        if (std::abs (db) > 3.0 && std::fmod (std::abs (db), 12.0) < 0.5)
        {
            g.setColour (Theme::dimText);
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
