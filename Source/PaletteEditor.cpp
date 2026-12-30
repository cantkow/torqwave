#include "PaletteEditor.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace
{
    constexpr std::array<Theme::Token, 5> kSimpleTokens {
        Theme::Token::accent,
        Theme::Token::base,
        Theme::Token::canvas,
        Theme::Token::waveform,
        Theme::Token::cursor
    };

    const char* simpleTokenTitle (Theme::Token t) noexcept
    {
        switch (t)
        {
            case Theme::Token::accent:   return "Accent";
            case Theme::Token::base:     return "Surface Base";
            case Theme::Token::canvas:   return "Canvas";
            case Theme::Token::waveform: return "Waveform";
            case Theme::Token::cursor:   return "Playhead";
            default:                     return Theme::tokenLabel (t);
        }
    }

    void rgbToHsv (torq::Colour c, float& h, float& s, float& v) noexcept
    {
        const float r = c.getRed() / 255.0f;
        const float g = c.getGreen() / 255.0f;
        const float b = c.getBlue() / 255.0f;
        const float mx = torq::jmax (r, torq::jmax (g, b));
        const float mn = torq::jmin (r, torq::jmin (g, b));
        const float d = mx - mn;

        v = mx;
        s = mx > 1.0e-5f ? (d / mx) : 0.0f;

        if (d <= 1.0e-5f)
        {
            h = 0.0f;
            return;
        }

        if (mx == r)      h = std::fmod ((g - b) / d + 6.0f, 6.0f) / 6.0f;
        else if (mx == g) h = ((b - r) / d + 2.0f) / 6.0f;
        else              h = ((r - g) / d + 4.0f) / 6.0f;
    }

    void drawMiniWave (torq::Graphics& g, torq::Rectangle<float> area, torq::Colour waveCol, float seed)
    {
        if (area.getWidth() < 8.0f || area.getHeight() < 4.0f)
            return;

        const float mid = area.getCentreY();
        const float amp = area.getHeight() * 0.42f;
        constexpr int steps = 28;
        torq::Path path;
        for (int i = 0; i <= steps; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (steps);
            const float x = area.getX() + t * area.getWidth();
            const float env = std::sin (t * 3.14159265f) * 0.65f + 0.35f;
            const float w = std::abs (std::sin (t * 24.0f + seed) * 0.58f + std::cos (t * 53.0f + seed * 1.9f) * 0.32f) * env * amp;
            if (i == 0) path.startNewSubPath (x, mid - w);
            else        path.lineTo (x, mid - w);
        }
        for (int i = steps; i >= 0; --i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (steps);
            const float x = area.getX() + t * area.getWidth();
            const float env = std::sin (t * 3.14159265f) * 0.65f + 0.35f;
            const float w = std::abs (std::sin (t * 24.0f + seed) * 0.58f + std::cos (t * 53.0f + seed * 1.9f) * 0.32f) * env * amp;
            path.lineTo (x, mid + w);
        }
        path.closeSubPath();
        g.setColour (waveCol.withAlpha (0.88f));
        g.fillPath (path);
    }

    bool isSymlinkFile (const torq::File& file)
    {
        std::error_code ec;
        const auto st = std::filesystem::symlink_status (std::filesystem::path (file.getFullPathName().toStdString()), ec);
        return ! ec && std::filesystem::is_symlink (st);
    }
}

//==============================================================================
/** Inline Console Precision HSV + Hex colour picker (mouse and iPadOS touch). */
class PaletteEditor::HsvPicker final : public torq::Component
{
public:
    std::function<void (torq::Colour)> onColourChanged;
    std::function<void()> onResetToken;
    std::function<void()> onClose;

    HsvPicker()
    {
        hexInput.setFont (torq::FontOptions (12.5f));
        hexInput.setJustification (torq::Justification::centredLeft);
        hexInput.setInputRestrictions (9, "#0123456789abcdefABCDEF");
        hexInput.onTextChange = [this] { handleHexTyping (false); };
        hexInput.onReturnKey = [this] { handleHexTyping (true); };
        hexInput.onFocusLost = [this] { syncHexText(); };
        addAndMakeVisible (hexInput);

        resetButton.setTooltip ("Clear this token's override and revert to the auto-derived colour");
        resetButton.onClick = [this] { if (onResetToken != nullptr) onResetToken(); };
        addAndMakeVisible (resetButton);

        closeButton.setTooltip ("Close colour picker");
        closeButton.onClick = [this] { if (onClose != nullptr) onClose(); };
        Theme::markGhost (closeButton);
        addAndMakeVisible (closeButton);

        buildHueImage();
    }

    void setTarget (Theme::Token tok, torq::Colour col, bool overridden)
    {
        token = tok;
        showAlpha = (tok == Theme::Token::selection);
        isOverridden = overridden;
        setColourInternal (col, false);
        resetButton.setEnabled (overridden);
        resized();
        repaint();
    }

    bool applyHexText (const torq::String& text)
    {
        const auto parsed = Theme::parseHex (text);
        if (! parsed.has_value())
            return false;

        const auto next = showAlpha ? *parsed : parsed->withAlpha (1.0f);
        setColourInternal (next, true);
        return true;
    }

