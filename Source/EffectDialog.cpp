#include "EffectDialog.h"
#include "SoundControls.h"
#include "Theme.h"

namespace
{
    constexpr int width = 560, margin = 16, rowHeight = 30, rowGap = 7, labelWidth = 194, gap = 10;
    constexpr int cardHeaderHeight = 24, cardPadX = 12, cardPadY = 7, previewWellHeight = 64;
    constexpr int helperBarWidth = 3, helperBarGap = 8;

    double stepOf (const EffectDialog::Field& f)
    {
        return f.step > 0.0 ? f.step : std::pow (10.0, -f.decimals);
    }

    double rounded (double value, int decimals)
    {
        const auto scale = std::pow (10.0, decimals);
        return std::round (value * scale) / scale;
    }

    /** Wheel notches from a wheel move: a mouse wheel's click is one, a trackpad's fractions add up. */
    double notchesOf (const torq::MouseWheelDetails& wheel, double& leftOver)
    {
        auto delta = std::abs (wheel.deltaY) >= std::abs (wheel.deltaX) ? wheel.deltaY : -wheel.deltaX;

        if (wheel.isReversed)
            delta = -delta;

        if (! wheel.isSmooth)
            return delta > 0.0f ? 1.0 : (delta < 0.0f ? -1.0 : 0.0);

        leftOver += delta / 0.08;   // a trackpad gives about 0.01 to 0.1 a move
        const auto whole = std::trunc (leftOver);
        leftOver -= whole;
        return whole;
    }
}

//==============================================================================
/** A number: a slider with its value beside it. */
class EffectDialog::Number final : public torq::Slider
{
public:
    explicit Number (const Field& f) : field (f)
    {
        setSliderStyle (torq::Slider::LinearHorizontal);
        setTextBoxStyle (torq::Slider::TextBoxRight, false, 90, rowHeight - 6);
        setRange (f.min, f.max, 0.0);

        // Wide ranges of positive values (frequencies, times) spread evenly in ratio rather than in steps.
        if (f.min > 0.0 && f.max / f.min >= 100.0)
            setSkewFactorFromMidPoint (std::sqrt (f.min * f.max));

        setNumDecimalPlacesToDisplay (f.decimals);
        setValue (f.value, torq::dontSendNotification);
        setDoubleClickReturnValue (true, f.value);
        setWantsKeyboardFocus (true);
    }

    double getShownValue() const      { return rounded (getValue(), field.decimals); }

    void mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel) override
    {
        if (! isEnabled())
            return;

        if (const auto notches = notchesOf (wheel, leftOver); notches != 0.0)
            setValue (nudged (field, getValue(), notches, e.mods.isShiftDown()), torq::sendNotificationSync);
    }

    bool keyPressed (const torq::KeyPress& key) override
    {
        const auto code = key.getKeyCode();
        const auto up = code == torq::KeyPress::upKey || code == torq::KeyPress::rightKey;
        const auto down = code == torq::KeyPress::downKey || code == torq::KeyPress::leftKey;

        if (! up && ! down)
            return false;   // Space, Return and Escape go to the dialog

        setValue (nudged (field, getValue(), up ? 1.0 : -1.0, key.getModifiers().isShiftDown()), torq::sendNotificationSync);
        return true;
    }

private:
    Field field;
    double leftOver = 0.0;
};

namespace
{
    /** A choice: a menu the wheel steps through, which leaves Space to the dialog. */
    class Choice final : public torq::ComboBox
    {
    public:
        explicit Choice (const EffectDialog::Field& f)
        {
            addItemList (f.choices, 1);
            setSelectedItemIndex (torq::jlimit (0, f.choices.size() - 1, (int) std::lround (f.value)), torq::dontSendNotification);
        }

        void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails& wheel) override
        {
            if (! isEnabled())
                return;

            // Wheel down moves down the list, as the menu shows it.
            if (const auto notches = notchesOf (wheel, leftOver); notches != 0.0)
                setSelectedItemIndex (torq::jlimit (0, getNumItems() - 1, getSelectedItemIndex() - (int) notches), torq::sendNotificationSync);
        }

        bool keyPressed (const torq::KeyPress& key) override
        {
            return key != torq::KeyPress (torq::KeyPress::spaceKey) && torq::ComboBox::keyPressed (key);
        }

    private:
        double leftOver = 0.0;
    };
}

namespace
{
    /** Text: leaves Space, Return and Escape to the dialog. */
    class Text final : public torq::TextEditor
    {
    public:
        explicit Text (const EffectDialog::Field& f)
        {
            setInputRestrictions (f.maxLength, f.allowed.removeCharacters (" "));
            setText (f.text, false);
        }

