#include "tq/Widgets.h"

#include <algorithm>
#include <cmath>

namespace tq
{
//==============================================================================
ToggleButton::ToggleButton (std::string label, const FontFace* fontFace)
    : text (std::move (label)), font (fontFace) {}

void ToggleButton::setToggleState (bool on, bool notify)
{
    if (checked == on) return;
    checked = on;
    repaint();
    if (notify && onClick)
        onClick();
}

void ToggleButton::paint (Canvas& g)
{
    const UiPalette pal;
    const float h = static_cast<float> (getHeight());
    const float box = min (16.0f, h - 4.0f);
    const float by = (h - box) * 0.5f;
    const Rect<float> r { 2.0f, by, box, box };

    g.setColour (checked ? pal.brandOrange : pal.surface);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (checked ? pal.brandOrange : pal.line);
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    if (checked)
    {
        g.setColour (Colour (0xffffffffu));
        g.drawLine (r.x + box * 0.22f, r.y + box * 0.52f, r.x + box * 0.44f, r.y + box * 0.74f, 1.8f);
        g.drawLine (r.x + box * 0.44f, r.y + box * 0.74f, r.x + box * 0.78f, r.y + box * 0.28f, 1.8f);
    }

    if (font && font->isValid() && ! text.empty())
    {
        g.setColour (pal.text);
        g.drawText (*font, 13.0f, text, box + 8.0f, h * 0.5f + 4.5f);
    }
}

void ToggleButton::mouseUp (const MouseEvent& e)
{
    if (isEnabled() && getLocalBounds().contains (static_cast<int> (e.position.x), static_cast<int> (e.position.y)))
        setToggleState (! checked, true);
}

//==============================================================================
ComboBox::ComboBox (const FontFace* fontFace) : font (fontFace) {}

void ComboBox::addItem (std::string text, int itemId)
{
    if (itemId != 0)
        items.push_back ({ itemId, std::move (text) });
}

void ComboBox::clear()
{
    items.clear();
    selectedId = 0;
    repaint();
}

void ComboBox::setSelectedId (int itemId, bool notify)
{
    if (selectedId == itemId) return;
    selectedId = itemId;
    repaint();
    if (notify && onChange)
        onChange();
}

void ComboBox::setSelectedItemIndex (int idx, bool notify)
{
    if (idx >= 0 && idx < static_cast<int> (items.size()))
        setSelectedId (items[static_cast<size_t> (idx)].id, notify);
}

std::string ComboBox::getText() const
{
    for (const auto& it : items)
        if (it.id == selectedId)
            return it.text;
    return {};
}

void ComboBox::paint (Canvas& g)
{
    const UiPalette pal;
    const auto r = getLocalBounds().toFloat();
    g.setColour (pal.raised);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (pal.line);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);

    const std::string cur = getText();
    if (font && font->isValid() && ! cur.empty())
    {
        g.setColour (pal.text);
        g.drawText (*font, 13.0f, cur, 8.0f, r.h * 0.5f + 4.5f);
    }

    // Dropdown chevron
    const float cx = r.w - 14.0f, cy = r.h * 0.5f;
    g.setColour (pal.dimText);
    g.drawLine (cx - 4.0f, cy - 2.0f, cx, cy + 2.5f, 1.5f);
    g.drawLine (cx, cy + 2.5f, cx + 4.0f, cy - 2.0f, 1.5f);
}

void ComboBox::mouseDown (const MouseEvent&)
{
    if (! isEnabled() || items.empty()) return;
    // Cycle to next item when clicked directly (full PopupMenu overlay is driven by parent window)
    size_t idx = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].id == selectedId) { idx = (i + 1) % items.size(); break; }
    setSelectedId (items[idx].id, true);
}

//==============================================================================
TextEditor::TextEditor (const FontFace* fontFace) : font (fontFace) {}

void TextEditor::setText (std::string t, bool notify)
{
    if (text == t) return;
    text = std::move (t);
    caretPos = min (caretPos, text.size());
    repaint();
    if (notify && onTextChange)
        onTextChange();
}

void TextEditor::setTextToShowWhenEmpty (std::string placeholder, Colour c)
{
    emptyText = std::move (placeholder);
    emptyColour = c;
    repaint();
}

void TextEditor::insertTextAtCaret (std::string_view s)
{
    if (readOnly || s.empty()) return;
    caretPos = min (caretPos, text.size());
    text.insert (caretPos, s);
    caretPos += s.size();
    repaint();
    if (onTextChange) onTextChange();
}