    void paint (torq::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Theme::accent.withAlpha (0.65f));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);

        // Header line
        g.setColour (Theme::textStrong);
        g.setFont (torq::FontOptions (12.5f, torq::Font::bold));
        const auto title = torq::String ("Editing: ") + Theme::tokenLabel (token) + " (" + Theme::tokenGroup (token) + ")";
        g.drawText (title, titleRect, torq::Justification::centredLeft, true);

        // Live preview chip
        if (! swatchRect.isEmpty())
        {
            const auto sr = swatchRect.toFloat();
            g.setColour (Theme::surface);
            g.fillRoundedRectangle (sr, 4.0f);
            g.setColour (colour);
            g.fillRoundedRectangle (sr.reduced (1.5f), 3.0f);
            g.setColour (Theme::lineStrong);
            g.drawRoundedRectangle (sr, 4.0f, 1.0f);
        }

        // 2D Saturation / Brightness square
        if (! svRect.isEmpty())
        {
            ensureSvImage();
            g.drawImage (svImage, svRect.toFloat());
            g.setColour (Theme::lineStrong);
            g.drawRect (svRect, 1);

            const float cx = svRect.getX() + sat * static_cast<float> (svRect.getWidth());
            const float cy = svRect.getY() + (1.0f - val) * static_cast<float> (svRect.getHeight());
            g.setColour (torq::Colours::black.withAlpha (0.85f));
            g.drawEllipse (cx - 6.0f, cy - 6.0f, 12.0f, 12.0f, 2.0f);
            g.setColour (torq::Colours::white);
            g.drawEllipse (cx - 5.0f, cy - 5.0f, 10.0f, 10.0f, 1.5f);
        }

        // Vertical Hue rainbow bar
        if (! hueRect.isEmpty())
        {
            g.drawImage (hueImage, hueRect.toFloat());
            g.setColour (Theme::lineStrong);
            g.drawRect (hueRect, 1);

            const float hy = hueRect.getY() + hue * static_cast<float> (hueRect.getHeight());
            g.setColour (torq::Colours::black);
            g.fillRect (hueRect.getX() - 1.0f, hy - 2.5f, static_cast<float> (hueRect.getWidth()) + 2.0f, 5.0f);
            g.setColour (torq::Colours::white);
            g.fillRect (static_cast<float> (hueRect.getX()), hy - 1.5f, static_cast<float> (hueRect.getWidth()), 3.0f);
        }

        // Optional Alpha bar (for Selection)
        if (showAlpha && ! alphaRect.isEmpty())
        {
            const auto ar = alphaRect.toFloat();
            g.setColour (Theme::surface);
            g.fillRect (ar);
            const auto opaque = colour.withAlpha (1.0f);
            g.setGradientFill (torq::ColourGradient (opaque, ar.getX(), ar.getY(), opaque.withAlpha (0.0f), ar.getX(), ar.getBottom(), false));
            g.fillRect (ar);
            g.setColour (Theme::lineStrong);
            g.drawRect (alphaRect, 1);

            const float ay = ar.getY() + (1.0f - alpha) * ar.getHeight();
            g.setColour (torq::Colours::black);
            g.fillRect (ar.getX() - 1.0f, ay - 2.5f, ar.getWidth() + 2.0f, 5.0f);
            g.setColour (torq::Colours::white);
            g.fillRect (ar.getX(), ay - 1.5f, ar.getWidth(), 3.0f);
        }

        // RGB / HSV readout
        if (! infoRect.isEmpty())
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.5f));
            const auto rgbText = "RGB " + torq::String (colour.getRed()) + ", " + torq::String (colour.getGreen()) + ", " + torq::String (colour.getBlue())
                                 + (showAlpha ? ("  A " + torq::String (torq::roundToInt (alpha * 100.0f)) + "%") : torq::String());
            g.drawText (rgbText, infoRect, torq::Justification::centredLeft, true);
        }

        // Quick accent dots
        for (size_t i = 0; i < quickDotRects.size(); ++i)
        {
            const auto dr = quickDotRects[i].toFloat();
            g.setColour (quickDotColours[i]);
            g.fillEllipse (dr);
            g.setColour (Theme::lineStrong);
            g.drawEllipse (dr, 1.0f);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto top = r.removeFromTop (24);
        closeButton.setBounds (top.removeFromRight (26));
        top.removeFromRight (4);
        resetButton.setBounds (top.removeFromRight (92));
        top.removeFromRight (8);
        swatchRect = top.removeFromLeft (24).reduced (0, 2);
        top.removeFromLeft (8);
        titleRect = top;

        r.removeFromTop (8);
        const int sqSize = torq::jlimit (84, 118, r.getHeight());
        svRect = r.removeFromLeft (torq::jmin (164, torq::jmax (110, r.getWidth() / 3))).withHeight (sqSize);
        r.removeFromLeft (8);
        hueRect = r.removeFromLeft (22).withHeight (sqSize);
        r.removeFromLeft (8);
        if (showAlpha)
        {
            alphaRect = r.removeFromLeft (20).withHeight (sqSize);
            r.removeFromLeft (8);
        }
        else
        {
            alphaRect = {};
        }

        auto right = r.withHeight (sqSize);
        hexInput.setBounds (right.removeFromTop (26).withWidth (torq::jmin (128, right.getWidth())));
        right.removeFromTop (6);
        infoRect = right.removeFromTop (18);
        right.removeFromTop (8);

        quickDotRects.clear();
        quickDotColours.clear();
        const auto names = Theme::accentNames();
        const auto curBase = Theme::current().name;
        int dx = right.getX(), dy = right.getY();
        constexpr int dot = 16, gap = 6;
        for (const auto& name : names)
        {
            if (dx + dot > right.getRight())
            {
                dx = right.getX();
                dy += dot + gap;
            }
            if (dy + dot > right.getBottom() + 4)
                break;

            quickDotRects.push_back ({ dx, dy, dot, dot });
            quickDotColours.push_back (Theme::make (curBase, name).accent);
            dx += dot + gap;
        }
    }

    void mouseDown (const torq::MouseEvent& e) override
    {
        const auto pos = e.getPosition();
        if (svRect.expanded (4).contains (pos))
        {
            dragMode = 1;
            updateFromPointer (pos);
            return;
        }
        if (hueRect.expanded (4).contains (pos))
        {
            dragMode = 2;
            updateFromPointer (pos);
            return;
        }
        if (showAlpha && alphaRect.expanded (4).contains (pos))
        {
            dragMode = 3;
            updateFromPointer (pos);
            return;
        }
        for (size_t i = 0; i < quickDotRects.size(); ++i)
        {
            if (quickDotRects[i].expanded (2).contains (pos))
            {
                const auto picked = showAlpha ? quickDotColours[i].withAlpha (alpha) : quickDotColours[i].withAlpha (1.0f);
                setColourInternal (picked, true);
                return;
            }
        }
        dragMode = 0;
    }

    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (dragMode != 0)
            updateFromPointer (e.getPosition());
    }

    void mouseUp (const torq::MouseEvent&) override
    {
        dragMode = 0;
    }

private:
    void setColourInternal (torq::Colour c, bool notify)
    {
        colour = c;
        float newH = hue, newS = sat, newV = val;
        rgbToHsv (c, newH, newS, newV);
        if (newS > 0.005f)
            hue = newH;
        sat = newS;
        val = newV;
        alpha = showAlpha ? c.getFloatAlpha() : 1.0f;
        syncHexText();
        repaint();
        if (notify && onColourChanged != nullptr)
            onColourChanged (colour);
    }

    void updateFromPointer (torq::Point<int> p)
    {
        if (dragMode == 1 && ! svRect.isEmpty())
        {
            sat = torq::jlimit (0.0f, 1.0f, static_cast<float> (p.x - svRect.getX()) / static_cast<float> (svRect.getWidth()));
            val = 1.0f - torq::jlimit (0.0f, 1.0f, static_cast<float> (p.y - svRect.getY()) / static_cast<float> (svRect.getHeight()));
        }
        else if (dragMode == 2 && ! hueRect.isEmpty())
        {
            hue = torq::jlimit (0.0f, 0.9999f, static_cast<float> (p.y - hueRect.getY()) / static_cast<float> (hueRect.getHeight()));
        }
        else if (dragMode == 3 && showAlpha && ! alphaRect.isEmpty())
        {
            alpha = 1.0f - torq::jlimit (0.0f, 1.0f, static_cast<float> (p.y - alphaRect.getY()) / static_cast<float> (alphaRect.getHeight()));
        }

        colour = torq::Colour::fromHSV (hue, sat, val, showAlpha ? alpha : 1.0f);
        syncHexText();
        repaint();
        if (onColourChanged != nullptr)
            onColourChanged (colour);
    }

    void handleHexTyping (bool forceNotify)
    {
        if (syncingHex)
            return;

        const auto text = hexInput.getText().trim();
        const auto digits = text.startsWithChar ('#') ? text.substring (1) : text;
        if (! forceNotify && digits.length() != 6 && digits.length() != 8)
            return;

        if (const auto parsed = Theme::parseHex (text); parsed.has_value())
        {
            const auto next = showAlpha ? *parsed : parsed->withAlpha (1.0f);
            if (next != colour || forceNotify)
            {
                colour = next;
                float newH = hue, newS = sat, newV = val;
                rgbToHsv (colour, newH, newS, newV);
                if (newS > 0.005f) hue = newH;
                sat = newS;
                val = newV;
                alpha = showAlpha ? colour.getFloatAlpha() : 1.0f;
                repaint();
                if (onColourChanged != nullptr)
                    onColourChanged (colour);
            }
        }
    }

    void syncHexText()
    {
        syncingHex = true;
        hexInput.setText (Theme::formatHex (colour, showAlpha && colour.getAlpha() < 255), false);
        syncingHex = false;
    }

    void buildHueImage()
    {
        constexpr int w = 16, h = 128;
        hueImage = torq::Image (torq::Image::ARGB, w, h, true);
        for (int y = 0; y < h; ++y)
        {
            const auto col = torq::Colour::fromHSV (static_cast<float> (y) / static_cast<float> (h), 1.0f, 1.0f, 1.0f);
            for (int x = 0; x < w; ++x)
                hueImage.setPixelAt (x, y, col);
        }
    }

    void ensureSvImage()
    {
        if (svImage.isValid() && std::abs (cachedSvHue - hue) < 1.0e-4f)
            return;

        constexpr int w = 64, h = 64;
        svImage = torq::Image (torq::Image::ARGB, w, h, true);
        for (int y = 0; y < h; ++y)
        {
            const float v = 1.0f - static_cast<float> (y) / static_cast<float> (h - 1);
            for (int x = 0; x < w; ++x)
            {
                const float s = static_cast<float> (x) / static_cast<float> (w - 1);
                svImage.setPixelAt (x, y, torq::Colour::fromHSV (hue, s, v, 1.0f));
            }
        }
        cachedSvHue = hue;
    }

    Theme::Token token = Theme::Token::accent;
    bool showAlpha = false;
    bool isOverridden = false;
    bool syncingHex = false;
    int dragMode = 0;

    torq::Colour colour { 0xffff5c1fu };
    float hue = 0.05f, sat = 0.88f, val = 1.0f, alpha = 1.0f;
    float cachedSvHue = -1.0f;
    torq::Image svImage, hueImage;

    torq::Rectangle<int> titleRect, swatchRect, svRect, hueRect, alphaRect, infoRect;
    std::vector<torq::Rectangle<int>> quickDotRects;
    std::vector<torq::Colour> quickDotColours;

    torq::TextEditor hexInput;
    torq::TextButton resetButton { "Reset Token" };
    torq::TextButton closeButton { "x" };
};

