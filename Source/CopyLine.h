#pragma once

#include <torq/TorqHeader.h>

/** A block of text for a dialog, laid out at a set width in the dialog's message font, whose last
    line is a value that copies itself to the clipboard when clicked, with either button, and reads
    "Copied" for a moment after. */
class CopyLine final : public torq::Component,
                       private torq::Timer
{
public:
    CopyLine (torq::String textAbove, torq::String valueToCopy, int width)
        : text (std::move (textAbove)), value (std::move (valueToCopy))
    {
        setSize (width, 10);
        layOut();
    }

    /** What the last line reads now: the value, or "Copied" just after a click. */
    torq::String getShownText() const                 { return copied ? "Copied" : value; }
    bool isShowingCopied() const noexcept             { return copied; }

    /** Where the value is drawn (the last line), in the component's coordinates. */
    torq::Rectangle<int> getValueArea() const         { return { 0, valueTop, getWidth(), getHeight() - valueTop }; }

    void paint (torq::Graphics& g) override
    {
        above.draw (g, getLocalBounds().withHeight (valueTop).toFloat());
        line.draw (g, getValueArea().toFloat());
    }

    void parentHierarchyChanged() override            { layOut(); }
    void lookAndFeelChanged() override                { layOut(); }

    void mouseMove (const torq::MouseEvent& e) override
    {
        setMouseCursor (getValueArea().contains (e.getPosition()) ? torq::MouseCursor::PointingHandCursor : torq::MouseCursor::NormalCursor);
    }

    void mouseExit (const torq::MouseEvent&) override
    {
        setMouseCursor (torq::MouseCursor::NormalCursor);
    }

    void mouseUp (const torq::MouseEvent& e) override
    {
        if (e.mouseWasDraggedSinceMouseDown() || ! getValueArea().contains (e.getPosition()))
            return;

        torq::SystemClipboard::copyTextToClipboard (value);
        copied = true;
        layOut();
        repaint();
        startTimer (1500);
    }

private:
    void layOut()
    {
        const auto font = getLookAndFeel().getAlertWindowMessageFont();
        const auto colour = findColour (torq::AlertWindow::textColourId);
        const auto width = (float) getWidth();

        torq::AttributedString a;
        a.setJustification (torq::Justification::topLeft);
        a.append (text, font, colour);
        above = torq::TextLayout();
        above.createLayout (a, width);

        torq::AttributedString v;
        v.setJustification (torq::Justification::topLeft);
        v.append (getShownText(), font, colour);
        line = torq::TextLayout();
        line.createLayout (v, width);

        valueTop = (int) std::ceil (above.getHeight()) + (int) std::ceil (font.getHeight());
        const auto height = valueTop + (int) std::ceil (line.getHeight()) + 2;

        if (height != getHeight())
            setSize (getWidth(), height);
    }

    void timerCallback() override
    {
        stopTimer();
        copied = false;
        layOut();
        repaint();
    }

    torq::String text, value;
    torq::TextLayout above, line;
    int valueTop = 0;
    bool copied = false;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CopyLine)
};
