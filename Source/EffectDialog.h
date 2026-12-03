#pragma once

#include <torq/TorqHeader.h>
#include "EffectPresets.h"

/** The dialog every built-in effect is set up in: a slider with its value for each number (the
    mouse wheel or the arrow keys step it, Shift by a tenth of the step; double-click sets it back
    to where it started), a menu for each choice (the wheel steps it too), the effect's presets,
    Preview and Bypass switches, and Apply and Cancel. Space starts and stops the preview, except
    while a value is being typed.

    It doesn't apply or preview anything itself: it says when the settings change, when they have
    stayed put for settleMs, and when the switches or buttons are used. */
class EffectDialog final : public torq::Component,
                           private torq::Timer
{
public:
    static constexpr int settleMs = 250;

    struct Field
    {
        torq::String id, label;
        double value = 0.0;
        int decimals = 0;
        torq::StringArray choices {};        // a menu, its value the choice's index
        double min = 0.0, max = 0.0;         // a number's range
        double step = 0.0;                   // a wheel notch or arrow key; 0: one in the last decimal shown

        // A text field instead (digits to dial, a time as 1:30): not among the values or presets.
        bool isText = false;
        torq::String text {}, allowed {};    // allowed: the characters it takes (Space never: it starts the preview)
        int maxLength = 0;

        static Field textField (torq::String id, torq::String label, torq::String text, torq::String allowed, int maxLength);
    };

    using Values = EffectPresets::Values;

    struct Options
    {
        torq::String message;                // above the settings; empty for none
        std::vector<Field> fields;
        torq::String presetKey;              // empty: no presets
        bool canPreview = true;
        torq::String applyText = "Apply";
        torq::String extraText {};           // a button at the left of Apply and Cancel ("Instrument Window..."); empty for none
        // Optional live visualizer (noise print, compressor knee, EQ curve) painted in a display well above the parameters.
        std::function<void (torq::Graphics&, torq::Rectangle<float>, const Values&, bool bypassed)> drawPreview {};
    };

    explicit EffectDialog (Options);
    ~EffectDialog() override;

    /** Each field's value: a number as shown (rounded to its decimals), a choice's index (text fields aren't among them). */
    Values getValues() const;

    /** A text field's text, trimmed. */
    torq::String getText (const torq::String& id) const;

    /** Every text field's text, trimmed, by its ID. */
    std::map<torq::String, torq::String> getTexts() const;

    /** Sets the fields named (others are left), as a preset does, then calls onChange. */
    void setValues (const Values&);

    bool isPreviewOn() const;
    void setPreviewOn (bool on, torq::NotificationType = torq::sendNotification);
    bool isBypassed() const;
    void setBypassed (bool, torq::NotificationType = torq::sendNotification);

    /** A line beside the switches: what the preview is doing ("Processing..."), or why it can't. */
    void setStatus (const torq::String&);
    torq::String getStatus() const;

    std::function<void (const Values&)> onChange;    // a field changed (each step of a drag too)
    std::function<void (const Values&)> onSettled;   // no change for settleMs since the last one
    std::function<void (bool)> onPreview, onBypass;
    std::function<void (const Values&)> onApply;     // Apply or Return; then the dialog closes
    std::function<void()> onClose;                   // closed any way, after onApply when applied
    std::function<void (const Values&)> onExtra;     // the extra button (Options::extraText) clicked

    /** As if a setting had changed: onChange now, and onSettled once nothing changes for settleMs.
        For a change made elsewhere that the preview should follow (an instrument's own window). */
    void nudge();

    /** Opens it in a modal window of its own over `parent`; the window owns it. */
    static void show (std::unique_ptr<EffectDialog>, const torq::String& title, torq::Component* parent);

    /** Closes its window (as Cancel does, unless after Apply). */
    void close();

    /** The slider, menu or text field of a field, for tests. */
    torq::Slider* getSlider (const torq::String& id) const;
    torq::ComboBox* getMenu (const torq::String& id) const;
    torq::TextEditor* getTextField (const torq::String& id) const;

    void resized() override;
    void paint (torq::Graphics&) override;
    bool keyPressed (const torq::KeyPress&) override;

    /** How far a wheel move or arrow key moves a number: notches (a mouse wheel's click is one;
        a trackpad gives fractions) times its step, a tenth of it with Shift; kept in range. */
    static double nudged (const Field&, double value, double notches, bool fine);

    class Number;

private:
    struct Row;

    void changed();
    void timerCallback() override;
    void apply();

    Options options;
    std::vector<std::unique_ptr<Row>> rows;
    torq::Label message;
    std::unique_ptr<EffectPresets::Bar> presets;
    torq::ToggleButton preview { "Preview" }, bypass { "Bypass" };
    torq::Label status;
    torq::TextButton applyButton, cancelButton { "Cancel" }, extraButton;
    torq::Rectangle<int> helperBarBounds, previewWellBounds, paramCardBounds, spaceBadgeBounds;
    int footerDividerY = -1;
    std::vector<int> rowDividerYs;
    bool hasSliders = false;
    bool closing = false;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EffectDialog)
};