//==============================================================================
PaletteEditor::PaletteEditor (Callbacks callbacks)
    : cb (std::move (callbacks))
{
    autoFixButton.setTooltip ("Nudge any failing custom overrides until all 9 WCAG contrast checks pass");
    autoFixButton.onClick = [this] { triggerAutoFix(); };
    addAndMakeVisible (autoFixButton);

    saveButton.setTooltip ("Save the current palette into your local Palettes folder (.tqtheme)");
    saveButton.onClick = [this] { promptSavePalette(); };
    addAndMakeVisible (saveButton);

    deleteButton.setTooltip ("Delete the currently selected custom user palette");
    deleteButton.onClick = [this] { deleteCurrentUserPalette(); };
    addAndMakeVisible (deleteButton);

    importButton.setTooltip ("Import an offline .tqtheme JSON palette file");
    importButton.onClick = [this] { importPaletteFile(); };
    addAndMakeVisible (importButton);

    exportButton.setTooltip ("Export the current palette as a shareable .tqtheme JSON file");
    exportButton.onClick = [this] { exportPaletteFile(); };
    addAndMakeVisible (exportButton);

    resetButton.setTooltip ("Reset back to the default Torqwave Orange palette");
    resetButton.onClick = [this]
    {
        if (const auto def = Theme::findPreset ("torqwave-orange"); def.has_value())
        {
            closeTokenPicker();
            commitSpec (Theme::CustomSpec::fromPreset (*def));
        }
    };
    addAndMakeVisible (resetButton);

    wordmarkToggle.setTooltip ("When enabled, the WAVE wordmark in Torqwave Synth, Sampler, Swarm Guitar and Home matches your chosen accent. Turn off to keep WAVE fixed Torqwave Hot Orange.");
    wordmarkToggle.onClick = [this]
    {
        auto next = spec;
        next.wordmarkFollowsAccent = wordmarkToggle.getToggleState();
        commitSpec (next);
    };
    addAndMakeVisible (wordmarkToggle);

    baseLabel.setFont (torq::FontOptions (12.5f, torq::Font::bold));
    Theme::follow (baseLabel, torq::Label::textColourId, Theme::dimText);
    addAndMakeVisible (baseLabel);

    baseBox.addItemList (Theme::themeNames(), 1);
    baseBox.setTooltip ("Choose one of the 10 base surface palettes");
    baseBox.onChange = [this]
    {
        const auto names = Theme::themeNames();
        const int idx = baseBox.getSelectedItemIndex();
        if (! torq::isPositiveAndBelow (idx, names.size()))
            return;

        auto next = spec;
        next.baseTheme = names[idx];
        next.presetId = {};
        next.clearOverride (Theme::Token::base);
        commitSpec (next);
    };
    addAndMakeVisible (baseBox);

    advancedToggleButton.setTooltip ("Show or hide all 28 individual Theme::Palette colour tokens (Option C)");
    advancedToggleButton.onClick = [this] { setAdvancedOpen (! advancedOpen); };
    addAndMakeVisible (advancedToggleButton);

    clearOverridesButton.setTooltip ("Remove all individual custom colour overrides while keeping your base theme, accent and waveform");
    clearOverridesButton.onClick = [this]
    {
        auto next = spec;
        next.clearOverrides();
        commitSpec (next);
    };
    addAndMakeVisible (clearOverridesButton);

    picker = std::make_unique<HsvPicker>();
    picker->onColourChanged = [this] (torq::Colour col)
    {
        if (! editingToken.has_value())
            return;

        auto next = spec;
        next.presetId = {};
        next.setOverride (*editingToken, col);
        commitSpec (next, false);
    };
    picker->onResetToken = [this]
    {
        if (! editingToken.has_value())
            return;

        auto next = spec;
        next.clearOverride (*editingToken);
        commitSpec (next, true);
    };
    picker->onClose = [this] { closeTokenPicker(); };
    addChildComponent (*picker);

    refresh();
    setSize (620, preferredHeightForWidth (620));
}

PaletteEditor::~PaletteEditor() = default;

void PaletteEditor::refresh()
{
    spec = cb.getSpec != nullptr ? cb.getSpec() : Theme::currentSpec();
    reloadUserPalettes();
    lastAudit = Theme::audit (Theme::make (spec));

    wordmarkToggle.setToggleState (spec.wordmarkFollowsAccent, torq::dontSendNotification);
    const auto themes = Theme::themeNames();
    const int baseIdx = torq::jmax (0, themes.indexOf (spec.baseTheme));
    baseBox.setSelectedItemIndex (baseIdx, torq::dontSendNotification);

    if (editingToken.has_value())
    {
        const auto pal = Theme::make (spec);
        picker->setTarget (*editingToken, Theme::getToken (pal, *editingToken), spec.hasOverride (*editingToken));
    }

    updateButtonStates();
    updateHeightIfNeeded();
    rebuildHits();
    repaint();
}

void PaletteEditor::reloadUserPalettes()
{
    if (cb.getUserPalettesFolder != nullptr)
        userPalettes = Theme::loadUserPalettes (cb.getUserPalettesFolder());
    else
        userPalettes.clear();
}

void PaletteEditor::commitSpec (const Theme::CustomSpec& next, bool syncPicker)
{
    spec = next;
    if (cb.applySpec != nullptr)
        cb.applySpec (spec);
    else
        Theme::apply (spec);

    lastAudit = Theme::audit (Theme::make (spec));
    wordmarkToggle.setToggleState (spec.wordmarkFollowsAccent, torq::dontSendNotification);
    const auto themes = Theme::themeNames();
    baseBox.setSelectedItemIndex (torq::jmax (0, themes.indexOf (spec.baseTheme)), torq::dontSendNotification);

    if (syncPicker && editingToken.has_value())
    {
        const auto pal = Theme::make (spec);
        picker->setTarget (*editingToken, Theme::getToken (pal, *editingToken), spec.hasOverride (*editingToken));
    }

    updateButtonStates();
    updateHeightIfNeeded();
    rebuildHits();
    repaint();
}

void PaletteEditor::updateButtonStates()
{
    const int ovCount = spec.overrideCount();
    advancedToggleButton.setButtonText ((advancedOpen ? "Hide Advanced 28 Tokens" : "Advanced: All 28 Tokens")
                                        + (ovCount > 0 ? (" (" + torq::String (ovCount) + " custom)") : torq::String()));
    clearOverridesButton.setEnabled (ovCount > 0);
    deleteButton.setEnabled (isCurrentUserPalette());

    bool allPass = true;
    for (const auto& check : lastAudit)
        if (! check.pass())
            allPass = false;

    autoFixButton.setEnabled (! allPass || ovCount > 0);
}

bool PaletteEditor::isCurrentUserPalette() const
{
    if (spec.presetId.isNotEmpty() || spec.name.isEmpty())
        return false;

    for (const auto& u : userPalettes)
        if (u.name.equalsIgnoreCase (spec.name))
            return true;

    return false;
}

void PaletteEditor::setAdvancedOpen (bool open)
{
    if (advancedOpen == open)
        return;

    advancedOpen = open;
    updateButtonStates();
    updateHeightIfNeeded();
    resized();
    repaint();
}

