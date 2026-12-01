#pragma once

#include "Session.h"

/** A track's or bus's place in a 5.1 or 7.1 master, seen from above: the room as a square with the
    listener in the middle and the front at the top, the five (or seven) speakers on its edge, and the point
    (with, for a width over 0, where its left and right channels land). Click or drag to move the
    point; double-click to put it back in front. Width and LFE are set by sliders beside it. */
class SurroundPad final : public torq::Component,
                          public torq::SettableTooltipClient
{
public:
    SurroundPad();

    void setPan (const SurroundPan& p);

    /** Shows a 7.1 master's seven speakers rather than 5.1's five. */
    void setSevenOne (bool);

    /** Enables 3D Spatial display: shows elevation Z halo, object size ring, and Shift-drag/wheel Z control. */
    void setSpatialMode (bool);
    const SurroundPan& getPan() const noexcept       { return pan; }

    /** Called with the new pan as the point moves: dragging is false for a click or double-click
        and true for the moves after it, so a drag can be one undo step. */
    std::function<void (const SurroundPan&, bool dragging)> onChange;

    /** Called when the mouse is let go, ending a click or drag. */
    std::function<void()> onRelease;

    /** Where a pan point is in the pad's square, and back (kept inside the room). */
    static torq::Point<float> toPad (float x, float y, torq::Rectangle<float> square) noexcept;
    static torq::Point<float> fromPad (torq::Point<float>, torq::Rectangle<float> square) noexcept;

    /** The square the room is drawn in. */
    torq::Rectangle<float> getSquare() const noexcept;

    void paint (torq::Graphics&) override;
    void mouseDown (const torq::MouseEvent&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
    void mouseDoubleClick (const torq::MouseEvent&) override;
    void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override;

private:
    SurroundPan pan;
    bool sevenOne = false;
    bool spatialMode = false;

    void moveTo (torq::Point<float>, bool dragging);
};
