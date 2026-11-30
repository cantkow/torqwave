#include "Theme.h"

namespace Theme
{
namespace
{
    torq::Colour c (torq::uint32 argb)    { return torq::Colour (argb); }

    Palette dark()
    {
        Palette p;
        p.name = "Dark";
        p.inset = c (0xff0c0e11); p.base = c (0xff111317); p.surface = c (0xff16191d); p.raised = c (0xff1d2126);
        p.hover = c (0xff262b32); p.line = c (0xff2a2f36); p.lineStrong = c (0xff434a54);
        p.textStrong = c (0xffffffff); p.text = c (0xffd8dde3); p.dimText = c (0xff8b939e); p.faintText = c (0xff6b737d);
        p.good = c (0xff4cc38a); p.warn = c (0xffe3c74f); p.danger = c (0xffe5484d); p.cursor = c (0xffffd34d);
        p.meterLow = c (0xff2e9e5b); p.meterMid = c (0xffe3c74f); p.meterHigh = c (0xffe07a40); p.clipOff = c (0xff3a2020);
        p.canvas = c (0xff15181d); p.lane = c (0xff191c22); p.laneAlternate = c (0xff1c2027);
        p.waveform = c (0xff4fc3a1); p.overlay = c (0xffffffff);
        return p;
    }

    Palette darker()
    {
        auto p = dark();
        p.name = "Darker";
        p.inset = c (0xff000000); p.base = c (0xff08090b); p.surface = c (0xff0d0f11); p.raised = c (0xff15171a);
        p.hover = c (0xff1e2124); p.line = c (0xff23272c); p.lineStrong = c (0xff3b4149);
        p.clipOff = c (0xff2e1818);
        p.canvas = c (0xff0a0b0d); p.lane = c (0xff0e1013); p.laneAlternate = c (0xff121418);
        p.waveform = c (0xff45b896);
        return p;
    }

    Palette light()
    {
        Palette p;
        p.name = "Light";
        p.light = true;
        p.inset = c (0xffffffff); p.base = c (0xffeceef1); p.surface = c (0xfff6f7f9); p.raised = c (0xffe2e5e9);
        p.hover = c (0xffd6dade); p.line = c (0xffc9ced4); p.lineStrong = c (0xff9aa2ab);
        p.textStrong = c (0xff0b0d10); p.text = c (0xff1f2328); p.dimText = c (0xff525b65); p.faintText = c (0xff7d868f);
        p.good = c (0xff1a7f4b); p.warn = c (0xff9a6700); p.danger = c (0xffc9262b); p.cursor = c (0xffb35a00);
        p.meterLow = c (0xff2e9e5b); p.meterMid = c (0xffd4a72c); p.meterHigh = c (0xffe07a40); p.clipOff = c (0xfff2d4d4);
        p.canvas = c (0xfff9fafb); p.lane = c (0xfff3f4f6); p.laneAlternate = c (0xffeceff2);
        p.waveform = c (0xff1b8a6b); p.overlay = c (0xff000000);
        return p;
    }

    /** A cool blue-grey dark theme: the window a slate, the audio on a shade darker. */
    Palette slate()
    {
        auto p = dark();
        p.name = "Slate";
        p.inset = c (0xff1b1f26); p.base = c (0xff262b33); p.surface = c (0xff2c323b); p.raised = c (0xff353c46);
        p.hover = c (0xff414955); p.line = c (0xff48515c); p.lineStrong = c (0xff6a7482);
        p.textStrong = c (0xffffffff); p.text = c (0xffe4e9ef); p.dimText = c (0xffa3adb9); p.faintText = c (0xff7f8a97);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff4a2a2e);
        p.canvas = c (0xff222730); p.lane = c (0xff262b34); p.laneAlternate = c (0xff2a3039);
        p.waveform = c (0xff7fb9e8);
        return p;
    }