void PaletteEditor::openTokenPicker (Theme::Token token)
{
    editingToken = token;
    const auto pal = Theme::make (spec);
    picker->setTarget (token, Theme::getToken (pal, token), spec.hasOverride (token));
    picker->setVisible (true);
    updateHeightIfNeeded();
    resized();
    repaint();
}

void PaletteEditor::closeTokenPicker()
{
    if (! editingToken.has_value())
        return;

    editingToken.reset();
    picker->setVisible (false);
    updateHeightIfNeeded();
    resized();
    repaint();
}

bool PaletteEditor::setPickerHex (const torq::String& hex)
{
    if (! editingToken.has_value())
        openTokenPicker (Theme::Token::accent);

    return picker->applyHexText (hex);
}

void PaletteEditor::triggerAutoFix()
{
    commitSpec (Theme::autoFixContrast (spec));
}

torq::String PaletteEditor::getAuditSummaryText() const
{
    int passed = 0;
    for (const auto& c : lastAudit)
        if (c.pass())
            ++passed;

    return torq::String (passed) + "/" + torq::String (static_cast<int> (lastAudit.size()))
           + (passed == static_cast<int> (lastAudit.size()) ? " WCAG PASS" : " WCAG WARN");
}

void PaletteEditor::updateHeightIfNeeded()
{
    const int w = getWidth() > 100 ? getWidth() : 620;
    const int wanted = preferredHeightForWidth (w);
    if (wanted != lastReportedHeight)
    {
        lastReportedHeight = wanted;
        setSize (w, wanted);
        if (cb.onHeightChanged != nullptr)
            cb.onHeightChanged();
    }
}

PaletteEditor::LayoutMetrics PaletteEditor::computeLayout (int width) const
{
    LayoutMetrics m;
    const int w = torq::jmax (260, width);
    const bool narrow = w < 460;
    int y = 2;

    // 1. Top actions + WCAG pill
    m.auditPill = { 0, y, 134, 24 };
    if (narrow)
    {
        y += 30;
        m.topActions = { 0, y, w, 58 };
        y += 66;
    }
    else
    {
        m.topActions = { 142, y, w - 142, 26 };
        y += 34;
    }

    // 2. Wordmark toggle
    m.wordmarkRow = { 0, y, w, 26 };
    y += 32;

    // 3. Studio Palettes Swatch Grid (12 built-ins + user palettes)
    m.presetHeader = { 0, y, w, 18 };
    y += 22;
    const int totalCards = static_cast<int> (Theme::presets().size() + userPalettes.size());
    const int cols = w >= 560 ? 4 : (w >= 390 ? 3 : 2);
    const int rows = (totalCards + cols - 1) / cols;
    constexpr int cardH = 66, cardGap = 6;
    const int gridH = rows * cardH + torq::jmax (0, rows - 1) * cardGap;
    m.presetArea = { 0, y, w, gridH };
    y += gridH + 12;

    // 4. Base surface dropdown
    m.quickRow = { 0, y, w, 26 };
    y += 34;

    // 5. 9 Accent pills
    m.accentLabel = { 0, y, w, 18 };
    y += 20;
    {
        int x = 0, rowCount = 1;
        for (const auto& name : Theme::accentNames())
        {
            const int pillW = torq::jmax (66, name.length() * 7 + 28);
            if (x > 0 && x + pillW > w) { x = 0; ++rowCount; }
            x += pillW + 6;
        }
        m.accentArea = { 0, y, w, rowCount * 26 + (rowCount - 1) * 5 };
        y += m.accentArea.getHeight() + 10;
    }

    // 6. 7 Waveform pills
    m.waveformLabel = { 0, y, w, 18 };
    y += 20;
    {
        int x = 0, rowCount = 1;
        for (const auto& name : Theme::waveformNames())
        {
            const auto disp = name == "Theme" ? torq::String ("Theme's Own") : name;
            const int pillW = torq::jmax (68, disp.length() * 7 + 26);
            if (x > 0 && x + pillW > w) { x = 0; ++rowCount; }
            x += pillW + 6;
        }
        m.waveformArea = { 0, y, w, rowCount * 26 + (rowCount - 1) * 5 };
        y += m.waveformArea.getHeight() + 12;
    }

    // 7. Simple 5-Role Custom Swatches
    m.customHeader = { 0, y, w, 18 };
    y += 22;
    {
        const int sCols = w >= 520 ? 5 : (w >= 340 ? 3 : 2);
        const int sRows = (static_cast<int> (kSimpleTokens.size()) + sCols - 1) / sCols;
        m.simpleTokensArea = { 0, y, w, sRows * 46 + (sRows - 1) * 6 };
        y += m.simpleTokensArea.getHeight() + 10;
    }

    // 8. Inline HSV + Hex Colour Picker (when editing a token)
    if (editingToken.has_value())
    {
        m.pickerArea = { 0, y, w, 162 };
        y += 172;
    }

    // 9. Advanced 28-token drawer toggle + grid
    m.advancedToggleRow = { 0, y, w, 26 };
    y += 32;

    if (advancedOpen)
    {
        const int advCols = w >= 560 ? 3 : 2;
        int advY = y;
        torq::String lastGroup;
        int inGroup = 0;
        auto flushGroup = [&]
        {
            if (inGroup > 0)
            {
                const int gRows = (inGroup + advCols - 1) / advCols;
                advY += gRows * 32 + torq::jmax (0, gRows - 1) * 4 + 8;
                inGroup = 0;
            }
        };
        for (int i = 0; i < Theme::tokenCount; ++i)
        {
            const torq::String grp (Theme::tokenGroup (static_cast<Theme::Token> (i)));
            if (grp != lastGroup)
            {
                flushGroup();
                advY += 18;
                lastGroup = grp;
            }
            ++inGroup;
        }
        flushGroup();
        m.advancedArea = { 0, y, w, advY - y };
        y = advY + 4;
    }

    // 10. Live Console Mini Preview
    m.previewHeader = { 0, y, w, 18 };
    y += 20;
    m.previewArea = { 0, y, w, 56 };
    y += 64;

    // 11. Collapsible WCAG audit breakdown (shown if opened or if any check fails)
    bool hasFail = false;
    for (const auto& check : lastAudit)
        if (! check.pass())
            hasFail = true;

    if (auditOpen || hasFail)
    {
        const int auditRows = static_cast<int> (lastAudit.size());
        const int aCols = w >= 520 ? 2 : 1;
        const int aRows = (auditRows + aCols - 1) / aCols;
        m.auditListArea = { 0, y, w, aRows * 20 + 12 };
        y += m.auditListArea.getHeight() + 6;
    }

    m.totalHeight = y + 4;
    return m;
}

int PaletteEditor::preferredHeightForWidth (int width) const
{
    return computeLayout (width).totalHeight;
}

