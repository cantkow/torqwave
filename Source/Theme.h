#pragma once

#include <torq/TorqHeader.h>
#include <array>
#include <optional>
#include <vector>

/** Torqwave's look: every colour, size and corner of the interface in one place, and the
    look-and-feel that draws the standard controls with them. Colours come from a curated studio
    palette, one of the 10 base themes (Dark, Darker, Slate, Charcoal, Studio, Midnight, Light,
    Paper, Fog or High Contrast) paired with one of 9 WCAG-verified accents, or a custom user
    palette with per-token overrides; switching repaints the entire app live.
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

    /** Every individual colour token in Palette, in UI group order. */
    enum class Token : int
    {
        inset = 0, base, surface, raised, hover, line, lineStrong,
        textStrong, text, dimText, faintText,
        accent, accentLight, accentDeep, selection,
        good, warn, danger, cursor,
        meterLow, meterMid, meterHigh, clipOff,
        canvas, lane, laneAlternate, waveform, overlay,
        count
    };

    static constexpr int tokenCount = static_cast<int> (Token::count);

    const char* tokenKey (Token) noexcept;
    const char* tokenLabel (Token) noexcept;
    const char* tokenGroup (Token) noexcept;
    std::optional<Token> tokenFromKey (const torq::String& key) noexcept;
    torq::Colour getToken (const Palette&, Token) noexcept;
    void setToken (Palette&, Token, torq::Colour) noexcept;

    /** Curated one-click studio palette preset (base theme + accent + waveform). */
    struct Preset
    {
        torq::String id;
        torq::String name;
        torq::String tag;
        torq::String vibe;
        torq::String baseTheme;
        torq::String accent;
        torq::String waveform;
    };

    /** Full customizable palette specification (Option C): base theme + accent + waveform +
        optional per-token colour overrides and wordmark accent mode. */
    struct CustomSpec
    {
        torq::String name { "Torqwave Orange" };
        torq::String presetId { "torqwave-orange" };
        torq::String baseTheme { "Dark" };
        torq::String accentName { "Orange" };
        torq::String waveformName { "Theme" };
        bool wordmarkFollowsAccent = true;
        std::array<std::optional<torq::Colour>, static_cast<size_t> (Token::count)> overrides {};

        static CustomSpec fromPreset (const Preset&);

        [[nodiscard]] bool hasOverrides() const noexcept;
        [[nodiscard]] int overrideCount() const noexcept;
        void clearOverrides() noexcept;
        [[nodiscard]] bool hasOverride (Token t) const noexcept { return overrides[static_cast<size_t> (t)].has_value(); }
        void setOverride (Token t, torq::Colour c) noexcept     { overrides[static_cast<size_t> (t)] = c; }
        void clearOverride (Token t) noexcept                   { overrides[static_cast<size_t> (t)].reset(); }
        bool operator== (const CustomSpec&) const noexcept = default;
    };

    /** One WCAG contrast measurement produced by audit(). */
    struct ContrastCheck
    {
        torq::String label;
        double ratio = 1.0;
        double required = 3.0;
        [[nodiscard]] bool pass() const noexcept { return ratio >= required; }
    };

    // The colours in use: the current theme's. Read them when painting.
    inline torq::Colour inset, base, surface, raised, hover, line, lineStrong;
    inline torq::Colour textStrong, text, dimText, faintText;
    inline torq::Colour accent, accentLight, accentDeep, selection;
    inline torq::Colour good, warn, danger, cursor;
    inline torq::Colour meterLow, meterMid, meterHigh, clipOff;
    inline torq::Colour canvas, lane, laneAlternate, waveform, overlay;
    inline bool wordmarkFollowsAccent = true;

    // Sizes.
    constexpr float radius = 4.0f;                   // corners of buttons, fields, rows
    constexpr float smallText = 11.0f, bodyText = 13.0f, labelText = 14.0f, headingText = 16.0f;
    constexpr int gap = 8;                           // between controls, and around a panel's contents

    /** The themes, in menu order ("Dark" first, the default), and the 9 WCAG-verified accents. */
    torq::StringArray themeNames();
    torq::StringArray accentNames();

    /** The waveform colours: "Theme" (the theme's own) first, then "Match Accent", then named colours. */
    torq::StringArray waveformNames();

    /** Curated built-in studio palettes (Torqwave Orange default first). */
    const std::vector<Preset>& presets();
    std::optional<Preset> findPreset (const torq::String& idOrName);

    /** A theme with an accent ("Blue" if the name isn't known; "#RRGGBB" hex accepted; "Dark" for an
        unknown theme) and a waveform colour ("Theme", "Match Accent", named colour, or "#RRGGBB"). */
    Palette make (const torq::String& theme, const torq::String& accentName, const torq::String& waveformName = "Theme");

    /** Builds a full Palette from a CustomSpec, auto-deriving surface, canvas and accent ramps before
        applying explicit per-token overrides. */
    Palette make (const CustomSpec&);

    /** Puts a palette into use: the colours above, the look-and-feel, the colours given to controls
        with follow(), and a repaint of every window. */
    void apply (const Palette&);

    /** Applies a full CustomSpec (updating wordmarkFollowsAccent, currentSpec(), and all windows). */
    void apply (const CustomSpec&);

    /** The palette and spec in use. */
    const Palette& current();
    const CustomSpec& currentSpec();

    /** Official Torqwave brand orange (Art/ridges.py HOT = #ff5c1f on dark themes, #d9480f on light). */
    inline torq::Colour brandOrange() noexcept
    {
        return current().light ? torq::Colour (0xffd9480f) : torq::Colour (0xffff5c1f);
    }

    /** Wordmark colour for "WAVE" and brand badges: follows the user's chosen accent by default
        (which is #ff5c1f on Torqwave Orange), or stays fixed brand orange when wordmarkFollowsAccent is false. */
    inline torq::Colour wordmarkColour() noexcept
    {
        return wordmarkFollowsAccent ? accent : brandOrange();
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

    /** Runs the 9 WCAG contrast checks enforced by ThemeTests against a Palette. */
    std::vector<ContrastCheck> audit (const Palette&);

    /** Returns a copy of spec with low-contrast custom overrides nudged until WCAG checks pass. */
    CustomSpec autoFixContrast (const CustomSpec&);

    /** Strict hex formatting ("#RRGGBB" or "#AARRGGBB") and parsing. */
    torq::String formatHex (torq::Colour, bool includeAlpha = false);
    std::optional<torq::Colour> parseHex (const torq::String& text);

    /** Offline shareable .tqtheme JSON serialization (schema: "torqwave.theme.v1"). */
    torq::String toJson (const CustomSpec&, bool compact = false);
    std::optional<CustomSpec> fromJson (const torq::String& jsonText, torq::String* errorOut = nullptr);

    /** Local user palette store (<appData>/Palettes, .tqtheme files), with path-traversal and symlink guards. */
    std::vector<CustomSpec> loadUserPalettes (const torq::File& folder);
    bool saveUserPalette (const torq::File& folder, const CustomSpec& spec, torq::String* errorOut = nullptr);
    bool deleteUserPalette (const torq::File& folder, const torq::String& name);
    std::optional<CustomSpec> findSavedPalette (const torq::File& folder, const torq::String& idOrName);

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