    /** A neutral charcoal dark theme, warm greys with no tint, the waveform a soft green. */
    Palette charcoal()
    {
        auto p = dark();
        p.name = "Charcoal";
        p.inset = c (0xff171717); p.base = c (0xff232323); p.surface = c (0xff2a2a2a); p.raised = c (0xff343434);
        p.hover = c (0xff404040); p.line = c (0xff454545); p.lineStrong = c (0xff666666);
        p.textStrong = c (0xffffffff); p.text = c (0xffe6e4e0); p.dimText = c (0xffa9a59e); p.faintText = c (0xff827e77);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff472626);
        p.canvas = c (0xff1e1e1e); p.lane = c (0xff222222); p.laneAlternate = c (0xff262626);
        p.waveform = c (0xff8fcf6a);
        return p;
    }

    /** A mid-grey studio theme, lighter than Charcoal: grey panels and buttons over darker lanes,
        the waveform silver, as many recording programs look. Goes well with the Violet accent. */
    Palette studio()
    {
        auto p = dark();
        p.name = "Studio";
        p.inset = c (0xff1c1c1c); p.base = c (0xff2d2d2d); p.surface = c (0xff353535); p.raised = c (0xff424242);
        p.hover = c (0xff4a4a4a); p.line = c (0xff4c4c4c); p.lineStrong = c (0xff757575);
        p.textStrong = c (0xffffffff); p.text = c (0xfff2f2f2); p.dimText = c (0xffb4b4b4); p.faintText = c (0xff8c8c8c);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff4a2a2a);
        p.canvas = c (0xff262626); p.lane = c (0xff2b2b2b); p.laneAlternate = c (0xff303030);
        p.waveform = c (0xffc9c9c9);
        return p;
    }

    /** A deep navy dark theme, the waveform sky blue. */
    Palette midnight()
    {
        auto p = dark();
        p.name = "Midnight";
        p.inset = c (0xff080c16); p.base = c (0xff0f1626); p.surface = c (0xff141c2e); p.raised = c (0xff1b2538);
        p.hover = c (0xff243049); p.line = c (0xff2a3650); p.lineStrong = c (0xff465677);
        p.textStrong = c (0xffffffff); p.text = c (0xffdbe3f0); p.dimText = c (0xff93a1b8); p.faintText = c (0xff6f7d94);
        p.danger = c (0xffef5b5f); p.clipOff = c (0xff3a2030);
        p.canvas = c (0xff0c1220); p.lane = c (0xff101828); p.laneAlternate = c (0xff141d30);
        p.waveform = c (0xff5fb3ff);
        return p;
    }

    /** A warm off-white light theme, like paper, the waveform a deep green. */
    Palette paper()
    {
        auto p = light();
        p.name = "Paper";
        p.inset = c (0xfffffdf8); p.base = c (0xffefeae0); p.surface = c (0xfff8f5ee); p.raised = c (0xffe5dfd2);
        p.hover = c (0xffd9d2c2); p.line = c (0xffcdc5b4); p.lineStrong = c (0xff9c9381);
        p.textStrong = c (0xff1f1b17); p.text = c (0xff2e2822); p.dimText = c (0xff5c5347); p.faintText = c (0xff7f7668);
        p.clipOff = c (0xffefd3cc);
        p.canvas = c (0xfffbf9f4); p.lane = c (0xfff5f2eb); p.laneAlternate = c (0xffefebe2);
        p.waveform = c (0xff2a7a4f);
        return p;
    }

    /** A cool light grey-blue theme, like fog, the waveform a deep blue. */
    Palette fog()
    {
        auto p = light();
        p.name = "Fog";
        p.inset = c (0xffffffff); p.base = c (0xffe3e7ed); p.surface = c (0xffeff2f6); p.raised = c (0xffd7dde5);
        p.hover = c (0xffc9d1db); p.line = c (0xffb9c2cd); p.lineStrong = c (0xff8792a0);
        p.textStrong = c (0xff121820); p.text = c (0xff1e2630); p.dimText = c (0xff4f5a68); p.faintText = c (0xff75808e);
        p.clipOff = c (0xffefd0d4);
        p.canvas = c (0xfff4f6f9); p.lane = c (0xffeef1f5); p.laneAlternate = c (0xffe7ebf0);
        p.waveform = c (0xff1f66b8);
        return p;
    }

    Palette highContrast()
    {
        Palette p;
        p.name = "High Contrast";
        p.inset = c (0xff000000); p.base = c (0xff000000); p.surface = c (0xff0a0a0a); p.raised = c (0xff1a1a1a);
        p.hover = c (0xff2e2e2e); p.line = c (0xff707070); p.lineStrong = c (0xffc0c0c0);
        p.textStrong = c (0xffffffff); p.text = c (0xffffffff); p.dimText = c (0xffd0d0d0); p.faintText = c (0xff9a9a9a);
        p.good = c (0xff5ee08f); p.warn = c (0xffffd84d); p.danger = c (0xffff5c5c); p.cursor = c (0xffffe14d);
        p.meterLow = c (0xff38c46e); p.meterMid = c (0xffffd84d); p.meterHigh = c (0xffff8f4d); p.clipOff = c (0xff401818);
        p.canvas = c (0xff000000); p.lane = c (0xff0a0a0a); p.laneAlternate = c (0xff141414);
        p.waveform = c (0xff5ef0c4); p.overlay = c (0xffffffff);
        return p;
    }

    // Each accent in three tones: for dark themes, light ones and high contrast.
    struct AccentTones { const char* name; torq::uint32 dark, light, high; };
    constexpr AccentTones accents[] { { "Blue",   0xff4a9fe0, 0xff0969da, 0xff5cb8ff },
                                      { "Teal",   0xff2fb8a6, 0xff0b7a6e, 0xff3fe0c8 },
                                      { "Orange", 0xffe8893a, 0xffb4540a, 0xffffa24d },
                                      { "Violet", 0xffa47ae8, 0xff7a46c9, 0xffc39bff } };

    // The waveform colours to choose from, in two tones: for dark themes (High Contrast too) and light ones.
    struct WaveformTones { const char* name; torq::uint32 dark, light; };
    constexpr WaveformTones waveforms[] { { "Green", 0xff6cc04a, 0xff3d7a1f },
                                          { "Blue",  0xff5aa8f0, 0xff1f66b8 },
                                          { "Amber", 0xffe8b33a, 0xff8a5a00 },
                                          { "Rose",  0xffec6f9a, 0xffb0285a },
                                          { "Grey",  0xffb8bec6, 0xff5b636c } };

    Palette inUse;

    void setColours (const Palette& p)
    {
        inUse = p;
        inset = p.inset; base = p.base; surface = p.surface; raised = p.raised; hover = p.hover; line = p.line; lineStrong = p.lineStrong;
        textStrong = p.textStrong; text = p.text; dimText = p.dimText; faintText = p.faintText;
        accent = p.accent; accentLight = p.accentLight; accentDeep = p.accentDeep; selection = p.selection;
        good = p.good; warn = p.warn; danger = p.danger; cursor = p.cursor;
        meterLow = p.meterLow; meterMid = p.meterMid; meterHigh = p.meterHigh; clipOff = p.clipOff;
        canvas = p.canvas; lane = p.lane; laneAlternate = p.laneAlternate; waveform = p.waveform; overlay = p.overlay;
    }

    // Dark with blue until a theme is applied, so every colour has a value from the start.
    const bool started = [] { setColours (make ("Dark", "Blue")); return true; }();

    struct Follower
    {
        torq::Component::SafePointer<torq::Component> component;
        int colourId;
        const torq::Colour* colour;
    };

    std::vector<Follower>& followers()          { static std::vector<Follower> list; return list; }
    std::vector<LookAndFeel*>& looks()          { static std::vector<LookAndFeel*> list; return list; }
}