        bool keyPressed (const torq::KeyPress& key) override
        {
            if (key == torq::KeyPress (torq::KeyPress::spaceKey) || key == torq::KeyPress (torq::KeyPress::returnKey)
                || key == torq::KeyPress (torq::KeyPress::escapeKey))
                return false;

            return torq::TextEditor::keyPressed (key);
        }
    };
}

struct EffectDialog::Row
{
    Field field;
    torq::Label label;
    std::unique_ptr<Number> number;
    std::unique_ptr<torq::ComboBox> menu;
    std::unique_ptr<torq::TextEditor> text;

    torq::Component& control() const
    {
        if (number != nullptr)
            return *number;

        return menu != nullptr ? static_cast<torq::Component&> (*menu) : *text;
    }
};

EffectDialog::Field EffectDialog::Field::textField (torq::String id, torq::String label, torq::String text, torq::String allowed, int maxLength)
{
    Field f;
    f.id = std::move (id);
    f.label = std::move (label);
    f.isText = true;
    f.text = std::move (text);
    f.allowed = std::move (allowed);
    f.maxLength = maxLength;
    return f;
}

//==============================================================================
double EffectDialog::nudged (const Field& f, double value, double notches, bool fine)
{
    const auto step = stepOf (f) * (fine ? 0.1 : 1.0);

    // From a value off the step's grid, the first step lands on it.
    auto next = value + notches * step;
    next = std::round (next / step) * step;
    return torq::jlimit (f.min, f.max, rounded (next, f.decimals + (fine ? 1 : 0)));
}

EffectDialog::EffectDialog (Options o) : options (std::move (o))
{
    message.setText (options.message, torq::dontSendNotification);
    message.setJustificationType (torq::Justification::topLeft);
    message.setFont (torq::Font (torq::FontOptions (12.5f)));
    message.setMinimumHorizontalScale (1.0f);
    message.setBorderSize ({});   // drawn at the width its height is measured for
    Theme::follow (message, torq::Label::textColourId, Theme::dimText);
    addAndMakeVisible (message);

    for (auto& f : options.fields)
    {
        auto row = std::make_unique<Row>();
        row->field = f;
        row->label.setText (f.label, torq::dontSendNotification);
        row->label.setMinimumHorizontalScale (0.8f);
        addAndMakeVisible (row->label);

        if (f.isText)
        {
            row->text = std::make_unique<Text> (f);
            row->text->onTextChange = [this] { changed(); };
        }
        else if (f.choices.isEmpty())
        {
            hasSliders = true;
            row->number = std::make_unique<Number> (f);
            row->number->onValueChange = [this] { changed(); };
        }
        else
        {
            row->menu = std::make_unique<Choice> (f);
            row->menu->onChange = [this] { changed(); };
        }

        addAndMakeVisible (row->control());
        rows.push_back (std::move (row));
    }

    if (options.presetKey.isNotEmpty())
    {
        presets = std::make_unique<EffectPresets::Bar> (EffectPresets::userStore(), options.presetKey,
                                                        [this] { return getValues(); },
                                                        [this] (const Values& v) { setValues (v); });
        addAndMakeVisible (*presets);
    }

    preview.setTooltip ("Play the selection through the effect (Space)");
    bypass.setTooltip ("Play the selection as it is, to compare");
    bypass.setEnabled (false);
    Theme::markPill (preview);
    Theme::markPill (bypass);
    Theme::follow (preview, torq::ToggleButton::tickColourId, Theme::good);
    Theme::follow (bypass, torq::ToggleButton::tickColourId, Theme::warn);

    for (auto* b : { &preview, &bypass })
    {
        b->setWantsKeyboardFocus (false);
        b->setVisible (options.canPreview);
        addChildComponent (*b);
    }

    preview.onClick = [this]
    {
        bypass.setEnabled (preview.getToggleState());

        if (! preview.getToggleState())
            bypass.setToggleState (false, torq::dontSendNotification);

        if (options.drawPreview != nullptr)
            repaint (previewWellBounds);

        if (onPreview != nullptr)
            onPreview (preview.getToggleState());
    };
    bypass.onClick = [this]
    {
        if (options.drawPreview != nullptr)
            repaint (previewWellBounds);

        if (onBypass != nullptr)
            onBypass (bypass.getToggleState());
    };

    Theme::follow (status, torq::Label::textColourId, Theme::dimText);
    status.setFont (torq::FontOptions (12.0f));   // small enough for two lines in its row (a finding can be long)
    status.setMinimumHorizontalScale (1.0f);
    status.setVisible (options.canPreview);
    addChildComponent (status);

    applyButton.setButtonText (options.applyText);
    applyButton.onClick = [this] { apply(); };
    Theme::markPrimary (applyButton);
    cancelButton.onClick = [this] { close(); };

    for (auto* b : { &applyButton, &cancelButton })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }

    extraButton.setButtonText (options.extraText);
    extraButton.onClick = [this] { if (onExtra != nullptr) onExtra (getValues()); };
    extraButton.setWantsKeyboardFocus (false);
    extraButton.setVisible (options.extraText.isNotEmpty());
    addChildComponent (extraButton);

    // Measure the helper message at its actual wrapped width (beside the vertical accent bar).
    const auto msgWidth = (float) (width - 2 * margin - helperBarWidth - helperBarGap);
    torq::AttributedString text;
    text.append (options.message, message.getFont());
    torq::TextLayout layout;
    layout.createLayout (text, msgWidth);
    const auto messageHeight = options.message.isEmpty() ? 0 : (int) std::ceil (layout.getHeight()) + 4;

    const auto cardHeight = rows.empty() ? 0
        : cardHeaderHeight + cardPadY * 2 + (int) rows.size() * rowHeight + torq::jmax (0, (int) rows.size() - 1) * rowGap;

    int totalHeight = margin;

    if (presets != nullptr)
        totalHeight += 28 + gap;

    if (messageHeight > 0)
        totalHeight += messageHeight + gap;

    if (options.drawPreview != nullptr)
        totalHeight += previewWellHeight + gap;

    if (cardHeight > 0)
        totalHeight += cardHeight + gap;

    if (options.canPreview)
        totalHeight += 28 + gap;

    totalHeight += 1 + gap + 28 + margin;   // footer divider + gap + action buttons + bottom margin

    setWantsKeyboardFocus (true);
    setSize (width, totalHeight);
}

