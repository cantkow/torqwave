#include "tq/Gui.h"

#include <algorithm>
#include <cmath>

namespace tq
{
Component::~Component()
{
    if (parent != nullptr)
        parent->removeChildComponent (this);
    for (Component* c : children)
        if (c) c->parent = nullptr;
}

void Component::setBounds (Rect<int> r)
{
    if (bounds == r)
        return;
    bounds = r;
    resized();
    repaint();
}

void Component::setVisible (bool shouldBeVisible)
{
    if (visible == shouldBeVisible)
        return;
    visible = shouldBeVisible;
    repaint();
}

void Component::addChildComponent (Component* child)
{
    if (! child || child == this)
        return;
    if (child->parent != nullptr)
        child->parent->removeChildComponent (child);
    child->parent = this;
    children.push_back (child);
    repaint();
}

void Component::addAndMakeVisible (Component* child)
{
    if (! child) return;
    addChildComponent (child);
    child->setVisible (true);
}

void Component::removeChildComponent (Component* child)
{
    if (! child) return;
    const auto it = std::find (children.begin(), children.end(), child);
    if (it != children.end())
    {
        (*it)->parent = nullptr;
        children.erase (it);
        repaint();
    }
}

void Component::repaint()
{
    dirty = true;
    Component* p = this;
    while (p->parent != nullptr)
    {
        p = p->parent;
        p->dirty = true;
    }
    if (p->onNeedsHostRepaint)
        p->onNeedsHostRepaint();
}

Component* Component::findComponentAt (Point<float> localPt)
{
    if (! visible || ! getLocalBounds().contains (static_cast<int> (localPt.x), static_cast<int> (localPt.y)))
        return nullptr;

    // Reverse child order so topmost child wins hit-testing
    for (auto it = children.rbegin(); it != children.rend(); ++it)
    {
        Component* c = *it;
        if (! c || ! c->isVisible())
            continue;
        const Point<float> childPt { localPt.x - static_cast<float> (c->bounds.x),
                                     localPt.y - static_cast<float> (c->bounds.y) };
        if (Component* hit = c->findComponentAt (childPt))
            return hit;
    }
    return this;
}

void Component::renderSubtree (Canvas& g)
{
    if (! visible || bounds.isEmpty())
        return;

    g.saveState();
    g.reduceClipRegion (getLocalBounds());
    paint (g);

    for (Component* c : children)
    {
        if (! c || ! c->isVisible() || c->bounds.isEmpty())
            continue;
        g.saveState();
        g.addTransform (AffineTransform::translation (static_cast<float> (c->bounds.x),
                                                      static_cast<float> (c->bounds.y)));
        c->renderSubtree (g);
        g.restoreState();
    }

    paintOverChildren (g);
    g.restoreState();
    dirty = false;
}

void Component::renderToImage (ImageBuffer& target, float scaleFactor)
{
    const int pxW = max (1, roundToInt (static_cast<float> (bounds.w) * scaleFactor));
    const int pxH = max (1, roundToInt (static_cast<float> (bounds.h) * scaleFactor));
    if (target.width != pxW || target.height != pxH)
    {
        target.width = pxW;
        target.height = pxH;
        target.rgba.assign (static_cast<size_t> (pxW) * static_cast<size_t> (pxH) * 4u, 0);
    }

    Canvas canvas (target);
    if (scaleFactor != 1.0f)
        canvas.addTransform (AffineTransform::scale (scaleFactor, scaleFactor));
    renderSubtree (canvas);
}

//==============================================================================
// Standard Design G1 Widgets
Label::Label (std::string textValue, const FontFace* fontFace)
    : text (std::move (textValue)), font (fontFace) {}

void Label::setText (std::string t)
{
    if (text == t) return;
    text = std::move (t);
    repaint();
}

void Label::paint (Canvas& g)
{
    if (! font || ! font->isValid() || text.empty())
        return;
    g.setColour (colour);
    const float baseline = static_cast<float> (getHeight()) * 0.5f + fontSize * 0.35f;
    g.drawText (*font, fontSize, text, 4.0f, baseline);
}

TextButton::TextButton (std::string label, const FontFace* fontFace)
    : text (std::move (label)), font (fontFace) {}

void TextButton::paint (Canvas& g)
{
    const UiPalette pal;
    const Rect<float> r { 0.0f, 0.0f, static_cast<float> (getWidth()), static_cast<float> (getHeight()) };
    Colour fill = pal.raised;
    if (toggled)      fill = pal.brandOrange;
    else if (down)    fill = pal.surface;
    else if (hovered) fill = pal.hover;

    g.setColour (fill);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (toggled ? pal.brandOrange : pal.line);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);