torq::StringArray themeNames()
{
    return { "Dark", "Darker", "Slate", "Charcoal", "Studio", "Midnight", "Light", "Paper", "Fog", "High Contrast" };
}

torq::StringArray waveformNames()
{
    torq::StringArray names { "Theme" };

    for (auto& w : waveforms)
        names.add (w.name);

    return names;
}

torq::StringArray accentNames()
{
    torq::StringArray names;

    for (auto& a : accents)
        names.add (a.name);

    return names;
}

Palette make (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName)
{
    auto p = theme == "Darker" ? darker() : theme == "Slate" ? slate() : theme == "Charcoal" ? charcoal() : theme == "Midnight" ? midnight()
           : theme == "Studio" ? studio() : theme == "Light" ? light() : theme == "Paper" ? paper() : theme == "Fog" ? fog() : theme == "High Contrast" ? highContrast() : dark();
    const auto* tones = &accents[0];

    for (auto& a : accents)
        if (accentName == a.name)
            tones = &a;

    const auto high = p.name == "High Contrast";
    p.accent = torq::Colour (p.light ? tones->light : high ? tones->high : tones->dark);
    p.accentLight = p.light ? p.accent.interpolatedWith (torq::Colours::black, 0.15f) : p.accent.interpolatedWith (torq::Colours::white, 0.4f);
    p.accentDeep = p.surface.interpolatedWith (p.accent, p.light ? 0.22f : 0.3f);
    p.selection = p.accent.withAlpha (p.light ? 0.22f : 0.35f);

    for (auto& w : waveforms)
        if (waveformName == w.name)
            p.waveform = torq::Colour (p.light ? w.light : w.dark);

    return p;
}

