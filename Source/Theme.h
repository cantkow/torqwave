#pragma once

#include <torq/TorqHeader.h>

/** Torqwave's look: every colour, size and corner of the interface in one place, and the
    look-and-feel that draws the standard controls with them. The colours come from the theme in
    use (Dark, Darker, Slate, Charcoal, Midnight, Light, Paper, Fog or High Contrast) and its accent;
    switching either repaints the app.
    Colours that carry meaning in the audio itself (the spectrogram's scale, track, marker and
    automation colours) are the same in every theme. */
namespace Theme
{
    /** Every colour a theme sets. */
    struct Palette
    {
        torq::String name;
        bool light = false;

        // Surfaces, darkest (in a dark theme) first.
        torq::Colour inset;        // wells: meters, text fields, the bars between panels
        torq::Colour base;         // the window and the panels
        torq::Colour surface;      // lists, headers, the rack
        torq::Colour raised;       // buttons, tabs, rows
        torq::Colour hover;        // a raised thing under the mouse
        torq::Colour line;         // borders and grid lines
        torq::Colour lineStrong;   // borders that need to show: button edges

        // Text, strongest first.
        torq::Colour textStrong;   // the thing in front: the active file, a selected row
        torq::Colour text;
        torq::Colour dimText;      // secondary: details, units, hints
        torq::Colour faintText;    // what is disabled or can be redone

        // The accent and the colours made from it.
        torq::Colour accent;
        torq::Colour accentLight;  // accent text on wells: the clock, a hovered value
        torq::Colour accentDeep;   // a filled area marked with the accent: the active row, a button that is on
        torq::Colour selection;    // behind selected rows

        // States.
        torq::Colour good, warn, danger;
        torq::Colour cursor;       // the edit cursor

        // Meters: green to the warning zone, amber in it, orange above, red when clipped.
        torq::Colour meterLow, meterMid, meterHigh, clipOff;

        // Where the audio is drawn.
        torq::Colour canvas;       // behind waveforms and tracks
        torq::Colour lane, laneAlternate;
        torq::Colour waveform;
        torq::Colour overlay;      // white in a dark theme, black in a light one: thin grid lines and tints over the audio
    };

    // The colours in use: the current theme's. Read them when painting.
    inline torq::Colour inset, base, surface, raised, hover, line, lineStrong;
    inline torq::Colour textStrong, text, dimText, faintText;
    inline torq::Colour accent, accentLight, accentDeep, selection;
    inline torq::Colour good, warn, danger, cursor;
    inline torq::Colour meterLow, meterMid, meterHigh, clipOff;
    inline torq::Colour canvas, lane, laneAlternate, waveform, overlay;

    // Sizes.
    constexpr float radius = 4.0f;                   // corners of buttons, fields, rows
    constexpr float smallText = 11.0f, bodyText = 13.0f, labelText = 14.0f, headingText = 16.0f;
    constexpr int gap = 8;                           // between controls, and around a panel's contents

    /** The themes, in menu order ("Dark" first, the default), and the accents. */
    torq::StringArray themeNames();
    torq::StringArray accentNames();

    /** The waveform colours: "Theme" (the theme's own) first, then the others. */
    torq::StringArray waveformNames();

    /** A theme with an accent ("Blue" if the name isn't known; "Dark" for an unknown theme) and a
        waveform colour (the theme's own for "Theme" or a name that isn't known). */
    Palette make (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName = "Theme");

    /** Puts a palette into use: the colours above, the look-and-feel, the colours given to controls
        with follow(), and a repaint of every window. */
    void apply (const Palette&);

    /** The palette in use. */
    const Palette& current();

    /** Official Torqwave brand orange (Art/ridges.py HOT = #ff5c1f on dark themes, #d9480f on light).
        Used for the "WAVE" half of the TORQWAVE wordmark and brand header bars across all built-in plugins. */
    inline torq::Colour brandOrange() noexcept
    {
        return current().light ? torq::Colour (0xffd9480f) : torq::Colour (0xffff5c1f);
    }

    /** Gives a control one of the theme's colours, kept up to date when the theme changes. */
    void follow (torq::Component&, int colourId, const torq::Colour& themeColour);

    /** Marks a button as the dialog's primary action (illuminated accent fill, high-contrast white text). */
    void markPrimary (torq::Button&);

    /** Marks a button as a quiet console utility (minimal/no outline until hovered, pressed, or toggled on). */
    void markGhost (torq::Button&);

    /** Marks a toggle button to draw as a hardware LED pill (matching SoundControls::LedToggle). */
    void markPill (torq::ToggleButton&);

    /** The WCAG contrast ratio of two opaque colours, from 1 (the same) to 21 (black on white). */
    double contrast (torq::Colour, torq::Colour);

    /** Draws the standard controls in the theme: hardware-console sliders, rounded value wells,
        LED toggles, flat raised buttons with accent primary actions, quiet scroll bars, and menus,
        tooltips and dialogs on the panels' colours. */
    class LookAndFeel final : public torq::LookAndFeel_V4
    {
    public:
        LookAndFeel();
        ~LookAndFeel() override;

        /** Sets the controls' colours from the theme in use (apply() does this for each). */
        void refresh();

        void drawButtonBackground (torq::Graphics&, torq::Button&, const torq::Colour& backgroundColour,
                                   bool highlighted, bool down) override;
        torq::Font getTextButtonFont (torq::TextButton&, int buttonHeight) override;
        void drawToggleButton (torq::Graphics&, torq::ToggleButton&, bool highlighted, bool down) override;
        void drawLinearSlider (torq::Graphics&, int x, int y, int width, int height,
                               float sliderPos, float minSliderPos, float maxSliderPos,
                               int style, torq::Slider&) override;
        void drawRotarySlider (torq::Graphics&, int x, int y, int width, int height,
                               float sliderPosProportional, float rotaryStartAngle,
                               float rotaryEndAngle, torq::Slider&) override;
        void drawSliderTextBox (torq::Graphics&, torq::Rectangle<int>, torq::Slider&) override;
        void drawComboBox (torq::Graphics&, int width, int height, bool down, int buttonX, int buttonY,
                           int buttonW, int buttonH, torq::ComboBox&) override;
        torq::Font getComboBoxFont (torq::ComboBox&) override;
        void drawScrollbar (torq::Graphics&, torq::ScrollBar&, int x, int y, int width, int height, bool vertical,
                            int thumbStart, int thumbSize, bool mouseOver, bool down) override;
        void drawPopupMenuBackground (torq::Graphics&, int width, int height) override;
        void drawTooltip (torq::Graphics&, const torq::String& text, int width, int height) override;
        torq::Rectangle<int> getTooltipBounds (const torq::String& text, torq::Point<int> screenPos, torq::Rectangle<int> parentArea) override;
        void fillTextEditorBackground (torq::Graphics&, int width, int height, torq::TextEditor&) override;
        void drawTextEditorOutline (torq::Graphics&, int width, int height, torq::TextEditor&) override;
    };
}
