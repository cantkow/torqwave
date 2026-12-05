#include "SettingsPanel.h"
#include "Theme.h"

namespace Settings
{
    Item Item::toggle (torq::String label, torq::String help, std::function<bool()> get, std::function<void (bool)> set)
    {
        Item i;
        i.kind = Kind::toggle;
        i.label = std::move (label);
        i.help = std::move (help);
        i.getBool = std::move (get);
        i.setBool = std::move (set);
        return i;
    }

    Item Item::choice (torq::String label, torq::String help, torq::StringArray choices, std::function<int()> get, std::function<void (int)> set)
    {
        Item i;
        i.kind = Kind::choice;
        i.label = std::move (label);
        i.help = std::move (help);
        i.choices = std::move (choices);
        i.getChoice = std::move (get);
        i.setChoice = std::move (set);
        return i;
    }

    Item Item::number (torq::String label, torq::String help, double lowest, double highest, double step, int decimals, torq::String unit,
                       std::function<double()> get, std::function<void (double)> set)
    {
        Item i;
        i.kind = Kind::number;
        i.label = std::move (label);
        i.help = std::move (help);
        i.lowest = lowest;
        i.highest = highest;
        i.step = step;
        i.decimals = decimals;
        i.unit = std::move (unit);
        i.getNumber = std::move (get);
        i.setNumber = std::move (set);
        return i;
    }

    Item Item::button (torq::String label, torq::String help, std::function<void()> onClick)
    {
        Item i;
        i.kind = Kind::button;
        i.label = std::move (label);
        i.help = std::move (help);
        i.onClick = std::move (onClick);
        return i;
    }

    Item Item::component (torq::String label, int height, std::function<std::unique_ptr<torq::Component>()> make)
    {
        Item i;
        i.kind = Kind::component;
        i.label = std::move (label);
        i.componentHeight = height;
        i.makeComponent = std::move (make);
        return i;
    }

    //==============================================================================
    /** One row of a page: the label and the control for one item. */
    class Panel::Row final : public torq::Component
    {
    public:
        explicit Row (const Item& i) : item (i)
        {
            switch (item.kind)
            {
                case Item::Kind::toggle:
                    toggle = std::make_unique<torq::ToggleButton> (item.label);
                    toggle->setTooltip (item.help);
                    toggle->onClick = [this] { if (item.setBool != nullptr) item.setBool (toggle->getToggleState()); };
                    addAndMakeVisible (*toggle);
                    break;

                case Item::Kind::choice:
                    makeLabel();
                    combo = std::make_unique<torq::ComboBox>();
                    combo->addItemList (item.choices, 1);
                    combo->setTooltip (item.help);
                    combo->onChange = [this] { if (item.setChoice != nullptr && combo->getSelectedItemIndex() >= 0) item.setChoice (combo->getSelectedItemIndex()); };
                    addAndMakeVisible (*combo);
                    break;

                case Item::Kind::number:
                    makeLabel();
                    slider = std::make_unique<torq::Slider> (torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight);
                    slider->setScrollWheelEnabled (true);
                    slider->setRange (item.lowest, item.highest, item.step);
                    if (item.lowest < 0.0 && item.highest > 0.0)
                        slider->setDoubleClickReturnValue (true, 0.0);
                    slider->setNumDecimalPlacesToDisplay (item.decimals);
                    slider->setTextValueSuffix (item.unit.isEmpty() ? torq::String() : " " + item.unit);
                    slider->setTextBoxStyle (torq::Slider::TextBoxRight, false, 80, 22);
                    slider->setTooltip (item.help);
                    slider->onValueChange = [this] { if (item.setNumber != nullptr) item.setNumber (slider->getValue()); };
                    addAndMakeVisible (*slider);
                    break;

                case Item::Kind::button:
                    button = std::make_unique<torq::TextButton> (item.label);
                    button->setTooltip (item.help);
                    button->onClick = [this] { if (item.onClick != nullptr) item.onClick(); };
                    addAndMakeVisible (*button);
                    break;

                case Item::Kind::component:
                    if (item.label.isNotEmpty())
                        makeLabel();

                    if (item.makeComponent != nullptr)
                        made = item.makeComponent();

                    if (made != nullptr)
                        addAndMakeVisible (*made);
                    break;
            }

            refresh();
        }