const Palette& current()
{
    return inUse;
}

void apply (const Palette& p)
{
    setColours (p);

    for (auto* look : looks())
        look->refresh();

    auto& list = followers();
    list.erase (std::remove_if (list.begin(), list.end(), [] (const Follower& f) { return f.component == nullptr; }), list.end());

    for (auto& f : list)
        f.component->setColour (f.colourId, *f.colour);

    auto& desktop = torq::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
    {
        auto* window = desktop.getComponent (i);

        if (auto* resizable = dynamic_cast<torq::ResizableWindow*> (window))
            resizable->setBackgroundColour (base);

        window->sendLookAndFeelChange();   // views drop images drawn in the old colours
        window->repaint();
    }
}

void follow (torq::Component& component, int colourId, const torq::Colour& themeColour)
{
    component.setColour (colourId, themeColour);
    followers().push_back ({ &component, colourId, &themeColour });
}

double contrast (torq::Colour a, torq::Colour b)
{
    const auto luminance = [] (torq::Colour c)
    {
        const auto channel = [] (torq::uint8 v)
        {
            const auto s = v / 255.0;
            return s <= 0.04045 ? s / 12.92 : std::pow ((s + 0.055) / 1.055, 2.4);
        };

        return 0.2126 * channel (c.getRed()) + 0.7152 * channel (c.getGreen()) + 0.0722 * channel (c.getBlue());
    };

    const auto la = luminance (a), lb = luminance (b);
    return (torq::jmax (la, lb) + 0.05) / (torq::jmin (la, lb) + 0.05);
}

LookAndFeel::LookAndFeel()
{
    looks().push_back (this);
    refresh();
}

LookAndFeel::~LookAndFeel()
{
    auto& list = looks();
    list.erase (std::remove (list.begin(), list.end(), this), list.end());
}

