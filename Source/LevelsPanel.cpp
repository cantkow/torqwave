#include "LevelsPanel.h"
#include "Theme.h"

LevelsPanel::LevelsPanel()
{
    setTooltip ("What goes to the outputs. Click to reset the peaks and clip lights.");
    startTimerHz (30);
}

void LevelsPanel::take (float left, float right)
{
    const float peaks[2] { left, right };

    for (int ch = 0; ch < 2; ++ch)
    {
        const auto peak = peaks[ch];
        level[ch] = torq::jmax (peak, level[ch] * 0.8f);
        highest[ch] = torq::jmax (highest[ch], peak);

        if (peak >= hold[ch])
        {
            hold[ch] = peak;
            holdTicks[ch] = 45;
        }
        else if (--holdTicks[ch] <= 0)
        {
            hold[ch] *= 0.9f;
        }

        if (peak >= 1.0f)
            clipped[ch] = true;
    }
}

torq::String LevelsPanel::readout (int channel) const
{
    const auto peak = highest[channel];

    if (peak <= 0.0f)
        return "-inf";

    const auto db = torq::Decibels::gainToDecibels (peak, -200.0f);
    return (db > 0.05f ? "+" : "") + torq::String (db, 1);
}

void LevelsPanel::reset()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        highest[ch] = hold[ch] = 0.0f;
        clipped[ch] = false;
    }

    repaint();
}

float LevelsPanel::xFor (float decibels, float width)
{
    return width * torq::jlimit (0.0f, 1.0f, (decibels - floorDb) / -floorDb);
}

void LevelsPanel::timerCallback()
{
    if (readPeaks == nullptr)
        return;

    const auto [left, right] = readPeaks();
    take (left, right);
    repaint();
}

void LevelsPanel::paint (torq::Graphics& g)
{
    g.fillAll (Theme::base);

    if (isVertical())
        paintUp (g);
    else
        paintAcross (g);
}