EffectDialog::~EffectDialog()
{
    stopTimer();

    if (onClose != nullptr)
        onClose();
}

EffectDialog::Values EffectDialog::getValues() const
{
    Values v;

    for (auto& r : rows)
    {
        if (r->number != nullptr)
            v[r->field.id] = r->number->getShownValue();
        else if (r->menu != nullptr)
            v[r->field.id] = (double) r->menu->getSelectedItemIndex();
    }

    return v;
}

torq::String EffectDialog::getText (const torq::String& id) const
{
    auto* t = getTextField (id);
    return t != nullptr ? t->getText().trim() : torq::String();
}

std::map<torq::String, torq::String> EffectDialog::getTexts() const
{
    std::map<torq::String, torq::String> texts;

    for (auto& r : rows)
        if (r->text != nullptr)
            texts[r->field.id] = r->text->getText().trim();

    return texts;
}

torq::TextEditor* EffectDialog::getTextField (const torq::String& id) const
{
    for (auto& r : rows)
        if (r->field.id == id)
            return r->text.get();

    return nullptr;
}

void EffectDialog::setValues (const Values& values)
{
    for (auto& r : rows)
    {
        const auto found = values.find (r->field.id);

        if (found == values.end() || ! std::isfinite (found->second) || r->text != nullptr)
            continue;

        if (r->number != nullptr)
            r->number->setValue (found->second, torq::dontSendNotification);
        else
            r->menu->setSelectedItemIndex (torq::jlimit (0, r->field.choices.size() - 1, (int) std::lround (found->second)), torq::dontSendNotification);
    }

    changed();
}

bool EffectDialog::isPreviewOn() const       { return preview.getToggleState(); }
bool EffectDialog::isBypassed() const        { return bypass.getToggleState(); }

void EffectDialog::setPreviewOn (bool on, torq::NotificationType n)
{
    if (on == preview.getToggleState() || ! options.canPreview)
        return;

    preview.setToggleState (on, torq::dontSendNotification);
    bypass.setEnabled (on);

    if (! on)
        bypass.setToggleState (false, torq::dontSendNotification);

    if (options.drawPreview != nullptr)
        repaint (previewWellBounds);

    if (n != torq::dontSendNotification && onPreview != nullptr)
        onPreview (on);
}

void EffectDialog::setBypassed (bool on, torq::NotificationType n)
{
    if (on == bypass.getToggleState() || ! bypass.isEnabled())
        return;

    bypass.setToggleState (on, torq::dontSendNotification);

    if (options.drawPreview != nullptr)
        repaint (previewWellBounds);

    if (n != torq::dontSendNotification && onBypass != nullptr)
        onBypass (on);
}