void PaletteEditor::rebuildHits()
{
    hits.clear();
    const auto m = computeLayout (getWidth() > 100 ? getWidth() : 620);

    hits.push_back ({ m.auditPill, 7, 0, {} });

    // Preset + User Palette cards
    const auto& builtIns = Theme::presets();
    const int totalCards = static_cast<int> (builtIns.size() + userPalettes.size());
    const int cols = m.presetArea.getWidth() >= 560 ? 4 : (m.presetArea.getWidth() >= 390 ? 3 : 2);
    constexpr int cardH = 66, cardGap = 6;
    const int cardW = (m.presetArea.getWidth() - (cols - 1) * cardGap) / cols;

    for (int i = 0; i < totalCards; ++i)
    {
        const int col = i % cols, row = i / cols;
        const torq::Rectangle<int> r (m.presetArea.getX() + col * (cardW + cardGap),
                                      m.presetArea.getY() + row * (cardH + cardGap),
                                      cardW, cardH);
        if (i < static_cast<int> (builtIns.size()))
            hits.push_back ({ r, 0, i, builtIns[static_cast<size_t> (i)].id });
        else
            hits.push_back ({ r, 1, i - static_cast<int> (builtIns.size()), userPalettes[static_cast<size_t> (i - static_cast<int> (builtIns.size()))].name });
    }

    // 9 Accent pills
    {
        int x = m.accentArea.getX(), y = m.accentArea.getY();
        const auto names = Theme::accentNames();
        for (int i = 0; i < names.size(); ++i)
        {
            const int pillW = torq::jmax (66, names[i].length() * 7 + 28);
            if (x > m.accentArea.getX() && x + pillW > m.accentArea.getRight())
            {
                x = m.accentArea.getX();
                y += 31;
            }
            hits.push_back ({ { x, y, pillW, 26 }, 2, i, names[i] });
            x += pillW + 6;
        }
    }

    // 7 Waveform pills
    {
        int x = m.waveformArea.getX(), y = m.waveformArea.getY();
        const auto names = Theme::waveformNames();
        for (int i = 0; i < names.size(); ++i)
        {
            const auto disp = names[i] == "Theme" ? torq::String ("Theme's Own") : names[i];
            const int pillW = torq::jmax (68, disp.length() * 7 + 26);
            if (x > m.waveformArea.getX() && x + pillW > m.waveformArea.getRight())
            {
                x = m.waveformArea.getX();
                y += 31;
            }
            hits.push_back ({ { x, y, pillW, 26 }, 3, i, names[i] });
            x += pillW + 6;
        }
    }

    // 5 Simple token swatches (+ clear badge)
    {
        const int sCols = m.simpleTokensArea.getWidth() >= 520 ? 5 : (m.simpleTokensArea.getWidth() >= 340 ? 3 : 2);
        constexpr int gap = 6, h = 46;
        const int cw = (m.simpleTokensArea.getWidth() - (sCols - 1) * gap) / sCols;
        for (int i = 0; i < static_cast<int> (kSimpleTokens.size()); ++i)
        {
            const int col = i % sCols, row = i / sCols;
            const torq::Rectangle<int> r (m.simpleTokensArea.getX() + col * (cw + gap),
                                          m.simpleTokensArea.getY() + row * (h + gap), cw, h);
            const auto tok = kSimpleTokens[static_cast<size_t> (i)];
            if (spec.hasOverride (tok))
                hits.push_back ({ { r.getRight() - 18, r.getY() + 2, 16, 16 }, 6, static_cast<int> (tok), {} });
            hits.push_back ({ r, 4, static_cast<int> (tok), {} });
        }
    }

    // Advanced 28 token cells
    if (advancedOpen && ! m.advancedArea.isEmpty())
    {
        const int advCols = m.advancedArea.getWidth() >= 560 ? 3 : 2;
        constexpr int gap = 6, cellH = 32;
        const int cellW = (m.advancedArea.getWidth() - (advCols - 1) * gap) / advCols;
        int gy = m.advancedArea.getY();
        torq::String lastGroup;
        int col = 0;
        for (int i = 0; i < Theme::tokenCount; ++i)
        {
            const auto tok = static_cast<Theme::Token> (i);
            const torq::String grp (Theme::tokenGroup (tok));
            if (grp != lastGroup)
            {
                if (lastGroup.isNotEmpty())
                {
                    if (col > 0) gy += cellH + 4;
                    gy += 8;
                }
                gy += 18;
                lastGroup = grp;
                col = 0;
            }
            const torq::Rectangle<int> r (m.advancedArea.getX() + col * (cellW + gap), gy, cellW, cellH);
            if (spec.hasOverride (tok))
                hits.push_back ({ { r.getRight() - 18, r.getY() + 7, 16, 18 }, 6, i, {} });
            hits.push_back ({ r, 5, i, {} });
            ++col;
            if (col >= advCols)
            {
                col = 0;
                gy += cellH + 4;
            }
        }
    }
}

void PaletteEditor::resized()
{
    const auto m = computeLayout (getWidth());

    // Lay out top action buttons inside m.topActions
    {
        std::array<torq::TextButton*, 6> btns { &autoFixButton, &saveButton, &deleteButton, &importButton, &exportButton, &resetButton };
        std::array<int, 6> widths { 74, 60, 58, 68, 68, 54 };
        int x = m.topActions.getX(), y = m.topActions.getY();
        const int right = m.topActions.getRight();
        for (size_t i = 0; i < btns.size(); ++i)
        {
            if (x > m.topActions.getX() && x + widths[i] > right)
            {
                x = m.topActions.getX();
                y += 30;
            }
            btns[i]->setBounds (x, y, widths[i], 24);
            x += widths[i] + 5;
        }
    }

    wordmarkToggle.setBounds (m.wordmarkRow);

    auto qr = m.quickRow;
    baseLabel.setBounds (qr.removeFromLeft (96));
    baseBox.setBounds (qr.removeFromLeft (torq::jmin (200, qr.getWidth())));

    if (editingToken.has_value())
        picker->setBounds (m.pickerArea);

    auto advRow = m.advancedToggleRow;
    advancedToggleButton.setBounds (advRow.removeFromLeft (torq::jmin (260, advRow.getWidth() - 116)));
    advRow.removeFromLeft (8);
    clearOverridesButton.setBounds (advRow.removeFromLeft (torq::jmin (116, advRow.getWidth())));

    rebuildHits();

    const int wanted = preferredHeightForWidth (getWidth());
    if (wanted != lastReportedHeight && getWidth() > 100)
    {
        lastReportedHeight = wanted;
        torq::MessageManager::callAsync ([safe = torq::Component::SafePointer<PaletteEditor> (this), wanted]
        {
            if (safe == nullptr)
                return;
            safe->setSize (safe->getWidth(), wanted);
            if (safe->cb.onHeightChanged != nullptr)
                safe->cb.onHeightChanged();
        });
    }
}

void PaletteEditor::lookAndFeelChanged()
{
    repaint();
}