void LevelsPanel::paintUp (torq::Graphics& g)
{
    auto r = getLocalBounds().reduced (6, 8);
    auto numbers = r.removeFromTop (16);
    r.removeFromTop (4);
    auto lights = r.removeFromTop (8);
    r.removeFromTop (8);
    auto names = r.removeFromBottom (16);
    // The scale goes on the left when there is width for it beside the bars.
    const auto showScale = r.getWidth() >= 60;
    auto scale = showScale ? r.removeFromLeft (26) : torq::Rectangle<int>();

    const auto gap = 6;
    const auto barWidth = torq::jlimit (4, 36, (r.getWidth() - gap) / 2);
    const auto groupX = r.getCentreX() - (2 * barWidth + gap) / 2;
    const auto height = (float) r.getHeight();
    const auto bottom = (float) r.getBottom();
    const auto dbAt = [] (float gain) { return torq::Decibels::gainToDecibels (gain, -200.0f); };

    for (int ch = 0; ch < 2; ++ch)
    {
        const auto x = (float) (groupX + ch * (barWidth + gap));
        const torq::Rectangle<float> bar (x, (float) r.getY(), (float) barWidth, height);
        const auto light = Theme::current().light;
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (bar, 2.5f);

        const auto filled = xFor (dbAt (level[ch]), height);
        const auto toMid = xFor (-6.0f, height);
        const auto innerX = x + 1.0f;
        const auto innerW = torq::jmax (1.0f, (float) barWidth - 2.0f);
        g.setGradientFill (torq::ColourGradient::vertical (Theme::meterLow, bottom, Theme::meterMid, bottom - toMid));
        g.fillRect (innerX, bottom - torq::jmin (filled, toMid), innerW, torq::jmin (filled, toMid));

        if (filled > toMid)
        {
            g.setColour (Theme::meterHigh);
            g.fillRect (innerX, bottom - filled, innerW, filled - toMid);
        }

        if (filled > 2.0f)
        {
            g.setColour (Theme::base.withAlpha (0.28f));
            for (float sy = bottom - 4.0f; sy > bottom - filled; sy -= 4.0f)
                g.fillRect (innerX, sy, innerW, 1.0f);
        }

        if (hold[ch] > 0.0f)
        {
            g.setColour (Theme::textStrong);
            g.fillRect (innerX, bottom - xFor (dbAt (hold[ch]), height) - 1.0f, innerW, 2.0f);
        }

        g.setColour (Theme::line.withAlpha (0.80f));
        g.drawRoundedRectangle (bar.reduced (0.5f), 2.5f, 1.0f);

        // Each bar's name under it, its clip light and highest peak over it (the peak given at least
        // 40 points, since a number is wider than a narrow bar).
        const auto column = torq::Rectangle<int> (0, 0, torq::jmax (40, barWidth + gap), 0).withCentre ({ (int) x + barWidth / 2, 0 });
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (Theme::smallText, torq::Font::bold));
        g.drawText (ch == 0 ? "L" : "R", column.getX(), names.getY(), column.getWidth(), names.getHeight(), torq::Justification::centred);

        const torq::Rectangle<float> clipRect (x, (float) lights.getY(), (float) barWidth, (float) lights.getHeight());
        if (clipped[ch] && ! light)
        {
            g.setColour (Theme::danger.withAlpha (0.34f));
            g.fillRoundedRectangle (clipRect.expanded (1.5f), 3.0f);
        }
        g.setColour (clipped[ch] ? Theme::danger : Theme::clipOff);
        g.fillRoundedRectangle (clipRect, 2.0f);
        g.setColour ((clipped[ch] ? Theme::danger.brighter (0.2f) : Theme::line).withAlpha (0.75f));
        g.drawRoundedRectangle (clipRect.reduced (0.5f), 2.0f, 0.8f);

        const torq::Rectangle<float> numPill ((float) column.getX() + 1.0f, (float) numbers.getY(), (float) column.getWidth() - 2.0f, (float) numbers.getHeight());
        g.setColour (Theme::inset.withAlpha (0.85f));
        g.fillRoundedRectangle (numPill, 3.0f);
        g.setColour (Theme::line.withAlpha (0.65f));
        g.drawRoundedRectangle (numPill.reduced (0.5f), 3.0f, 0.8f);

        g.setColour (clipped[ch] ? Theme::danger.brighter (0.3f) : Theme::text);
        g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.5f, torq::Font::bold));
        g.drawText (readout (ch), column.getX(), numbers.getY(), column.getWidth(), numbers.getHeight(), torq::Justification::centred);
    }

    if (! showScale)
        return;

    g.setFont (torq::FontOptions (Theme::smallText - 1.0f));

    for (auto db : { -60, -48, -36, -24, -18, -12, -9, -6, -3, 0 })
    {
        const auto y = bottom - xFor ((float) db, height);

        // In a short panel the labels would crowd: -18, -9 and -3 are left out.
        if (height < 240.0f && (db == -9 || db == -3 || db == -18))
            continue;

        g.setColour (Theme::lineStrong);
        g.fillRect ((float) scale.getRight() - 3.0f, y, 3.0f, 1.0f);
        g.setColour (Theme::dimText);
        g.drawText (torq::String (db), scale.getX(), torq::roundToInt (y) - 7, scale.getWidth() - 5, 14, torq::Justification::centredRight);
    }
}