        int getWantedHeight() const
        {
            if (item.kind == Item::Kind::component)
                return (label != nullptr ? rowHeight : 0) + (fillsPage() ? minimumFill : item.componentHeight) + 8;

            return rowHeight + (helpBelow() ? 18 : 0);
        }

        bool fillsPage() const noexcept     { return item.kind == Item::Kind::component && item.componentHeight == Item::fillPage; }

        static constexpr int minimumFill = 300;

        /** Reads the setting again; the control is only touched when it differs. */
        void refresh()
        {
            if (toggle != nullptr && item.getBool != nullptr)
            {
                if (const auto on = item.getBool(); on != toggle->getToggleState())
                    toggle->setToggleState (on, torq::dontSendNotification);
            }
            else if (combo != nullptr && item.getChoice != nullptr)
            {
                if (const auto index = torq::jlimit (0, item.choices.size() - 1, item.getChoice()); index != combo->getSelectedItemIndex())
                    combo->setSelectedItemIndex (index, torq::dontSendNotification);
            }
            else if (slider != nullptr && item.getNumber != nullptr)
            {
                if (const auto value = item.getNumber(); ! torq::exactlyEqual (value, slider->getValue()))
                    slider->setValue (value, torq::dontSendNotification);
            }
        }

        torq::Component* getControl() const
        {
            if (toggle != nullptr) return toggle.get();
            if (combo != nullptr)  return combo.get();
            if (slider != nullptr) return slider.get();
            if (button != nullptr) return button.get();
            return made.get();
        }

        const torq::String& getLabel() const noexcept   { return item.label; }

        void paint (torq::Graphics& g) override
        {
            if (helpBelow())
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (12.0f));
                g.drawText (item.help, getLocalBounds().removeFromBottom (18).withTrimmedLeft (item.kind == Item::Kind::toggle ? 26 : 0),
                            torq::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();

            if (helpBelow())
                r.removeFromBottom (18);

            switch (item.kind)
            {
                case Item::Kind::toggle:    toggle->setBounds (r); break;
                case Item::Kind::button:    button->setBounds (r.removeFromLeft (torq::jmin (r.getWidth(), 240)).reduced (0, 3)); break;
                case Item::Kind::choice:
                    label->setBounds (r.removeFromLeft (labelWidth));
                    combo->setBounds (r.removeFromLeft (torq::jmin (r.getWidth(), 260)).reduced (0, 3));
                    break;
                case Item::Kind::number:
                    label->setBounds (r.removeFromLeft (labelWidth));
                    slider->setBounds (r.removeFromLeft (torq::jmin (r.getWidth(), 320)));
                    break;
                case Item::Kind::component:
                    if (label != nullptr)
                        label->setBounds (r.removeFromTop (rowHeight));

                    if (made != nullptr)
                        made->setBounds (r.withTrimmedBottom (8));
                    break;
            }
        }

    private:
        static constexpr int labelWidth = 200;

        void makeLabel()
        {
            label = std::make_unique<torq::Label> (torq::String(), item.label);
            label->setTooltip (item.help);
            addAndMakeVisible (*label);
        }

        /** A toggle's help shows under it; a choice's or number's too, since the tooltip alone is
            easy to miss. A button's is its tooltip. */
        bool helpBelow() const                      { return item.help.isNotEmpty() && item.kind != Item::Kind::button && item.kind != Item::Kind::component; }

        Item item;
        std::unique_ptr<torq::Label> label;
        std::unique_ptr<torq::ToggleButton> toggle;
        std::unique_ptr<torq::ComboBox> combo;
        std::unique_ptr<torq::Slider> slider;
        std::unique_ptr<torq::TextButton> button;
        std::unique_ptr<torq::Component> made;
    };