void PaletteEditor::paint (torq::Graphics& g)
{
    const auto m = computeLayout (getWidth());
    const auto pal = Theme::make (spec);
    const bool light = pal.light;

    // 1. WCAG status pill (clickable)
    {
        bool allPass = true;
        for (const auto& c : lastAudit)
            if (! c.pass())
                allPass = false;

        const auto pillCol = allPass ? Theme::good : Theme::warn;
        const auto pr = m.auditPill.toFloat().reduced (0.5f);
        g.setColour (pillCol.withAlpha (light ? 0.14f : 0.18f));
        g.fillRoundedRectangle (pr, 12.0f);
        g.setColour (pillCol.withAlpha (0.75f));
        g.drawRoundedRectangle (pr, 12.0f, 1.0f);
        g.setColour (pillCol);
        g.fillEllipse (pr.getX() + 8.0f, pr.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setColour (Theme::textStrong);
        g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
        g.drawText (getAuditSummaryText(), m.auditPill.withTrimmedLeft (18), torq::Justification::centredLeft, true);
    }

    // 2. Section header helper
    auto drawHeader = [&] (torq::Rectangle<int> area, const torq::String& title, const torq::String& hint = {})
    {
        g.setColour (Theme::textStrong);
        g.setFont (torq::FontOptions (12.5f, torq::Font::bold));
        g.drawText (title, area, torq::Justification::centredLeft, true);
        if (hint.isNotEmpty() && area.getWidth() > 260)
        {
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.0f));
            g.drawText (hint, area, torq::Justification::centredRight, true);
        }
    };

    drawHeader (m.presetHeader, "Studio Palettes", torq::String (static_cast<int> (Theme::presets().size())) + " built-in"
                                    + (userPalettes.empty() ? torq::String() : (" + " + torq::String (static_cast<int> (userPalettes.size())) + " saved")));

    // 3. Draw Studio Palette + User Palette Swatch Cards
    const auto& builtIns = Theme::presets();
    for (size_t hi = 0; hi < hits.size(); ++hi)
    {
        const auto& h = hits[hi];
        const bool isHov = static_cast<int> (hi) == hoveredHit;

        if (h.kind == 0 || h.kind == 1)
        {
            Theme::CustomSpec cardSpec;
            torq::String title, tag;
            bool selected = false;
            if (h.kind == 0)
            {
                const auto& pr = builtIns[static_cast<size_t> (h.index)];
                cardSpec = Theme::CustomSpec::fromPreset (pr);
                title = pr.name;
                tag = pr.tag;
                selected = (! spec.hasOverrides() && spec.presetId.equalsIgnoreCase (pr.id));
            }
            else
            {
                cardSpec = userPalettes[static_cast<size_t> (h.index)];
                title = cardSpec.name;
                tag = "User";
                selected = (spec.presetId.isEmpty() && spec.name.equalsIgnoreCase (cardSpec.name));
            }

            const auto cp = Theme::make (cardSpec);
            const auto r = h.bounds.toFloat().reduced (0.5f);
            g.setColour (cp.base);
            g.fillRoundedRectangle (r, 6.0f);

            // Mini console strip
            auto inner = h.bounds.reduced (5, 4);
            auto mini = inner.removeFromTop (24).toFloat();
            g.setColour (cp.canvas);
            g.fillRoundedRectangle (mini, 3.0f);
            g.setColour (cp.surface);
            g.fillRoundedRectangle (mini.withHeight (7.0f), 2.5f);
            g.setColour (cp.accent);
            g.fillRoundedRectangle (mini.getX() + 3.0f, mini.getY() + 2.0f, 14.0f, 3.0f, 1.5f);
            drawMiniWave (g, mini.withTrimmedTop (8.0f).reduced (4.0f, 1.0f), cp.waveform, static_cast<float> (h.index + 1) * 1.1f);
            g.setColour (cp.cursor);
            g.fillRect (mini.getX() + mini.getWidth() * 0.62f, mini.getY() + 7.0f, 1.5f, mini.getHeight() - 8.0f);
            g.setColour (cp.line);
            g.drawRoundedRectangle (mini, 3.0f, 0.8f);

            inner.removeFromTop (3);
            auto nameRow = inner.removeFromTop (15);
            g.setColour (cp.textStrong);
            g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
            g.drawText (title, nameRow.withTrimmedRight (36), torq::Justification::centredLeft, true);

            if (tag.isNotEmpty())
            {
                auto tagBox = nameRow.removeFromRight (34).toFloat();
                g.setColour (cp.accentDeep);
                g.fillRoundedRectangle (tagBox, 3.0f);
                g.setColour (cp.textStrong);
                g.setFont (torq::FontOptions (9.5f, torq::Font::bold));
                g.drawText (tag, tagBox.toNearestInt(), torq::Justification::centred, true);
            }

            // 4 swatch dots along bottom
            inner.removeFromTop (2);
            const std::array<torq::Colour, 4> dots { cp.surface, cp.accent, cp.waveform, cp.cursor };
            int dx = inner.getX();
            for (const auto dc : dots)
            {
                g.setColour (dc);
                g.fillEllipse (static_cast<float> (dx), static_cast<float> (inner.getY() + 2), 8.0f, 8.0f);
                g.setColour (cp.lineStrong);
                g.drawEllipse (static_cast<float> (dx), static_cast<float> (inner.getY() + 2), 8.0f, 8.0f, 0.7f);
                dx += 11;
            }

            g.setColour (selected ? Theme::accent : (isHov ? Theme::textStrong.withAlpha (0.7f) : cp.lineStrong));
            g.drawRoundedRectangle (r, 6.0f, selected ? 2.0f : 1.0f);
        }
        else if (h.kind == 2)
        {
            const auto accCol = Theme::make (spec.baseTheme, h.id).accent;
            const bool active = ! spec.hasOverride (Theme::Token::accent) && spec.accentName == h.id;
            const auto r = h.bounds.toFloat().reduced (0.5f);
            g.setColour (active ? Theme::accentDeep : (isHov ? Theme::hover : Theme::raised));
            g.fillRoundedRectangle (r, 13.0f);
            g.setColour (active ? accCol : Theme::lineStrong);
            g.drawRoundedRectangle (r, 13.0f, active ? 1.5f : 1.0f);
            g.setColour (accCol);
            g.fillEllipse (r.getX() + 7.0f, r.getCentreY() - 4.5f, 9.0f, 9.0f);
            g.setColour (active ? Theme::textStrong : Theme::text);
            g.setFont (torq::FontOptions (11.5f, active ? torq::Font::bold : torq::Font::plain));
            g.drawText (h.id, h.bounds.withTrimmedLeft (20), torq::Justification::centredLeft, true);
        }
        else if (h.kind == 3)
        {
            const auto wfCol = Theme::make (spec.baseTheme, spec.accentName, h.id).waveform;
            const bool active = ! spec.hasOverride (Theme::Token::waveform) && spec.waveformName == h.id;
            const auto r = h.bounds.toFloat().reduced (0.5f);
            const auto disp = h.id == "Theme" ? torq::String ("Theme's Own") : h.id;
            g.setColour (active ? Theme::accentDeep : (isHov ? Theme::hover : Theme::raised));
            g.fillRoundedRectangle (r, 13.0f);
            g.setColour (active ? Theme::accent : Theme::lineStrong);
            g.drawRoundedRectangle (r, 13.0f, active ? 1.5f : 1.0f);
            g.setColour (wfCol);
            g.fillEllipse (r.getX() + 7.0f, r.getCentreY() - 4.5f, 9.0f, 9.0f);
            g.setColour (active ? Theme::textStrong : Theme::text);
            g.setFont (torq::FontOptions (11.5f, active ? torq::Font::bold : torq::Font::plain));
            g.drawText (disp, h.bounds.withTrimmedLeft (20), torq::Justification::centredLeft, true);
        }
        else if (h.kind == 4)
        {
            const auto tok = static_cast<Theme::Token> (h.index);
            const auto col = Theme::getToken (pal, tok);
            const bool ov = spec.hasOverride (tok);
            const bool active = editingToken.has_value() && *editingToken == tok;
            const auto r = h.bounds.toFloat().reduced (0.5f);
            g.setColour (active ? Theme::accentDeep : (isHov ? Theme::hover : Theme::inset));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (active ? Theme::accent : (ov ? Theme::accent.withAlpha (0.65f) : Theme::lineStrong));
            g.drawRoundedRectangle (r, 5.0f, active ? 1.5f : 1.0f);

            const auto chip = torq::Rectangle<float> (r.getX() + 6.0f, r.getY() + 8.0f, 18.0f, r.getHeight() - 16.0f);
            g.setColour (col);
            g.fillRoundedRectangle (chip, 3.0f);
            g.setColour (Theme::lineStrong);
            g.drawRoundedRectangle (chip, 3.0f, 0.8f);

            auto tr = h.bounds.withTrimmedLeft (29).withTrimmedRight (ov ? 18 : 4);
            g.setColour (Theme::textStrong);
            g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
            g.drawText (simpleTokenTitle (tok), tr.removeFromTop (22), torq::Justification::bottomLeft, true);
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.5f));
            g.drawText (Theme::formatHex (col), tr, torq::Justification::topLeft, true);

            if (ov)
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (11.0f, torq::Font::bold));
                g.drawText ("x", h.bounds.getRight() - 18, h.bounds.getY() + 2, 16, 16, torq::Justification::centred);
            }
        }
        else if (h.kind == 5)
        {
            const auto tok = static_cast<Theme::Token> (h.index);
            const auto col = Theme::getToken (pal, tok);
            const bool ov = spec.hasOverride (tok);
            const bool active = editingToken.has_value() && *editingToken == tok;
            const auto r = h.bounds.toFloat().reduced (0.5f);
            g.setColour (active ? Theme::accentDeep : (isHov ? Theme::hover : Theme::inset));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (active ? Theme::accent : (ov ? Theme::accent.withAlpha (0.60f) : Theme::line));
            g.drawRoundedRectangle (r, 4.0f, active ? 1.5f : 1.0f);

            const auto chip = torq::Rectangle<float> (r.getX() + 5.0f, r.getCentreY() - 8.0f, 16.0f, 16.0f);
            g.setColour (Theme::surface);
            g.fillRoundedRectangle (chip, 3.0f);
            g.setColour (col);
            g.fillRoundedRectangle (chip.reduced (1.0f), 2.5f);
            g.setColour (Theme::lineStrong);
            g.drawRoundedRectangle (chip, 3.0f, 0.7f);

            auto tr = h.bounds.withTrimmedLeft (26).withTrimmedRight (ov ? 18 : 4);
            g.setColour (ov ? Theme::textStrong : Theme::text);
            g.setFont (torq::FontOptions (11.0f, ov ? torq::Font::bold : torq::Font::plain));
            g.drawText (Theme::tokenLabel (tok), tr.removeFromTop (16), torq::Justification::bottomLeft, true);
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (10.0f));
            g.drawText (Theme::formatHex (col, tok == Theme::Token::selection && col.getAlpha() < 255), tr, torq::Justification::topLeft, true);

            if (ov)
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
                g.drawText ("x", h.bounds.getRight() - 18, h.bounds.getY() + 7, 16, 18, torq::Justification::centred);
            }
        }
    }

    drawHeader (m.accentLabel, "Accent Colour (9 WCAG-Verified)");
    drawHeader (m.waveformLabel, "Waveform Colour");
    drawHeader (m.customHeader, "Custom Roles (Click Any Swatch to Pick HSV / Hex)", "Base auto-derives full 7-step ramp");

    // 4. Advanced group labels
    if (advancedOpen && ! m.advancedArea.isEmpty())
    {
        const int advCols = m.advancedArea.getWidth() >= 560 ? 3 : 2;
        constexpr int cellH = 32;
        int gy = m.advancedArea.getY();
        torq::String lastGroup;
        int col = 0;
        for (int i = 0; i < Theme::tokenCount; ++i)
        {
            const torq::String grp (Theme::tokenGroup (static_cast<Theme::Token> (i)));
            if (grp != lastGroup)
            {
                if (lastGroup.isNotEmpty())
                {
                    if (col > 0) gy += cellH + 4;
                    gy += 8;
                }
                g.setColour (Theme::accentLight);
                g.setFont (torq::FontOptions (11.0f, torq::Font::bold));
                g.drawText (grp.toUpperCase(), m.advancedArea.getX(), gy, m.advancedArea.getWidth(), 16, torq::Justification::centredLeft);
                gy += 18;
                lastGroup = grp;
                col = 0;
            }
            ++col;
            if (col >= advCols)
            {
                col = 0;
                gy += cellH + 4;
            }
        }
    }

    // 5. Live Mini Console Preview Strip
    drawHeader (m.previewHeader, "Live Console Preview", spec.wordmarkFollowsAccent ? "Wordmark: Follows Accent" : "Wordmark: Brand Orange");
    {
        const auto pr = m.previewArea.toFloat().reduced (0.5f);
        g.setColour (pal.base);
        g.fillRoundedRectangle (pr, 6.0f);
        g.setColour (pal.lineStrong);
        g.drawRoundedRectangle (pr, 6.0f, 1.0f);

        auto inner = m.previewArea.reduced (8, 8);
        // Wordmark preview
        const auto wmCol = spec.wordmarkFollowsAccent ? pal.accent : (pal.light ? torq::Colour (0xffd9480f) : torq::Colour (0xffff5c1f));
        auto wmArea = inner.removeFromLeft (92);
        g.setFont (torq::FontOptions (13.0f, torq::Font::bold));
        g.setColour (pal.textStrong);
        g.drawText ("TORQ", wmArea.withWidth (42), torq::Justification::centredLeft);
        g.setColour (wmCol);
        g.drawText ("WAVE", wmArea.withTrimmedLeft (40), torq::Justification::centredLeft);
        g.fillRoundedRectangle (static_cast<float> (wmArea.getX()), static_cast<float> (wmArea.getBottom() - 4), 78.0f, 2.0f, 1.0f);

        inner.removeFromLeft (8);
        // Primary button + Active toggle + OLED clock
        auto cta = inner.removeFromLeft (72).reduced (0, 6).toFloat();
        g.setColour (pal.accent);
        g.fillRoundedRectangle (cta, 4.0f);
        g.setColour (torq::Colours::white);
        g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
        g.drawText ("Apply", cta.toNearestInt(), torq::Justification::centred);

        inner.removeFromLeft (6);
        auto tog = inner.removeFromLeft (56).reduced (0, 6).toFloat();
        g.setColour (pal.accentDeep);
        g.fillRoundedRectangle (tog, 4.0f);
        g.setColour (pal.accent);
        g.drawRoundedRectangle (tog, 4.0f, 1.0f);
        g.setColour (pal.textStrong);
        g.drawText ("Solo", tog.toNearestInt(), torq::Justification::centred);

        inner.removeFromLeft (6);
        if (inner.getWidth() >= 120)
        {
            auto clk = inner.removeFromLeft (76).reduced (0, 6).toFloat();
            g.setColour (pal.inset);
            g.fillRoundedRectangle (clk, 4.0f);
            g.setColour (pal.line);
            g.drawRoundedRectangle (clk, 4.0f, 1.0f);
            g.setColour (pal.accentLight);
            g.setFont (torq::FontOptions (11.5f, torq::Font::bold));
            g.drawText ("01:14.28", clk.toNearestInt(), torq::Justification::centred);
            inner.removeFromLeft (6);
        }

        // Mini fader cap + meter + waveform canvas
        if (inner.getWidth() >= 60)
        {
            auto fader = inner.removeFromLeft (24).reduced (2, 2).toFloat();
            g.setColour (pal.inset);
            g.fillRoundedRectangle (fader.getCentreX() - 2.0f, fader.getY(), 4.0f, fader.getHeight(), 2.0f);
            auto cap = torq::Rectangle<float> (fader.getX(), fader.getCentreY() - 6.0f, fader.getWidth(), 12.0f);
            g.setColour (pal.raised);
            g.fillRoundedRectangle (cap, 2.5f);
            g.setColour (pal.lineStrong);
            g.drawRoundedRectangle (cap, 2.5f, 1.0f);
            g.setColour (pal.accent);
            g.fillRoundedRectangle (cap.getX() + 3.0f, cap.getCentreY() - 0.8f, cap.getWidth() - 6.0f, 1.6f, 0.8f);

            inner.removeFromLeft (6);
            auto meter = inner.removeFromLeft (10).reduced (0, 2).toFloat();
            g.setColour (pal.inset);
            g.fillRoundedRectangle (meter, 2.0f);
            g.setColour (pal.meterLow);
            g.fillRect (meter.withTrimmedTop (meter.getHeight() * 0.35f));
            g.setColour (pal.meterMid);
            g.fillRect (meter.withY (meter.getY() + meter.getHeight() * 0.18f).withHeight (meter.getHeight() * 0.18f));
            g.setColour (pal.meterHigh);
            g.fillRect (meter.withHeight (meter.getHeight() * 0.16f));

            inner.removeFromLeft (8);
            if (inner.getWidth() >= 48)
            {
                auto wf = inner.toFloat();
                g.setColour (pal.canvas);
                g.fillRoundedRectangle (wf, 4.0f);
                g.setColour (pal.selection);
                g.fillRect (wf.getX() + wf.getWidth() * 0.25f, wf.getY() + 1.0f, wf.getWidth() * 0.32f, wf.getHeight() - 2.0f);
                drawMiniWave (g, wf.reduced (4.0f, 3.0f), pal.waveform, 2.4f);
                g.setColour (pal.cursor);
                g.fillRect (wf.getX() + wf.getWidth() * 0.44f, wf.getY() + 1.0f, 2.0f, wf.getHeight() - 2.0f);
                g.setColour (pal.line);
                g.drawRoundedRectangle (wf, 4.0f, 1.0f);
            }
        }
    }

    // 6. WCAG Contrast Audit Breakdown
    if (! m.auditListArea.isEmpty())
    {
        const auto ar = m.auditListArea.toFloat().reduced (0.5f);
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (ar, 5.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (ar, 5.0f, 1.0f);

        auto box = m.auditListArea.reduced (8, 6);
        const int aCols = box.getWidth() >= 500 ? 2 : 1;
        const int cw = (box.getWidth() - (aCols - 1) * 14) / aCols;
        for (int i = 0; i < static_cast<int> (lastAudit.size()); ++i)
        {
            const auto& item = lastAudit[static_cast<size_t> (i)];
            const int col = i % aCols, row = i / aCols;
            const torq::Rectangle<int> cell (box.getX() + col * (cw + 14), box.getY() + row * 20, cw, 18);
            g.setColour (Theme::dimText);
            g.setFont (torq::FontOptions (11.0f));
            g.drawText (item.label, cell.withTrimmedRight (88), torq::Justification::centredLeft, true);

            g.setColour (item.pass() ? Theme::good : Theme::danger);
            g.setFont (torq::FontOptions (11.0f, torq::Font::bold));
            const auto ratioStr = torq::String (item.ratio, 1) + ":1 (min " + torq::String (item.required, 1) + ")";
            g.drawText (ratioStr, cell.withTrimmedLeft (cell.getWidth() - 92), torq::Justification::centredRight, true);
        }
    }
}