void LookAndFeel::refresh()
{
    setColourScheme ({ base,            // window background
                       raised,          // widget background
                       surface,         // menu background
                       line,            // outline
                       text,            // default text
                       accent,          // default fill
                       textStrong,      // highlighted text
                       selection,       // highlighted fill
                       text });         // menu text

    setColour (torq::ResizableWindow::backgroundColourId, base);
    setColour (torq::DocumentWindow::backgroundColourId, base);
    setColour (torq::TextButton::buttonColourId, raised);
    setColour (torq::TextButton::buttonOnColourId, accentDeep);
    setColour (torq::TextButton::textColourOffId, text);
    setColour (torq::TextButton::textColourOnId, textStrong);
    setColour (torq::ComboBox::backgroundColourId, raised);
    setColour (torq::ComboBox::outlineColourId, lineStrong);
    setColour (torq::ComboBox::arrowColourId, dimText);
    setColour (torq::ComboBox::textColourId, text);
    setColour (torq::TextEditor::backgroundColourId, inset);
    setColour (torq::TextEditor::outlineColourId, line);
    setColour (torq::TextEditor::focusedOutlineColourId, accent);
    setColour (torq::TextEditor::textColourId, text);
    setColour (torq::TextEditor::highlightColourId, selection);
    setColour (torq::CaretComponent::caretColourId, accent);
    setColour (torq::Label::textColourId, text);
    setColour (torq::ListBox::backgroundColourId, surface);
    setColour (torq::ListBox::textColourId, text);
    setColour (torq::ListBox::outlineColourId, line);
    setColour (torq::ScrollBar::thumbColourId, lineStrong);
    setColour (torq::ScrollBar::trackColourId, torq::Colours::transparentBlack);
    setColour (torq::Slider::thumbColourId, text);
    setColour (torq::Slider::trackColourId, accent);
    setColour (torq::Slider::backgroundColourId, inset);
    setColour (torq::Slider::rotarySliderFillColourId, accent);
    setColour (torq::Slider::rotarySliderOutlineColourId, line);
    setColour (torq::Slider::textBoxBackgroundColourId, inset);
    setColour (torq::Slider::textBoxOutlineColourId, line);
    setColour (torq::Slider::textBoxTextColourId, text);
    setColour (torq::ToggleButton::textColourId, text);
    setColour (torq::ToggleButton::tickColourId, accent);
    setColour (torq::ToggleButton::tickDisabledColourId, faintText);
    setColour (torq::PopupMenu::backgroundColourId, surface);
    setColour (torq::PopupMenu::textColourId, text);
    setColour (torq::PopupMenu::headerTextColourId, dimText);
    setColour (torq::PopupMenu::highlightedBackgroundColourId, accentDeep);
    setColour (torq::PopupMenu::highlightedTextColourId, textStrong);
    setColour (torq::TooltipWindow::backgroundColourId, raised);
    setColour (torq::TooltipWindow::textColourId, text);
    setColour (torq::TooltipWindow::outlineColourId, lineStrong);
    setColour (torq::AlertWindow::backgroundColourId, surface);
    setColour (torq::AlertWindow::textColourId, text);
    setColour (torq::AlertWindow::outlineColourId, line);
    setColour (torq::TableHeaderComponent::backgroundColourId, raised);
    setColour (torq::TableHeaderComponent::textColourId, dimText);
    setColour (torq::TableHeaderComponent::outlineColourId, line);
    setColour (torq::TableHeaderComponent::highlightColourId, hover);
    setColour (torq::GroupComponent::outlineColourId, line);
    setColour (torq::GroupComponent::textColourId, dimText);
    setColour (torq::TabbedButtonBar::tabOutlineColourId, line);
    setColour (torq::TabbedComponent::backgroundColourId, base);
    setColour (torq::TabbedComponent::outlineColourId, line);
    setColour (torq::HyperlinkButton::textColourId, accent);
    setColour (torq::ProgressBar::backgroundColourId, inset);
    setColour (torq::ProgressBar::foregroundColourId, accent);
}

void LookAndFeel::drawButtonBackground (torq::Graphics& g, torq::Button& button, const torq::Colour& backgroundColour,
                                        bool highlighted, bool down)
{
    const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
    const auto on = button.getToggleState();
    auto fill = backgroundColour;

    if (down)
        fill = fill.brighter (0.18f);
    else if (highlighted)
        fill = on ? fill.brighter (0.1f) : hover;

    if (! button.isEnabled())
        fill = fill.withMultipliedAlpha (0.5f);

    g.setColour (fill);
    g.fillRoundedRectangle (r, radius);

    // A button that is on has the accent's edge; others a quiet one, a little brighter under the mouse.
    const auto usesThemeOn = backgroundColour == findColour (torq::TextButton::buttonOnColourId);
    g.setColour (on ? (usesThemeOn ? accent : backgroundColour.brighter (0.3f)) : highlighted ? lineStrong.brighter (0.15f) : lineStrong);
    g.drawRoundedRectangle (r, radius, 1.0f);
}

torq::Font LookAndFeel::getTextButtonFont (torq::TextButton&, int buttonHeight)
{
    return torq::FontOptions (torq::jmin (labelText, (float) buttonHeight * 0.55f));
}