    //==============================================================================
    Panel::Panel (Model m) : model (std::move (m))
    {
        sections.setModel (this);
        sections.setRowHeight (28);
        sections.setColour (torq::ListBox::backgroundColourId, torq::Colours::transparentBlack);
        addAndMakeVisible (sections);

        intro.setFont (torq::FontOptions (13.0f));
        intro.setMinimumHorizontalScale (1.0f);
        intro.setJustificationType (torq::Justification::topLeft);
        Theme::follow (intro, torq::Label::textColourId, Theme::dimText);
        addAndMakeVisible (intro);

        viewport.setViewedComponent (&page, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);

        if (! model.empty())
            sections.selectRow (0);
    }

    Panel::~Panel()
    {
        sections.setModel (nullptr);
    }

    void Panel::showSection (const torq::String& name)
    {
        for (size_t i = 0; i < model.size(); ++i)
        {
            if (model[i].name == name)
            {
                sections.selectRow ((int) i);
                return;
            }
        }

        if (! model.empty())
            sections.selectRow (0);
    }

    torq::String Panel::getShownSectionName() const
    {
        return torq::isPositiveAndBelow (shown, (int) model.size()) ? model[(size_t) shown].name : torq::String();
    }

    void Panel::refresh()
    {
        for (auto* row : rows)
            row->refresh();
    }

    torq::Component* Panel::getControl (const torq::String& label) const
    {
        for (auto* row : rows)
            if (row->getLabel() == label)
                return row->getControl();

        return nullptr;
    }

    void Panel::paint (torq::Graphics& g)
    {
        g.fillAll (Theme::base);
        g.setColour (Theme::surface);
        g.fillRect (getLocalBounds().removeFromLeft (sidebarWidth));
        g.setColour (Theme::line);
        g.drawVerticalLine (sidebarWidth, 0.0f, (float) getHeight());
    }

    void Panel::resized()
    {
        auto r = getLocalBounds();
        sections.setBounds (r.removeFromLeft (sidebarWidth).reduced (0, 8));
        r.reduce (pageMargin, pageMargin);

        const auto introHeight = torq::isPositiveAndBelow (shown, (int) model.size()) && model[(size_t) shown].intro.isNotEmpty() ? 40 : 0;
        intro.setBounds (r.removeFromTop (introHeight));

        if (introHeight > 0)
            r.removeFromTop (8);

        viewport.setBounds (r);
        auto y = 0;
        const auto width = r.getWidth() - (viewport.isVerticalScrollBarShown() ? viewport.getScrollBarThickness() : 0);

        for (auto* row : rows)
        {
            // A row that fills the page takes what the rows before it leave, so a list such as the
            // keys scrolls inside itself rather than with the page.
            const auto height = row->fillsPage() ? torq::jmax (row->getWantedHeight(), r.getHeight() - y) : row->getWantedHeight();
            row->setBounds (0, y, width, height);
            y += height + 4;
        }

        page.setSize (width, torq::jmax (0, y - 4));   // no gap after the last row, so a page that fits doesn't scroll
    }

    void Panel::paintListBoxItem (int rowNumber, torq::Graphics& g, int width, int height, bool selected)
    {
        if (! torq::isPositiveAndBelow (rowNumber, (int) model.size()))
            return;

        if (selected)
        {
            g.setColour (Theme::accentDeep);
            g.fillRoundedRectangle (torq::Rectangle<int> (6, 2, width - 12, height - 4).toFloat(), 5.0f);
        }

        g.setColour (selected ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (14.0f));
        g.drawText (model[(size_t) rowNumber].name, 16, 0, width - 20, height, torq::Justification::centredLeft, true);
    }

    void Panel::selectedRowsChanged (int lastRowSelected)
    {
        if (lastRowSelected == shown || ! torq::isPositiveAndBelow (lastRowSelected, (int) model.size()))
            return;

        shown = lastRowSelected;
        buildPage();
    }

    void Panel::buildPage()
    {
        rows.clear();
        page.removeAllChildren();

        if (! torq::isPositiveAndBelow (shown, (int) model.size()))
            return;

        const auto& section = model[(size_t) shown];
        intro.setText (section.intro, torq::dontSendNotification);

        for (const auto& item : section.items)
            page.addAndMakeVisible (rows.add (new Row (item)));

        resized();
    }
}