void PaletteEditor::mouseMove (const torq::MouseEvent& e)
{
    int nextHover = -1;
    const auto p = e.getPosition();
    for (int i = 0; i < static_cast<int> (hits.size()); ++i)
    {
        if (hits[static_cast<size_t> (i)].bounds.contains (p))
        {
            nextHover = i;
            break;
        }
    }
    if (nextHover != hoveredHit)
    {
        hoveredHit = nextHover;
        setMouseCursor (hoveredHit >= 0 ? torq::MouseCursor::PointingHandCursor : torq::MouseCursor::NormalCursor);
        repaint();
    }
}

void PaletteEditor::mouseExit (const torq::MouseEvent&)
{
    if (hoveredHit != -1)
    {
        hoveredHit = -1;
        setMouseCursor (torq::MouseCursor::NormalCursor);
        repaint();
    }
}

void PaletteEditor::mouseDown (const torq::MouseEvent& e)
{
    const auto p = e.getPosition();
    for (const auto& h : hits)
    {
        if (! h.bounds.contains (p))
            continue;

        if (h.kind == 7)
        {
            auditOpen = ! auditOpen;
            updateHeightIfNeeded();
            resized();
            repaint();
            return;
        }
        if (h.kind == 6)
        {
            auto next = spec;
            next.clearOverride (static_cast<Theme::Token> (h.index));
            commitSpec (next);
            return;
        }
        if (h.kind == 0)
        {
            if (const auto pr = Theme::findPreset (h.id); pr.has_value())
            {
                auto next = Theme::CustomSpec::fromPreset (*pr);
                next.wordmarkFollowsAccent = spec.wordmarkFollowsAccent;
                commitSpec (next);
            }
            return;
        }
        if (h.kind == 1 && torq::isPositiveAndBelow (h.index, static_cast<int> (userPalettes.size())))
        {
            commitSpec (userPalettes[static_cast<size_t> (h.index)]);
            return;
        }
        if (h.kind == 2)
        {
            auto next = spec;
            next.accentName = h.id;
            next.presetId = {};
            next.clearOverride (Theme::Token::accent);
            commitSpec (next);
            return;
        }
        if (h.kind == 3)
        {
            auto next = spec;
            next.waveformName = h.id;
            next.presetId = {};
            next.clearOverride (Theme::Token::waveform);
            commitSpec (next);
            return;
        }
        if (h.kind == 4 || h.kind == 5)
        {
            const auto tok = static_cast<Theme::Token> (h.index);
            if (e.mods.isRightButtonDown())
            {
                auto next = spec;
                next.clearOverride (tok);
                commitSpec (next);
                return;
            }
            if (editingToken.has_value() && *editingToken == tok)
                closeTokenPicker();
            else
                openTokenPicker (tok);
            return;
        }
    }
}

