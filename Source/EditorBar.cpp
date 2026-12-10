#include "EditorBar.h"
#include "Theme.h"
#include "TransportBar.h"

/** A tool button: an icon drawn in the theme's colours, lit (the accent behind it) when its tool
    is in hand, faint when it can't be used. */
class EditorBar::ToolButton final : public torq::Button
{
public:
    ToolButton (Tool t, int commandId) : torq::Button ({}), tool (t)
    {
        setComponentID (torq::String (commandId));
        setClickingTogglesState (false);
    }

    void paintButton (torq::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        const auto on = getToggleState();

        if (on || highlighted || down)
        {
            g.setColour (on ? Theme::accentDeep : Theme::hover);
            g.fillRoundedRectangle (r, 3.0f);
        }

        const auto ink = ! isEnabled() ? Theme::faintText : on ? Theme::textStrong : Theme::text;
        g.setColour (ink);
        const auto box = torq::Rectangle<float> (16.0f, 16.0f).withCentre (r.getCentre());
        const auto stroke = torq::PathStrokeType (1.5f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded);

        switch (tool)
        {
            case Tool::time:
            {
                // A span of time: a bar at each end, joined across the middle.
                torq::Path span;
                span.startNewSubPath (box.getX() + 2.5f, box.getY() + 3.0f);
                span.lineTo (box.getX() + 2.5f, box.getBottom() - 3.0f);
                span.startNewSubPath (box.getRight() - 2.5f, box.getY() + 3.0f);
                span.lineTo (box.getRight() - 2.5f, box.getBottom() - 3.0f);
                span.startNewSubPath (box.getX() + 2.5f, box.getCentreY());
                span.lineTo (box.getRight() - 2.5f, box.getCentreY());
                g.strokePath (span, stroke);
                break;
            }

            case Tool::box:
            {
                // A box of dashes.
                torq::Path p, dashed;
                p.addRectangle (box.reduced (2.0f, 3.0f));
                const float dashes[] { 2.5f, 2.0f };
                torq::PathStrokeType (1.5f).createDashedStroke (dashed, p, dashes, 2);
                g.fillPath (dashed);
                break;
            }

            case Tool::lasso:
            {
                // A loop of rope with its end trailing down to the left.
                torq::Path rope;
                rope.addEllipse (box.getX() + 4.5f, box.getY() + 2.0f, 10.0f, 6.5f);
                rope.startNewSubPath (box.getX() + 6.0f, box.getY() + 7.5f);
                rope.quadraticTo (box.getX() + 3.0f, box.getY() + 9.0f, box.getX() + 2.5f, box.getBottom() - 1.5f);
                g.strokePath (rope, stroke);
                break;
            }

            case Tool::brush:
            {
                // A stroke of paint ending in a round dab.
                torq::Path trail;
                trail.startNewSubPath (box.getX() + 2.5f, box.getBottom() - 2.5f);
                trail.quadraticTo (box.getX() + 5.0f, box.getY() + 6.0f, box.getRight() - 5.0f, box.getY() + 5.0f);
                g.strokePath (trail, torq::PathStrokeType (2.5f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
                g.fillEllipse (torq::Rectangle<float> (7.0f, 7.0f).withCentre ({ box.getRight() - 5.0f, box.getY() + 5.0f }));
                break;
            }

            case Tool::hand:
            {
                // An open hand: a palm with four fingers up and a thumb out.
                torq::Path hand;
                hand.addRoundedRectangle (box.getX() + 4.5f, box.getY() + 7.0f, 8.5f, 7.0f, 2.5f);
                g.fillPath (hand);
                torq::Path fingers;

                for (int i = 0; i < 4; ++i)
                {
                    const auto fx = box.getX() + 5.5f + (float) i * 2.2f;
                    fingers.startNewSubPath (fx, box.getY() + 8.0f);
                    fingers.lineTo (fx, box.getY() + (i == 1 || i == 2 ? 1.8f : 3.0f));
                }

                fingers.startNewSubPath (box.getX() + 5.0f, box.getY() + 11.0f);
                fingers.lineTo (box.getX() + 2.0f, box.getY() + 8.0f);
                g.strokePath (fingers, torq::PathStrokeType (1.7f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
                break;
            }

            case Tool::heal:
            {
                // A plaster laid across: a rounded strip with its pad in the middle.
                const auto centre = box.getCentre();
                const auto turn = torq::AffineTransform::rotation (-torq::MathConstants<float>::pi / 4.0f, centre.x, centre.y);
                torq::Path strip;
                strip.addRoundedRectangle (torq::Rectangle<float> (15.0f, 6.5f).withCentre (centre), 3.0f);
                g.fillPath (strip, turn);
                g.setColour (on ? Theme::accentDeep : Theme::surface);
                torq::Path pad;
                pad.addRectangle (torq::Rectangle<float> (4.0f, 3.5f).withCentre (centre));
                g.fillPath (pad, turn);
                break;
            }
        }
    }

private:
    Tool tool;
};

EditorBar::EditorBar (torq::ApplicationCommandManager& c, WaveformView& v, const AudioDocument& d, Commands commandIds)
    : commands (c), view (v), document (d), ids (commandIds)
{
    fields = { { "Cursor", {}, ids.goToTime, {} }, { "Selection", {}, ids.setSelection, {} }, { "View", {}, 0, {} } };

    run = [this] (int id) { commands.invokeDirectly (id, true); };

    const auto add = [this] (torq::OwnedArray<torq::TextButton>& group, int id, const torq::String& text)
    {
        auto* b = group.add (new torq::TextButton (text));
        b->setComponentID (torq::String (id));
        b->onClick = [this, id] { if (run) run (id); };
        addAndMakeVisible (b);
    };

    const auto minus = torq::String::fromUTF8 ("\xe2\x88\x92");   // a real minus sign
    add (horizontal, ids.zoomOut, minus);
    add (horizontal, ids.zoomIn, "+");
    add (horizontal, ids.zoomFit, "Fit");
    add (vertical, ids.verticalOut, minus);
    add (vertical, ids.verticalIn, "+");
    add (vertical, ids.verticalReset, "1x");

    for (auto [tool, id] : { std::pair (Tool::time, ids.timeTool), std::pair (Tool::box, ids.boxTool), std::pair (Tool::lasso, ids.lassoTool),
                             std::pair (Tool::brush, ids.brushTool), std::pair (Tool::heal, ids.heal), std::pair (Tool::hand, ids.handTool) })
    {
        auto* b = tools.add (new ToolButton (tool, id));
        b->onClick = [this, id] { if (run) run (id); update(); };
        addAndMakeVisible (b);
    }

    commands.getKeyMappings()->addChangeListener (this);
    refreshTooltips();
    update();
    startTimerHz (10);
}

EditorBar::~EditorBar()
{
    commands.getKeyMappings()->removeChangeListener (this);
}

torq::TextButton& EditorBar::getButton (int id)
{
    for (auto* group : { &horizontal, &vertical })
        for (auto* b : *group)
            if (b->getComponentID() == torq::String (id))
                return *b;

    jassertfalse;
    return *horizontal.getFirst();
}

torq::Button& EditorBar::getToolButton (Tool tool)
{
    return *tools[(int) tool];
}

torq::String EditorBar::verticalText (double zoom)
{
    return torq::String (zoom, zoom < 10.0 && ! torq::exactlyEqual (zoom, std::round (zoom)) ? 1 : 0) + "x";
}

void EditorBar::refreshTooltips()
{
    for (auto* group : { &horizontal, &vertical })
        for (auto* b : *group)
            b->setTooltip (TransportBar::tooltipFor (commands, b->getComponentID().getIntValue()));

    for (auto* b : tools)
        b->setTooltip (TransportBar::tooltipFor (commands, b->getComponentID().getIntValue()));
}

void EditorBar::timerCallback()
{
    update();
}

void EditorBar::update()
{
    // The times.
    const auto rate = document.getSampleRate();
    const auto has = document.hasAudio() && rate > 0.0;
    const auto time = [rate] (double frames) { return TransportBar::SelectionPanel::format ((torq::int64) std::llround (frames), rate); };
    const auto dash = torq::String::fromUTF8 ("\xe2\x80\x93");
    const auto selection = view.getSelection();
    const auto visible = view.getVisibleFrames();
    const torq::String texts[] = {
        has ? time ((double) view.getCursor()) : torq::String ("-"),
        ! has ? torq::String ("-") : selection.isEmpty() ? torq::String ("none")
                                   : time ((double) selection.getStart()) + " " + dash + " " + time ((double) selection.getEnd())
                                         + "  (" + time ((double) selection.getLength()) + ")",
        has ? time (visible.getStart()) + " " + dash + " " + time (torq::jmin (visible.getEnd(), (double) document.getSnapshot()->getNumFrames()))
            : torq::String ("-")
    };
    bool changed = false;

    for (size_t i = 0; i < fields.size(); ++i)
    {
        if (fields[i].text != texts[i])
        {
            fields[i].text = texts[i];
            changed = true;
        }
    }

    if (changed)
    {
        layOutFields();
        repaint();
    }

    const auto zoom = view.getVerticalZoom();
    const auto text = verticalText (zoom);
    getButton (ids.verticalOut).setEnabled (zoom > 1.0);
    getButton (ids.verticalReset).setEnabled (zoom > 1.0);
    getButton (ids.verticalIn).setEnabled (zoom < WaveformView::maxVerticalZoom);

    if (text != shownVertical)
    {
        shownVertical = text;
        repaint (verticalReadout());
    }

    // The tools: the one in hand lit, Heal on when there is a drawing or a box of frequencies.
    const auto inHand = view.getSpectralTool();
    const bool lit[] = { inHand == WaveformView::SpectralTool::time, inHand == WaveformView::SpectralTool::box,
                         inHand == WaveformView::SpectralTool::lasso, inHand == WaveformView::SpectralTool::brush };

    for (int i = 0; i < 4; ++i)
        if (tools[i]->getToggleState() != lit[i])
            tools[i]->setToggleState (lit[i], torq::dontSendNotification);

    if (const auto handOn = inHand == WaveformView::SpectralTool::hand; tools[5]->getToggleState() != handOn)
        tools[5]->setToggleState (handOn, torq::dontSendNotification);

    const auto canHeal = view.getSpectralShape().isEmpty() ? ! view.getSelection().isEmpty() && ! view.getSpectralBand().isEmpty() : true;

    if (tools[4]->isEnabled() != canHeal)
        tools[4]->setEnabled (canHeal);
}

torq::Rectangle<int> EditorBar::verticalReadout() const
{
    const auto first = vertical.getFirst()->getBounds();
    if (first.isEmpty())
        return {};
    const auto lastH = horizontal.getLast()->getBounds();
    const int x0 = torq::jmax (first.getX() - 86, lastH.getRight() + 4);
    return { x0, 0, torq::jmax (0, first.getX() - 4 - x0), getHeight() };
}

namespace
{
    torq::Font labelFont()   { return torq::FontOptions (Theme::smallText); }
    torq::Font timeFont()    { return torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 12.0f, torq::Font::plain); }
}

void EditorBar::layOutFields()
{
    // Left to right while they fit before the zoom controls.
    const auto limit = horizontal.getFirst()->getX() - 52;
    int x = tools.getLast()->getRight() + 14;

    for (auto& f : fields)
    {
        const auto w = torq::GlyphArrangement::getStringWidthInt (labelFont(), f.name) + 6
                       + torq::GlyphArrangement::getStringWidthInt (timeFont(), f.text) + 8;
        f.bounds = x + w <= limit ? torq::Rectangle<int> (x, 1, w, getHeight() - 1) : torq::Rectangle<int>();
        x = f.bounds.isEmpty() ? limit + 1 : x + w + 14;
    }
}

void EditorBar::mouseUp (const torq::MouseEvent& e)
{
    if (e.mouseWasDraggedSinceMouseDown())
        return;

    for (auto& f : fields)
        if (f.command != 0 && f.bounds.contains (e.getPosition()) && run)
            run (f.command);
}

void EditorBar::mouseMove (const torq::MouseEvent& e)
{
    for (auto& f : fields)
    {
        if (f.command != 0 && f.bounds.contains (e.getPosition()))
        {
            setMouseCursor (torq::MouseCursor::PointingHandCursor);
            setTooltip (TransportBar::tooltipFor (commands, f.command));
            return;
        }
    }

    setMouseCursor (torq::MouseCursor::NormalCursor);
    setTooltip ({});
}

void EditorBar::mouseExit (const torq::MouseEvent&)
{
    setMouseCursor (torq::MouseCursor::NormalCursor);
    setTooltip ({});
}

void EditorBar::paint (torq::Graphics& g)
{
    g.fillAll (Theme::surface);
    g.setColour (Theme::line);
    g.fillRect (0, 0, getWidth(), 1);

    for (auto& f : fields)
    {
        if (f.bounds.isEmpty())
            continue;

        auto r = f.bounds;
        g.setFont (labelFont());
        g.setColour (Theme::dimText);
        g.drawText (f.name, r.removeFromLeft (torq::GlyphArrangement::getStringWidthInt (labelFont(), f.name) + 6),
                    torq::Justification::centredLeft, false);
        g.setFont (timeFont());
        g.setColour (Theme::text);
        g.drawText (f.text, r, torq::Justification::centredLeft, false);
    }

    g.setColour (Theme::line);
    g.fillRect (tools.getLast()->getRight() + 6, 5, 1, getHeight() - 9);

    g.setFont (torq::FontOptions (Theme::smallText));
    g.setColour (Theme::dimText);
    const auto firstH = horizontal.getFirst()->getBounds();
    const auto toolsRight = tools.getLast()->getRight() + 10;
    if (firstH.getX() - 44 >= toolsRight)
        g.drawText ("Zoom", torq::Rectangle<int> (firstH.getX() - 44, 0, 40, getHeight()), torq::Justification::centredRight, false);
    const auto vRect = verticalReadout();
    if (! vRect.isEmpty() && vRect.getX() >= toolsRight)
        g.drawFittedText ((vRect.getWidth() < 68 ? torq::String() : torq::String ("Level ")) + shownVertical,
                          vRect, torq::Justification::centredRight, 1, 0.85f);
}

void EditorBar::resized()
{
    // From the right: the vertical buttons, the level readout, then the horizontal ones.
    auto r = getLocalBounds().withTrimmedTop (1).reduced (4, 2);
    const bool compact = getWidth() < 520;
    const bool ultraCompact = getWidth() < 340;
    const int btnW = compact ? 22 : 24;
    const int fitW = compact ? 28 : 34;
    const int resetW = compact ? 26 : 30;
    const auto place = [&r] (torq::TextButton& b, int width, bool show = true)
    {
        b.setVisible (show);
        if (show)
        {
            b.setBounds (r.removeFromRight (width));
            r.removeFromRight (2);
        }
        else
        {
            b.setBounds ({});
        }
    };

    place (getButton (ids.verticalReset), resetW, ! ultraCompact);
    place (getButton (ids.verticalIn), btnW, ! ultraCompact);
    place (getButton (ids.verticalOut), btnW, ! ultraCompact);
    if (! ultraCompact)
        r.removeFromRight (compact ? 42 : 90);
    place (getButton (ids.zoomFit), fitW, true);
    place (getButton (ids.zoomIn), btnW, true);
    place (getButton (ids.zoomOut), btnW, true);

    // From the left: the tools, Heal a step apart from the four selection tools.
    auto left = getLocalBounds().withTrimmedTop (1).reduced (4, 1);
    const int toolW = compact ? 22 : 26;
    const int groupGap = compact ? 4 : 6;

    for (int i = 0; i < tools.size(); ++i)
    {
        if (i == 4 || i == 5)
            left.removeFromLeft (groupGap);

        tools[i]->setBounds (left.removeFromLeft (toolW));
        left.removeFromLeft (1);
    }

    layOutFields();
}
