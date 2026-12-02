#include "SurroundPad.h"
#include "Theme.h"

namespace
{
    /** The point on the square's edge in this direction (degrees, 0 in front, negative to the left),
        in pan coordinates. */
    torq::Point<float> onEdge (double degrees)
    {
        const auto a = torq::degreesToRadians (degrees);
        const auto x = std::sin (a), y = std::cos (a);
        const auto reach = 1.0 / torq::jmax (std::abs (x), std::abs (y));
        return { (float) (x * reach), (float) (y * reach) };
    }
}

SurroundPad::SurroundPad()
{
    setTooltip ("Where it plays in the surround master: drag the point, double-click to put it back in front");
    setRepaintsOnMouseActivity (false);
}

void SurroundPad::setSevenOne (bool seven)
{
    if (std::exchange (sevenOne, seven) != seven)
        repaint();
}

void SurroundPad::setSpatialMode (bool spatial)
{
    if (std::exchange (spatialMode, spatial) != spatial)
        repaint();
}

void SurroundPad::setPan (const SurroundPan& p)
{
    if (p == pan)
        return;

    pan = p;
    repaint();
}

torq::Rectangle<float> SurroundPad::getSquare() const noexcept
{
    const auto side = (float) torq::jmin (getWidth(), getHeight()) - 4.0f;
    return getLocalBounds().toFloat().withSizeKeepingCentre (side, side);
}

torq::Point<float> SurroundPad::toPad (float x, float y, torq::Rectangle<float> square) noexcept
{
    const auto c = square.getCentre();
    return { c.x + x * square.getWidth() * 0.5f, c.y - y * square.getHeight() * 0.5f };
}

torq::Point<float> SurroundPad::fromPad (torq::Point<float> p, torq::Rectangle<float> square) noexcept
{
    const auto c = square.getCentre();
    const auto halfWidth = torq::jmax (1.0f, square.getWidth() * 0.5f), halfHeight = torq::jmax (1.0f, square.getHeight() * 0.5f);
    return { torq::jlimit (-1.0f, 1.0f, (p.x - c.x) / halfWidth), torq::jlimit (-1.0f, 1.0f, (c.y - p.y) / halfHeight) };
}

void SurroundPad::paint (torq::Graphics& g)
{
    const auto square = getSquare();

    g.setColour (Theme::inset);
    g.fillRect (square);
    g.setColour (isEnabled() ? Theme::lineStrong : Theme::line);
    g.drawRect (square, 1.0f);

    // The listener, and the speakers on the edge: L R C in front, Ls Rs behind (in 7.1, Lss Rss at
    // the sides and Lrs Rrs behind).
    g.setColour (Theme::faintText);
    g.fillEllipse (torq::Rectangle<float> (4.0f, 4.0f).withCentre (square.getCentre()));
    static const std::vector<double> fiveOne { -30.0, 30.0, 0.0, -110.0, 110.0 }, sevenOneSpeakers { -30.0, 30.0, 0.0, -90.0, 90.0, -135.0, 135.0 };

    for (const auto degrees : sevenOne ? sevenOneSpeakers : fiveOne)
    {
        const auto e = onEdge (degrees);
        g.setColour (Theme::dimText);
        g.fillRect (torq::Rectangle<float> (5.0f, 5.0f).withCentre (toPad (e.x, e.y, square)));
    }

    // Where the left and right channels land, then the point (dimmed when it follows envelopes).
    const auto alpha = isEnabled() ? 1.0f : 0.6f;
    const auto offset = torq::jlimit (0.0f, 1.0f, pan.width) * std::tan (torq::degreesToRadians (30.0f));
    const auto point = toPad (pan.x, pan.y, square);

    if (offset > 0.0f)
    {
        g.setColour (Theme::accentLight.withAlpha (0.8f * alpha));

        for (const auto side : { -1.0f, 1.0f })
        {
            const auto channel = toPad (torq::jlimit (-1.0f, 1.0f, pan.x + side * offset), pan.y, square);
            g.drawLine ({ point, channel }, 1.0f);
            g.fillEllipse (torq::Rectangle<float> (5.0f, 5.0f).withCentre (channel));
        }
    }

    if (spatialMode && pan.size > 0.01f)
    {
        const float haloR = 7.0f + pan.size * (square.getWidth() * 0.28f);
        g.setColour (Theme::brandOrange().withAlpha (0.16f * alpha));
        g.fillEllipse (torq::Rectangle<float> (haloR * 2.0f, haloR * 2.0f).withCentre (point));
    }

    if (spatialMode && pan.z > 0.01f)
    {
        // Glowing orange height ring expands as object rises toward ceiling (z -> +1.0)
        const float zRing = 11.0f + pan.z * 12.0f;
        g.setColour (Theme::brandOrange().withAlpha (0.85f * alpha));
        g.drawEllipse (torq::Rectangle<float> (zRing, zRing).withCentre (point), 1.6f);
    }
    else if (spatialMode && pan.z < -0.01f)
    {
        // Distinct sub-ear floor ring indicates negative Z elevation (z -> -1.0)
        const float zRing = 11.0f + (-pan.z) * 12.0f;
        g.setColour (Theme::accentLight.withAlpha (0.85f * alpha));
        g.drawEllipse (torq::Rectangle<float> (zRing, zRing).withCentre (point), 1.3f);
    }

    g.setColour ((spatialMode ? Theme::brandOrange() : Theme::accent).withAlpha (alpha));
    g.fillEllipse (torq::Rectangle<float> (9.0f, 9.0f).withCentre (point));

    if (spatialMode)
    {
        g.setColour (Theme::dimText);
        g.setFont (torq::FontOptions (9.5f));
        g.drawText ("Z " + torq::String (pan.z, 2), square.toNearestInt().reduced (3, 2).removeFromBottom (12), torq::Justification::right);
    }
}

void SurroundPad::moveTo (torq::Point<float> p, bool dragging)
{
    const auto at = fromPad (p, getSquare());
    auto next = pan;
    next.x = at.x;
    next.y = at.y;

    if (next == pan)
        return;

    pan = next;
    repaint();

    if (onChange != nullptr)
        onChange (pan, dragging);
}

void SurroundPad::mouseDown (const torq::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        moveTo (e.position, false);
}

void SurroundPad::mouseDrag (const torq::MouseEvent& e)
{
    if (! e.mods.isPopupMenu())
        moveTo (e.position, true);
}

void SurroundPad::mouseUp (const torq::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && onRelease != nullptr)
        onRelease();
}

void SurroundPad::mouseDoubleClick (const torq::MouseEvent&)
{
    if (torq::exactlyEqual (pan.x, 0.0f) && torq::exactlyEqual (pan.y, 1.0f) && (! spatialMode || torq::exactlyEqual (pan.z, 0.0f)))
        return;

    pan.x = 0.0f;
    pan.y = 1.0f;
    if (spatialMode)
        pan.z = 0.0f;
    repaint();

    if (onChange != nullptr)
        onChange (pan, false);
}

void SurroundPad::mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails& wheel)
{
    if (! spatialMode || ! isEnabled())
        return;

    const float nextZ = torq::jlimit (-1.0f, 1.0f, pan.z + wheel.deltaY * 0.25f);
    if (torq::exactlyEqual (nextZ, pan.z))
        return;

    pan.z = nextZ;
    repaint();

    if (onChange != nullptr)
        onChange (pan, false);
}