void PaletteEditor::promptSavePalette()
{
    if (cb.getUserPalettesFolder == nullptr)
        return;

    auto* box = new torq::AlertWindow ("Save Custom Palette", "Give this palette a name (saved as a local .tqtheme file):", torq::MessageBoxIconType::NoIcon);
    const auto suggested = (spec.presetId.isEmpty() && spec.name.isNotEmpty()) ? spec.name : torq::String ("My Console");
    box->addTextEditor ("name", suggested, "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([safe = torq::Component::SafePointer<PaletteEditor> (this), box] (int result)
    {
        if (result != 1 || safe == nullptr)
            return;

        auto next = safe->spec;
        next.name = box->getTextEditorContents ("name").trim();
        next.presetId = {};
        torq::String err;
        if (! Theme::saveUserPalette (safe->cb.getUserPalettesFolder(), next, &err))
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Couldn't save palette", err);
            return;
        }

        safe->reloadUserPalettes();
        safe->commitSpec (next);
        if (safe->cb.onUserPalettesChanged != nullptr)
            safe->cb.onUserPalettesChanged();
    }), true);
}

void PaletteEditor::deleteCurrentUserPalette()
{
    if (cb.getUserPalettesFolder == nullptr || ! isCurrentUserPalette())
        return;

    if (Theme::deleteUserPalette (cb.getUserPalettesFolder(), spec.name))
    {
        reloadUserPalettes();
        auto next = spec;
        next.name = next.baseTheme + " " + next.accentName;
        commitSpec (next);
        if (cb.onUserPalettesChanged != nullptr)
            cb.onUserPalettesChanged();
    }
}

void PaletteEditor::importPaletteFile()
{
    const auto startDir = cb.getUserPalettesFolder != nullptr ? cb.getUserPalettesFolder() : torq::File();
    fileChooser = std::make_unique<torq::FileChooser> ("Import Torqwave Palette (.tqtheme)", startDir, "*.tqtheme;*.json");
    fileChooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles,
                              [safe = torq::Component::SafePointer<PaletteEditor> (this)] (const torq::FileChooser& fc)
    {
        if (safe == nullptr)
            return;

        const auto file = fc.getResult();
        if (file == torq::File() || ! file.existsAsFile() || isSymlinkFile (file))
            return;

        if (file.getSize() > 256 * 1024)
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Import failed", "Palette file exceeds the 256 KB limit.");
            return;
        }

        torq::String err;
        const auto parsed = Theme::fromJson (file.loadFileAsString(), &err);
        if (! parsed.has_value())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Import failed", err);
            return;
        }

        auto imported = *parsed;
        imported.presetId = {};
        if (safe->cb.getUserPalettesFolder != nullptr)
        {
            if (Theme::findPreset (imported.name).has_value())
                imported.name = imported.name + " (Imported)";
            Theme::saveUserPalette (safe->cb.getUserPalettesFolder(), imported);
            safe->reloadUserPalettes();
            if (safe->cb.onUserPalettesChanged != nullptr)
                safe->cb.onUserPalettesChanged();
        }
        safe->commitSpec (imported);
    });
}

void PaletteEditor::exportPaletteFile()
{
    const auto folder = cb.getUserPalettesFolder != nullptr ? cb.getUserPalettesFolder() : torq::File::getSpecialLocation (torq::File::userDocumentsDirectory);
    const auto defaultName = torq::File::createLegalFileName (spec.name.isNotEmpty() ? spec.name : torq::String ("torqwave-palette")) + ".tqtheme";
    fileChooser = std::make_unique<torq::FileChooser> ("Export Torqwave Palette (.tqtheme)", folder.getChildFile (defaultName), "*.tqtheme");
    fileChooser->launchAsync (torq::FileBrowserComponent::saveMode | torq::FileBrowserComponent::canSelectFiles | torq::FileBrowserComponent::warnAboutOverwriting,
                              [safe = torq::Component::SafePointer<PaletteEditor> (this)] (const torq::FileChooser& fc)
    {
        if (safe == nullptr)
            return;

        auto file = fc.getResult();
        if (file == torq::File())
            return;

        if (! file.hasFileExtension (".tqtheme"))
            file = file.withFileExtension (".tqtheme");

        if (isSymlinkFile (file))
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Export refused", "Refusing to overwrite a symbolic link.");
            return;
        }

        if (! file.replaceWithText (Theme::toJson (safe->spec, false)))
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Export failed", "Could not write " + file.getFileName());
    });
}