void TextEditor::paint (Canvas& g)
{
    const UiPalette pal;
    const auto r = getLocalBounds().toFloat();
    g.setColour (pal.surface);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (focused ? pal.brandOrange : pal.line);
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    if (font && font->isValid())
    {
        const float baseline = multiLine ? 18.0f : (r.h * 0.5f + 4.5f);
        if (text.empty() && ! emptyText.empty())
        {
            g.setColour (emptyColour);
            g.drawText (*font, 13.0f, emptyText, 6.0f, baseline);
        }
        else if (! text.empty())
        {
            g.setColour (pal.text);
            g.drawText (*font, 13.0f, text, 6.0f, baseline);
        }
        if (focused && ! readOnly)
        {
            const float cx = 6.0f + font->measureTextWidth (text.substr (0, caretPos), 13.0f);
            g.setColour (pal.brandOrange);
            g.drawLine (cx, 4.0f, cx, max (18.0f, r.h - 4.0f), 1.5f);
        }
    }
}

void TextEditor::mouseDown (const MouseEvent&)
{
    focused = true;
    caretPos = text.size();
    repaint();
}

bool TextEditor::keyPressed (const KeyEvent& e)
{
    if (! isEnabled()) return false;
    if (e.unicodeChar == 27) // Escape
    {
        focused = false;
        repaint();
        if (onEscapeKey) onEscapeKey();
        return true;
    }
    if (e.unicodeChar == '\r' || e.unicodeChar == '\n')
    {
        if (multiLine && ! readOnly) insertTextAtCaret ("\n");
        else if (onReturnKey) onReturnKey();
        return true;
    }
    if ((e.unicodeChar == 8 || e.unicodeChar == 127) && ! readOnly) // Backspace
    {
        if (caretPos > 0 && ! text.empty())
        {
            text.erase (caretPos - 1, 1);
            --caretPos;
            repaint();
            if (onTextChange) onTextChange();
        }
        return true;
    }
    if (e.unicodeChar >= 32 && e.unicodeChar < 127 && ! readOnly)
    {
        char ch = static_cast<char> (e.unicodeChar);
        insertTextAtCaret (std::string_view (&ch, 1));
        return true;
    }
    return false;
}

//==============================================================================
ScrollBar::ScrollBar (bool isVertical) : vertical (isVertical) {}

void ScrollBar::setRangeLimits (double minimum, double maximum)
{
    minLim = minimum;
    maxLim = max (minimum, maximum);
    setCurrentRange (rangeStart, rangeSize, false);
}

void ScrollBar::setCurrentRange (double start, double size, bool notify)
{
    rangeSize = clamp (0.0, maxLim - minLim, size);
    const double clamped = clamp (minLim, max (minLim, maxLim - rangeSize), start);
    if (clamped == rangeStart) { repaint(); return; }
    rangeStart = clamped;
    repaint();
    if (notify && onScroll) onScroll (rangeStart);
}

void ScrollBar::paint (Canvas& g)
{
    const UiPalette pal;
    const auto r = getLocalBounds().toFloat();
    g.setColour (pal.surface);
    g.fillRect (r);

    const double span = max (1e-6, maxLim - minLim);
    const float fracStart = static_cast<float> ((rangeStart - minLim) / span);
    const float fracSize  = clamp (0.08f, 1.0f, static_cast<float> (rangeSize / span));

    g.setColour (pal.line);
    if (vertical)
        g.fillRoundedRectangle ({ 2.0f, r.h * fracStart, max (2.0f, r.w - 4.0f), max (12.0f, r.h * fracSize) }, 3.0f);
    else
        g.fillRoundedRectangle ({ r.w * fracStart, 2.0f, max (12.0f, r.w * fracSize), max (2.0f, r.h - 4.0f) }, 3.0f);
}

void ScrollBar::mouseDown (const MouseEvent& e)
{
    dragStartPos = e.position;
    dragStartVal = rangeStart;
}

void ScrollBar::mouseDrag (const MouseEvent& e)
{
    const double span = max (1e-6, maxLim - minLim);
    const float pixels = vertical ? static_cast<float> (max (1, getHeight())) : static_cast<float> (max (1, getWidth()));
    const float deltaPx = vertical ? (e.position.y - dragStartPos.y) : (e.position.x - dragStartPos.x);
    setCurrentRange (dragStartVal + (static_cast<double> (deltaPx) / static_cast<double> (pixels)) * span, rangeSize, true);
}