void EffectDialog::setStatus (const torq::String& s)   { status.setText (s, torq::dontSendNotification); }
torq::String EffectDialog::getStatus() const           { return status.getText(); }

torq::Slider* EffectDialog::getSlider (const torq::String& id) const
{
    for (auto& r : rows)
        if (r->field.id == id)
            return r->number.get();

    return nullptr;
}

torq::ComboBox* EffectDialog::getMenu (const torq::String& id) const
{
    for (auto& r : rows)
        if (r->field.id == id)
            return r->menu.get();

    return nullptr;
}

void EffectDialog::changed()
{
    if (options.drawPreview != nullptr)
        repaint (previewWellBounds);

    if (onChange != nullptr)
        onChange (getValues());

    startTimer (settleMs);
}

void EffectDialog::timerCallback()
{
    stopTimer();

    if (onSettled != nullptr)
        onSettled (getValues());
}

void EffectDialog::apply()
{
    if (closing)
        return;

    closing = true;
    stopTimer();

    if (onApply != nullptr)
        onApply (getValues());

    close();
}

void EffectDialog::close()
{
    if (auto* window = findParentComponentOfClass<torq::DialogWindow>())
        window->exitModalState (0);
}

bool EffectDialog::keyPressed (const torq::KeyPress& key)
{
    if (key == torq::KeyPress (torq::KeyPress::spaceKey))
    {
        setPreviewOn (! isPreviewOn());
        return true;
    }

    if (key == torq::KeyPress (torq::KeyPress::returnKey))
    {
        apply();
        return true;
    }

    if (key == torq::KeyPress (torq::KeyPress::escapeKey))
    {
        close();
        return true;
    }

    return false;
}

