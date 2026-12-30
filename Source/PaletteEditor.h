#pragma once

#include "Theme.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** Interactive Color Palette Configurator embedded in Settings > Look (Option C):
    - 12 curated WCAG-verified studio palettes plus user-saved .tqtheme palettes
    - Base theme selector (10), 9 WCAG-verified accent pills, 7 waveform modes (incl. Match Accent)
    - Simple 5-role customizer (Accent, Surface Base, Canvas, Waveform, Playhead) with automatic
      luminance ramp derivation
    - Collapsible Advanced drawer exposing all 28 Theme::Palette tokens individually
    - Embedded HSV + #RRGGBB hex colour picker (mouse and iPadOS touch)
    - Live mini console preview, Theme::audit() WCAG readout, Auto-Fix Contrast, and offline
      .tqtheme JSON save/delete/import/export. */
class PaletteEditor final : public torq::Component
{
public:
    struct Callbacks
    {
        std::function<Theme::CustomSpec()> getSpec;
        std::function<void (const Theme::CustomSpec&)> applySpec;
        std::function<torq::File()> getUserPalettesFolder;
        std::function<void()> onUserPalettesChanged;
        std::function<void()> onHeightChanged;
    };

    explicit PaletteEditor (Callbacks callbacks);
    ~PaletteEditor() override;

    /** Re-reads the active spec and user palettes from callbacks and repaints. */
    void refresh();

    /** Computes the vertical height needed at the given width (adapts as picker / Advanced drawer toggle). */
    int preferredHeightForWidth (int width) const;

    void paint (torq::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void mouseMove (const torq::MouseEvent&) override;
    void mouseExit (const torq::MouseEvent&) override;
    void mouseDown (const torq::MouseEvent&) override;

    // Helpers for automated GUI / ThemeTests coverage.
    void setAdvancedOpen (bool open);
    bool isAdvancedOpen() const noexcept              { return advancedOpen; }
    void openTokenPicker (Theme::Token token);
    void closeTokenPicker();
    std::optional<Theme::Token> getEditingToken() const noexcept { return editingToken; }
    bool setPickerHex (const torq::String& hex);
    void triggerAutoFix();
    torq::String getAuditSummaryText() const;

private:
    class HsvPicker;

    struct SwatchHit
    {
        torq::Rectangle<int> bounds;
        int kind = 0;         // 0=preset, 1=userPalette, 2=accent, 3=waveform, 4=simpleToken, 5=advancedToken, 6=clearToken, 7=auditPill
        int index = 0;
        torq::String id;
    };

    struct LayoutMetrics
    {
        torq::Rectangle<int> topActions;
        torq::Rectangle<int> auditPill;
        torq::Rectangle<int> wordmarkRow;
        torq::Rectangle<int> presetHeader;
        torq::Rectangle<int> presetArea;
        torq::Rectangle<int> quickRow;
        torq::Rectangle<int> accentLabel;
        torq::Rectangle<int> accentArea;
        torq::Rectangle<int> waveformLabel;
        torq::Rectangle<int> waveformArea;
        torq::Rectangle<int> customHeader;
        torq::Rectangle<int> simpleTokensArea;
        torq::Rectangle<int> pickerArea;
        torq::Rectangle<int> advancedToggleRow;
        torq::Rectangle<int> advancedArea;
        torq::Rectangle<int> previewHeader;
        torq::Rectangle<int> previewArea;
        torq::Rectangle<int> auditListArea;
        int totalHeight = 520;
    };

    LayoutMetrics computeLayout (int width) const;
    void rebuildHits();
    void reloadUserPalettes();
    void commitSpec (const Theme::CustomSpec& next, bool syncPicker = true);
    void updateButtonStates();
    void updateHeightIfNeeded();
    void promptSavePalette();
    void deleteCurrentUserPalette();
    void importPaletteFile();
    void exportPaletteFile();
    bool isCurrentUserPalette() const;

    Callbacks cb;
    Theme::CustomSpec spec;
    std::vector<Theme::CustomSpec> userPalettes;
    std::vector<Theme::ContrastCheck> lastAudit;
    std::vector<SwatchHit> hits;

    bool advancedOpen = false;
    bool auditOpen = false;
    std::optional<Theme::Token> editingToken;
    int hoveredHit = -1;
    int lastReportedHeight = 0;

    torq::TextButton autoFixButton { "Auto-Fix" };
    torq::TextButton saveButton { "Save..." };
    torq::TextButton deleteButton { "Delete" };
    torq::TextButton importButton { "Import..." };
    torq::TextButton exportButton { "Export..." };
    torq::TextButton resetButton { "Reset" };
    torq::ToggleButton wordmarkToggle { "Wordmark follows chosen accent (TORQ + WAVE)" };
    torq::Label baseLabel { {}, "Base surface" };
    torq::ComboBox baseBox;
    torq::TextButton advancedToggleButton { "Advanced: All 28 Tokens" };
    torq::TextButton clearOverridesButton { "Clear Overrides" };

    std::unique_ptr<HsvPicker> picker;
    std::unique_ptr<torq::FileChooser> fileChooser;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PaletteEditor)
};