//==============================================================================
Viewport::Viewport()
{
    addChildComponent (&vBar);
    addChildComponent (&hBar);
    vBar.onScroll = [this] (double pos) { setViewPosition (viewX, roundToInt (static_cast<float> (pos))); };
    hBar.onScroll = [this] (double pos) { setViewPosition (roundToInt (static_cast<float> (pos)), viewY); };
}

void Viewport::setViewedComponent (Component* content)
{
    if (viewed) removeChildComponent (viewed);
    viewed = content;
    if (viewed) addAndMakeVisible (viewed);
    updateScrollBars();
}

void Viewport::setViewPosition (int x, int y)
{
    const int maxX = viewed ? max (0, viewed->getWidth() - getWidth()) : 0;
    const int maxY = viewed ? max (0, viewed->getHeight() - getHeight()) : 0;
    viewX = clamp (0, maxX, x);
    viewY = clamp (0, maxY, y);
    if (viewed)
        viewed->setBounds (-viewX, -viewY, viewed->getWidth(), viewed->getHeight());
    updateScrollBars();
}

void Viewport::resized() { updateScrollBars(); }

void Viewport::mouseWheelMove (const MouseWheelEvent& e)
{
    setViewPosition (viewX - roundToInt (e.deltaX * 24.0f), viewY - roundToInt (e.deltaY * 24.0f));
}

void Viewport::updateScrollBars()
{
    const bool needV = viewed && viewed->getHeight() > getHeight();
    const bool needH = viewed && viewed->getWidth() > getWidth();
    vBar.setVisible (needV);
    hBar.setVisible (needH);
    const int barW = 10;
    if (needV)
    {
        vBar.setBounds (getWidth() - barW, 0, barW, getHeight() - (needH ? barW : 0));
        vBar.setRangeLimits (0.0, static_cast<double> (viewed->getHeight()));
        vBar.setCurrentRange (static_cast<double> (viewY), static_cast<double> (getHeight()), false);
    }
    if (needH)
    {
        hBar.setBounds (0, getHeight() - barW, getWidth() - (needV ? barW : 0), barW);
        hBar.setRangeLimits (0.0, static_cast<double> (viewed->getWidth()));
        hBar.setCurrentRange (static_cast<double> (viewX), static_cast<double> (getWidth()), false);
    }
    repaint();
}

//==============================================================================
ListBox::ListBox (ListBoxModel* m) : model (m) {}

void ListBox::selectRow (int row, bool notify)
{
    if (! model) return;
    const int clamped = (row >= 0 && row < model->getNumRows()) ? row : -1;
    if (selectedRow == clamped) return;
    selectedRow = clamped;
    repaint();
    if (notify) model->selectedRowsChanged (selectedRow);
}

void ListBox::paint (Canvas& g)
{
    const UiPalette pal;
    g.setColour (pal.surface);
    g.fillRect (getLocalBounds().toFloat());
    if (! model) return;

    const int rows = model->getNumRows();
    const int first = max (0, scrollY / rowHeight);
    const int last  = min (rows, (scrollY + getHeight()) / rowHeight + 2);
    for (int r = first; r < last; ++r)
    {
        g.saveState();
        g.addTransform (AffineTransform::translation (0.0f, static_cast<float> (r * rowHeight - scrollY)));
        g.reduceClipRegion ({ 0, 0, getWidth(), rowHeight });
        model->paintListBoxItem (r, g, getWidth(), rowHeight, r == selectedRow);
        g.restoreState();
    }
}

void ListBox::mouseDown (const MouseEvent& e)
{
    if (! model) return;
    const int r = (static_cast<int> (e.position.y) + scrollY) / rowHeight;
    if (r >= 0 && r < model->getNumRows())
    {
        selectRow (r, true);
        model->listBoxItemClicked (r, e);
    }
}

void ListBox::mouseWheelMove (const MouseWheelEvent& e)
{
    if (! model) return;
    const int maxScroll = max (0, model->getNumRows() * rowHeight - getHeight());
    scrollY = clamp (0, maxScroll, scrollY - roundToInt (e.deltaY * 24.0f));
    repaint();
}

//==============================================================================
TabbedComponent::TabbedComponent (const FontFace* fontFace) : font (fontFace) {}

void TabbedComponent::addTab (std::string tabName, Component* content)
{
    tabs.push_back ({ std::move (tabName), content });
    if (content)
    {
        addChildComponent (content);
        content->setVisible (false);
    }
    if (currentIdx < 0)
        setCurrentTabIndex (0);
    else
        resized();
}