    if (font && font->isValid() && ! text.empty())
    {
        const float fontSize = 13.0f;
        const float tw = font->measureTextWidth (text, fontSize);
        const float tx = max (4.0f, (r.w - tw) * 0.5f);
        const float ty = r.h * 0.5f + fontSize * 0.35f;
        g.setColour (pal.text);
        g.drawText (*font, fontSize, text, tx, ty);
    }
}

void TextButton::mouseUp (const MouseEvent& e)
{
    const bool wasDown = down;
    down = false;
    if (wasDown && isEnabled() && getLocalBounds().contains (static_cast<int> (e.position.x), static_cast<int> (e.position.y)))
    {
        if (clickingToggles)
            toggled = ! toggled;
        if (onClick)
            onClick();
    }
    repaint();
}

Slider::Slider (Style s) : style (s) {}

void Slider::setRange (double minVal, double maxVal)
{
    minValue = minVal;
    maxValue = max (minVal, maxVal);
    value = clamp (minValue, maxValue, value);
    repaint();
}

void Slider::setValue (double v, bool notify)
{
    const double clamped = clamp (minValue, maxValue, v);
    if (clamped == value) return;
    value = clamped;
    repaint();
    if (notify && onValueChange)
        onValueChange (value);
}

void Slider::paint (Canvas& g)
{
    const UiPalette pal;
    const float w = static_cast<float> (getWidth());
    const float h = static_cast<float> (getHeight());
    const float norm = (maxValue > minValue) ? static_cast<float> ((value - minValue) / (maxValue - minValue)) : 0.0f;

    if (style == Style::linearHorizontal)
    {
        const float cy = h * 0.5f;
        g.setColour (pal.surface);
        g.fillRoundedRectangle ({ 4.0f, cy - 3.0f, max (0.0f, w - 8.0f), 6.0f }, 3.0f);
        g.setColour (pal.brandOrange);
        g.fillRoundedRectangle ({ 4.0f, cy - 3.0f, max (0.0f, (w - 8.0f) * norm), 6.0f }, 3.0f);
        const float tx = 4.0f + max (0.0f, w - 8.0f) * norm;
        g.setColour (pal.text);
        g.fillEllipse ({ tx - 6.0f, cy - 6.0f, 12.0f, 12.0f });
    }
    else if (style == Style::linearVertical)
    {
        const float cx = w * 0.5f;
        const float trackH = max (0.0f, h - 8.0f);
        g.setColour (pal.surface);
        g.fillRoundedRectangle ({ cx - 3.0f, 4.0f, 6.0f, trackH }, 3.0f);
        const float fillH = trackH * norm;
        g.setColour (pal.brandOrange);
        g.fillRoundedRectangle ({ cx - 3.0f, 4.0f + trackH - fillH, 6.0f, fillH }, 3.0f);
        const float ty = 4.0f + trackH - fillH;
        g.setColour (pal.text);
        g.fillEllipse ({ cx - 6.0f, ty - 6.0f, 12.0f, 12.0f });
    }
    else // rotary knob
    {
        const float rad = min (w, h) * 0.5f - 4.0f;
        const float cx = w * 0.5f, cy = h * 0.5f;
        g.setColour (pal.raised);
        g.fillEllipse ({ cx - rad, cy - rad, rad * 2.0f, rad * 2.0f });
        g.setColour (pal.line);
        g.drawEllipse ({ cx - rad, cy - rad, rad * 2.0f, rad * 2.0f }, 1.5f);

        const float angle = static_cast<float> ((2.25 * pi) - norm * (1.5 * pi));
        const float px = cx + std::cos (angle) * (rad * 0.72f);
        const float py = cy - std::sin (angle) * (rad * 0.72f);
        g.setColour (pal.brandOrange);
        g.drawLine (cx, cy, px, py, 2.5f);
    }
}

void Slider::mouseDown (const MouseEvent& e)
{
    dragStartPos = e.position;
    dragStartVal = value;
    updateFromMouse (e);
}

void Slider::mouseDrag (const MouseEvent& e)
{
    updateFromMouse (e);
}

void Slider::updateFromMouse (const MouseEvent& e)
{
    if (! isEnabled() || maxValue <= minValue) return;
    double norm = 0.0;
    if (style == Style::linearHorizontal)
        norm = clamp (0.0, 1.0, static_cast<double> (e.position.x - 4.0f) / max (1.0, static_cast<double> (getWidth() - 8)));
    else if (style == Style::linearVertical)
        norm = 1.0 - clamp (0.0, 1.0, static_cast<double> (e.position.y - 4.0f) / max (1.0, static_cast<double> (getHeight() - 8)));
    else
        norm = clamp (0.0, 1.0, (dragStartVal - minValue) / (maxValue - minValue)
                                + static_cast<double> (dragStartPos.y - e.position.y) / 150.0);
    setValue (minValue + norm * (maxValue - minValue), true);
}
}