void LookAndFeel::drawComboBox (torq::Graphics& g, int width, int height, bool, int, int, int, int, torq::ComboBox& box)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat().reduced (0.5f);
    g.setColour (box.isMouseOver (true) ? hover : box.findColour (torq::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, radius);
    g.setColour (box.hasKeyboardFocus (true) ? accent : box.findColour (torq::ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, radius, 1.0f);

    // A small chevron.
    const auto arrow = torq::Rectangle<float> ((float) width - 22.0f, 0.0f, 12.0f, (float) height).withSizeKeepingCentre (9.0f, 5.0f);
    torq::Path chevron;
    chevron.startNewSubPath (arrow.getX(), arrow.getY());
    chevron.lineTo (arrow.getCentreX(), arrow.getBottom());
    chevron.lineTo (arrow.getRight(), arrow.getY());
    g.setColour (box.findColour (torq::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (chevron, torq::PathStrokeType (1.6f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
}

torq::Font LookAndFeel::getComboBoxFont (torq::ComboBox& box)
{
    return torq::FontOptions (torq::jmin (labelText, (float) box.getHeight() * 0.55f));
}

void LookAndFeel::drawScrollbar (torq::Graphics& g, torq::ScrollBar& bar, int x, int y, int width, int height, bool vertical,
                                 int thumbStart, int thumbSize, bool mouseOver, bool down)
{
    const auto track = bar.findColour (torq::ScrollBar::trackColourId);
    g.setColour (track.isTransparent() ? overlay.withAlpha (0.04f) : track);
    g.fillRect (x, y, width, height);

    if (thumbSize <= 0)
        return;

    auto thumb = vertical ? torq::Rectangle<int> (x, thumbStart, width, thumbSize) : torq::Rectangle<int> (thumbStart, y, thumbSize, height);
    const auto across = (float) (vertical ? width : height);
    const auto thick = mouseOver || down ? across * 0.78f : across * 0.62f;
    const auto shaped = vertical ? thumb.toFloat().withSizeKeepingCentre (thick, torq::jmax (12.0f, (float) thumb.getHeight() - 2.0f))
                                 : thumb.toFloat().withSizeKeepingCentre (torq::jmax (12.0f, (float) thumb.getWidth() - 2.0f), thick);
    const auto colour = bar.findColour (torq::ScrollBar::thumbColourId);
    g.setColour (down ? colour.brighter (0.55f) : mouseOver ? colour.brighter (0.38f) : colour.brighter (0.22f));
    g.fillRoundedRectangle (shaped, thick * 0.5f);
}

void LookAndFeel::drawPopupMenuBackground (torq::Graphics& g, int width, int height)
{
    g.fillAll (findColour (torq::PopupMenu::backgroundColourId));
    g.setColour (line);
    g.drawRect (0, 0, width, height);
}

void LookAndFeel::drawTooltip (torq::Graphics& g, const torq::String& tip, int width, int height)
{
    const auto r = torq::Rectangle<int> (width, height).toFloat();
    g.setColour (findColour (torq::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (r, radius);
    g.setColour (findColour (torq::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
    g.setColour (findColour (torq::TooltipWindow::textColourId));
    g.setFont (torq::FontOptions (bodyText));
    g.drawFittedText (tip, torq::Rectangle<int> (width, height).reduced (gap, 4), torq::Justification::centredLeft, 6);
}

torq::Rectangle<int> LookAndFeel::getTooltipBounds (const torq::String& tip, torq::Point<int> screenPos, torq::Rectangle<int> parentArea)
{
    torq::AttributedString s;
    s.append (tip, torq::FontOptions (bodyText), text);
    torq::TextLayout layout;
    layout.createLayoutWithBalancedLineLengths (s, 360.0f);
    const auto w = (int) std::ceil (layout.getWidth()) + gap * 2 + 2;
    const auto h = (int) std::ceil (layout.getHeight()) + 10;

    return torq::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void LookAndFeel::fillTextEditorBackground (torq::Graphics& g, int width, int height, torq::TextEditor& editor)
{
    g.setColour (editor.findColour (torq::TextEditor::backgroundColourId));
    g.fillRoundedRectangle (torq::Rectangle<int> (width, height).toFloat(), radius);
}

void LookAndFeel::drawTextEditorOutline (torq::Graphics& g, int width, int height, torq::TextEditor& editor)
{
    if (! editor.isEnabled())
        return;

    const auto focused = editor.hasKeyboardFocus (true) && ! editor.isReadOnly();
    g.setColour (editor.findColour (focused ? torq::TextEditor::focusedOutlineColourId : torq::TextEditor::outlineColourId));
    g.drawRoundedRectangle (torq::Rectangle<int> (width, height).toFloat().reduced (0.5f), radius, focused ? 1.5f : 1.0f);
}
}