void LevelsPanel::paintAcross (torq::Graphics& g)
{
    auto r = getLocalBounds().reduced (10, 3);
    auto names = r.removeFromLeft (16);
    auto numbers = r.removeFromRight (64);
    r.removeFromRight (8);
    auto lights = r.removeFromRight (10);
    r.removeFromRight (6);
    // The scale goes when there is too little height for it and the bars.
    const auto showScale = r.getHeight() >= 30;
    auto scale = showScale ? r.removeFromBottom (14) : torq::Rectangle<int>();
    const auto bars = r;
    const auto barHeight = (float) torq::jmax (3, (bars.getHeight() - 4) / 2);
    const auto width = (float) bars.getWidth();

    const auto dbAt = [] (float gain) { return torq::Decibels::gainToDecibels (gain, -200.0f); };

    for (int ch = 0; ch < 2; ++ch)
    {
        const auto y = (float) bars.getY() + (float) ch * (barHeight + 4.0f);
        const torq::Rectangle<float> bar ((float) bars.getX(), y, width, barHeight);
        const auto light = Theme::current().light;
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (bar, 2.5f);

        const auto innerBar = bar.reduced (1.0f);
        const auto toMid = xFor (-6.0f, innerBar.getWidth());
        const auto filledW = xFor (dbAt (level[ch]), innerBar.getWidth());

        if (filledW > 0.5f)
        {
            g.setGradientFill (torq::ColourGradient::horizontal (Theme::meterLow, innerBar.getX(), Theme::meterMid, innerBar.getX() + toMid));
            g.fillRect (innerBar.withWidth (torq::jmin (filledW, toMid)));

            if (filledW > toMid)
            {
                g.setColour (Theme::meterHigh);
                g.fillRect (innerBar.withTrimmedLeft (toMid).withWidth (filledW - toMid));
            }

            // Subtle LED segment dividers across the illuminated bar.
            g.setColour (Theme::base.withAlpha (0.28f));
            for (float sx = innerBar.getX() + 5.0f; sx < innerBar.getX() + filledW; sx += 5.0f)
                g.fillRect (sx, innerBar.getY(), 1.0f, innerBar.getHeight());
        }

        if (hold[ch] > 0.0f)
        {
            g.setColour (Theme::textStrong);
            g.fillRect (innerBar.getX() + xFor (dbAt (hold[ch]), innerBar.getWidth()) - 1.0f, innerBar.getY(), 2.0f, innerBar.getHeight());
        }

        g.setColour (Theme::line.withAlpha (0.80f));
        g.drawRoundedRectangle (bar.reduced (0.5f), 2.5f, 1.0f);

        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (Theme::smallText, torq::Font::bold));
        g.drawText (ch == 0 ? "L" : "R", names.getX(), (int) y, names.getWidth(), (int) barHeight, torq::Justification::centredLeft);

        const torq::Rectangle<float> clipRect ((float) lights.getX(), y, (float) lights.getWidth(), barHeight);
        if (clipped[ch] && ! light)
        {
            g.setColour (Theme::danger.withAlpha (0.34f));
            g.fillRoundedRectangle (clipRect.expanded (1.5f), 3.0f);
        }
        g.setColour (clipped[ch] ? Theme::danger : Theme::clipOff);
        g.fillRoundedRectangle (clipRect, 2.5f);
        g.setColour ((clipped[ch] ? Theme::danger.brighter (0.2f) : Theme::line).withAlpha (0.75f));
        g.drawRoundedRectangle (clipRect.reduced (0.5f), 2.5f, 0.8f);

        const torq::Rectangle<float> numPill ((float) numbers.getX() + 4.0f, y, (float) numbers.getWidth() - 4.0f, barHeight);
        g.setColour (Theme::inset.withAlpha (0.85f));
        g.fillRoundedRectangle (numPill, 3.0f);
        g.setColour (Theme::line.withAlpha (0.65f));
        g.drawRoundedRectangle (numPill.reduced (0.5f), 3.0f, 0.8f);

        g.setColour (clipped[ch] ? Theme::danger.brighter (0.3f) : Theme::text);
        g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 11.5f, torq::Font::bold));
        g.drawText (readout (ch), numPill.reduced (5.0f, 0.0f).toNearestInt(), torq::Justification::centredRight);
    }

    if (! showScale)
        return;

    g.setFont (torq::FontOptions (Theme::smallText - 1.0f));

    for (auto db : { -60, -48, -36, -24, -18, -12, -9, -6, -3, 0 })
    {
        const auto x = (float) bars.getX() + xFor ((float) db, width);
        g.setColour (Theme::lineStrong);
        g.fillRect (x, (float) scale.getY(), 1.0f, 3.0f);
        g.setColour (Theme::dimText);
        g.drawText (torq::String (db), torq::roundToInt (x) - 15, scale.getY() + 2, 30, scale.getHeight() - 2, torq::Justification::centred);
    }
}