void TabbedComponent::setCurrentTabIndex (int idx)
{
    if (idx < 0 || idx >= static_cast<int> (tabs.size())) return;
    currentIdx = idx;
    for (int i = 0; i < static_cast<int> (tabs.size()); ++i)
        if (tabs[static_cast<size_t> (i)].content)
            tabs[static_cast<size_t> (i)].content->setVisible (i == currentIdx);
    resized();
    repaint();
    if (onTabChanged) onTabChanged (currentIdx);
}

void TabbedComponent::paint (Canvas& g)
{
    const UiPalette pal;
    g.setColour (pal.base);
    g.fillRect ({ 0.0f, 0.0f, static_cast<float> (getWidth()), static_cast<float> (tabBarHeight) });

    if (tabs.empty()) return;
    const float tabW = static_cast<float> (getWidth()) / static_cast<float> (tabs.size());
    for (int i = 0; i < static_cast<int> (tabs.size()); ++i)
    {
        const float x = static_cast<float> (i) * tabW;
        const bool active = (i == currentIdx);
        g.setColour (active ? pal.surface : pal.base);
        g.fillRect ({ x, 0.0f, tabW, static_cast<float> (tabBarHeight) });
        if (active)
        {
            g.setColour (pal.brandOrange);
            g.fillRect ({ x, static_cast<float> (tabBarHeight - 2), tabW, 2.0f });
        }
        if (font && font->isValid())
        {
            const float tw = font->measureTextWidth (tabs[static_cast<size_t> (i)].name, 13.0f);
            g.setColour (active ? pal.text : pal.dimText);
            g.drawText (*font, 13.0f, tabs[static_cast<size_t> (i)].name, x + max (4.0f, (tabW - tw) * 0.5f), 18.0f);
        }
    }
}

void TabbedComponent::resized()
{
    const Rect<int> body { 0, tabBarHeight, getWidth(), max (0, getHeight() - tabBarHeight) };
    for (auto& t : tabs)
        if (t.content) t.content->setBounds (body);
}

void TabbedComponent::mouseDown (const MouseEvent& e)
{
    if (tabs.empty() || e.position.y > static_cast<float> (tabBarHeight)) return;
    const float tabW = static_cast<float> (max (1, getWidth())) / static_cast<float> (tabs.size());
    const int idx = clamp (0, static_cast<int> (tabs.size()) - 1, static_cast<int> (e.position.x / tabW));
    setCurrentTabIndex (idx);
}

//==============================================================================
void PopupMenu::addItem (int itemId, std::string text, bool enabled, bool ticked)
{
    items.push_back ({ itemId, std::move (text), enabled, ticked, false, {} });
}

void PopupMenu::addItem (std::string text, std::function<void()> callback, bool enabled, bool ticked)
{
    const int nextId = static_cast<int> (items.size()) + 1;
    items.push_back ({ nextId, std::move (text), enabled, ticked, false, std::move (callback) });
}

void PopupMenu::addSeparator()
{
    items.push_back ({ 0, {}, false, false, true, {} });
}

bool PopupMenu::triggerItem (int itemId) const
{
    for (const auto& it : items)
    {
        if (! it.isSeparator && it.enabled && it.itemId == itemId)
        {
            if (it.action) it.action();
            return true;
        }
    }
    return false;
}

//==============================================================================
GroupComponent::GroupComponent (std::string titleText, const FontFace* fontFace)
    : text (std::move (titleText)), font (fontFace) {}

void GroupComponent::paint (Canvas& g)
{
    const UiPalette pal;
    const auto r = getLocalBounds().toFloat().reduced (2.0f, 8.0f);
    g.setColour (pal.line);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    if (font && font->isValid() && ! text.empty())
    {
        g.setColour (pal.dimText);
        g.drawText (*font, 12.0f, text, 10.0f, 11.0f);
    }
}

//==============================================================================
void CommandManager::registerCommand (CommandInfo info)
{
    commands[info.commandId] = std::move (info);
}

bool CommandManager::invoke (int commandId) const
{
    if (auto it = commands.find (commandId); it != commands.end() && it->second.handler)
    {
        it->second.handler();
        return true;
    }
    return false;
}

bool CommandManager::handleKeyPress (const KeyEvent& e) const
{
    for (const auto& [id, cmd] : commands)
    {
        if (cmd.defaultKeyCode != 0 && cmd.defaultKeyCode == e.keyCode && cmd.defaultMods == e.mods.bits)
        {
            if (cmd.handler) cmd.handler();
            return true;
        }
    }
    return false;
}
}