void EffectDialog::paint (torq::Graphics& g)
{
    g.fillAll (findColour (torq::ResizableWindow::backgroundColourId));

    const auto light = Theme::current().light;

    // Accent bar beside the helper description.
    if (! helperBarBounds.isEmpty())
    {
        g.setColour (Theme::accent);
        g.fillRoundedRectangle (helperBarBounds.toFloat(), 1.5f);
    }

    // Optional live visualizer display well.
    if (options.drawPreview != nullptr && ! previewWellBounds.isEmpty())
    {
        const auto well = previewWellBounds.toFloat();
        SoundControls::drawDisplayWell (g, well, 6, 2);
        torq::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (previewWellBounds.reduced (1));
        options.drawPreview (g, well.reduced (1.0f), getValues(), isPreviewOn() && isBypassed());
    }

    // Raised hardware-console card around the parameter rows (matches SoundControls::Panel).
    if (! paramCardBounds.isEmpty())
    {
        const auto r = paramCardBounds.toFloat().reduced (0.5f);
        constexpr auto corner = 7.0f;

        g.setColour (torq::Colours::black.withAlpha (light ? 0.06f : 0.30f));
        g.fillRoundedRectangle (r.translated (0.0f, 1.5f), corner);
        g.setGradientFill (torq::ColourGradient (Theme::surface.brighter (light ? 0.0f : 0.04f), 0.0f, r.getY(),
                                                 Theme::surface.darker (light ? 0.03f : 0.10f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (r, corner, 1.0f);

        auto strip = r.withHeight ((float) cardHeaderHeight);
        g.setColour (Theme::line.withAlpha (0.65f));
        g.fillRect (strip.getX() + 10.0f, strip.getBottom() - 1.0f, strip.getWidth() - 20.0f, 1.0f);

        g.setColour (Theme::accent);
        g.fillRoundedRectangle (strip.getX() + 10.0f, strip.getCentreY() - 5.0f, 3.0f, 10.0f, 1.5f);

        g.setColour (Theme::text);
        torq::GlyphArrangement glyphs;
        const auto headerFont = torq::Font (torq::FontOptions (10.5f, torq::Font::bold)).withExtraKerningFactor (0.12f);
        glyphs.addLineOfText (headerFont, "PARAMETERS", strip.getX() + 18.0f, strip.getCentreY() + headerFont.getAscent() * 0.5f - 1.0f);
        glyphs.draw (g);

        if (hasSliders)
        {
            g.setColour (Theme::faintText);
            g.setFont (torq::Font (torq::FontOptions (10.5f)));
            g.drawText ("Double-click slider to reset",
                        strip.withTrimmedLeft (130.0f).withTrimmedRight (10.0f).toNearestInt(),
                        torq::Justification::centredRight, true);
        }

        // Hairline dividers between parameter rows.
        g.setColour (Theme::line.withAlpha (0.45f));

        for (int divY : rowDividerYs)
            g.fillRect ((float) (paramCardBounds.getX() + cardPadX), (float) divY,
                        (float) (paramCardBounds.getWidth() - 2 * cardPadX), 1.0f);
    }

    // Subtle Spacebar keycap badge beside Preview / Bypass.
    if (! spaceBadgeBounds.isEmpty())
    {
        const auto sb = spaceBadgeBounds.toFloat().reduced (0.5f);
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (sb, 3.5f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (sb, 3.5f, 1.0f);
        g.setColour (Theme::dimText);
        g.setFont (torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::plain)));
        g.drawText ("Space", spaceBadgeBounds, torq::Justification::centred, false);
    }

    // Footer separator above action buttons.
    if (footerDividerY >= 0)
    {
        g.setColour (Theme::line.withAlpha (0.75f));
        g.fillRect ((float) margin, (float) footerDividerY, (float) (getWidth() - 2 * margin), 1.0f);
    }
}

void EffectDialog::resized()
{
    auto r = getLocalBounds().reduced (margin);
    helperBarBounds = {};
    previewWellBounds = {};
    paramCardBounds = {};
    spaceBadgeBounds = {};
    rowDividerYs.clear();
    footerDividerY = -1;

    if (presets != nullptr)
    {
        presets->setBounds (r.removeFromTop (28));
        r.removeFromTop (gap);
    }

    if (options.message.isNotEmpty())
    {
        const auto msgWidth = (float) (r.getWidth() - helperBarWidth - helperBarGap);
        torq::AttributedString text;
        text.append (options.message, message.getFont());
        torq::TextLayout layout;
        layout.createLayout (text, msgWidth);
        auto msgRow = r.removeFromTop ((int) std::ceil (layout.getHeight()) + 4);
        helperBarBounds = msgRow.removeFromLeft (helperBarWidth).reduced (0, 2);
        msgRow.removeFromLeft (helperBarGap);
        message.setBounds (msgRow);
        r.removeFromTop (gap);
    }

    if (options.drawPreview != nullptr)
    {
        previewWellBounds = r.removeFromTop (previewWellHeight);
        r.removeFromTop (gap);
    }

    if (! rows.empty())
    {
        const auto cardHeight = cardHeaderHeight + cardPadY * 2 + (int) rows.size() * rowHeight
                                + torq::jmax (0, (int) rows.size() - 1) * rowGap;
        paramCardBounds = r.removeFromTop (cardHeight);
        auto inner = paramCardBounds.withTrimmedTop (cardHeaderHeight).reduced (cardPadX, cardPadY);

        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto line = inner.removeFromTop (rowHeight);
            rows[i]->label.setBounds (line.removeFromLeft (labelWidth - 8));
            line.removeFromLeft (8);
            rows[i]->control().setBounds (rows[i]->number == nullptr ? line.withWidth (torq::jmin (line.getWidth(), 300)) : line);

            if (i + 1 < rows.size())
            {
                rowDividerYs.push_back (inner.getY() + rowGap / 2);
                inner.removeFromTop (rowGap);
            }
        }

        r.removeFromTop (gap);
    }

    if (options.canPreview)
    {
        auto switches = r.removeFromTop (28);
        preview.setBounds (switches.removeFromLeft (90).withSizeKeepingCentre (90, 26));
        switches.removeFromLeft (6);
        bypass.setBounds (switches.removeFromLeft (84).withSizeKeepingCentre (84, 26));
        switches.removeFromLeft (8);
        spaceBadgeBounds = switches.removeFromLeft (44).withSizeKeepingCentre (44, 20);
        switches.removeFromLeft (8);
        status.setBounds (switches);
        r.removeFromTop (gap);
    }

    footerDividerY = r.getY();
    r.removeFromTop (1 + gap);

    auto buttons = r.removeFromTop (28);
    applyButton.setBounds (buttons.removeFromRight (104));
    buttons.removeFromRight (8);
    cancelButton.setBounds (buttons.removeFromRight (96));

    if (options.extraText.isNotEmpty())
        extraButton.setBounds (buttons.removeFromLeft (torq::jmin (180, torq::jmax (0, buttons.getWidth() - 8))));
}

void EffectDialog::nudge()
{
    changed();
}

void EffectDialog::show (std::unique_ptr<EffectDialog> dialog, const torq::String& title, torq::Component* parent)
{
    auto* content = dialog.release();
    torq::DialogWindow::LaunchOptions o;
    o.content.setOwned (content);
    o.dialogTitle = title;
    o.dialogBackgroundColour = content->findColour (torq::ResizableWindow::backgroundColourId);
    o.componentToCentreAround = parent;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;

    o.launchAsync();
    content->grabKeyboardFocus();
}
