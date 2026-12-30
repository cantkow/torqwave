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
            {
                const int compH = fillsPage()
                                      ? minimumFill
                                      : (item.componentHeight == 0 && made != nullptr ? torq::jmax (120, made->getHeight()) : item.componentHeight);
                return (label != nullptr ? rowHeight : 0) + compH + 8;
            }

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
            auto r = getLocalBounds();

            if (drawDivider && ! fillsPage())
            {
                g.setColour (Theme::line.withAlpha (0.55f));
                g.drawHorizontalLine (r.getBottom() - 1, 0.0f, (float) r.getWidth());
                r.removeFromBottom (8);
            }

            if (helpBelow())
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (12.0f));
                g.drawText (item.help, r.removeFromBottom (18).withTrimmedLeft (item.kind == Item::Kind::toggle ? 26 : 0),
                            torq::Justification::centredLeft, true);
            }
        }

        void setDrawDivider (bool show) noexcept    { drawDivider = show; }

        void resized() override
        {
            auto r = getLocalBounds();

            if (drawDivider && ! fillsPage())
                r.removeFromBottom (8);

            if (helpBelow())
                r.removeFromBottom (18);

            const int lw = r.getWidth() < 340 ? torq::jlimit (84, 126, r.getWidth() * 44 / 100) : labelWidth;
            switch (item.kind)
            {
                case Item::Kind::toggle:    toggle->setBounds (r); break;
                case Item::Kind::button:    button->setBounds (r.removeFromLeft (torq::jmin (r.getWidth(), 240)).reduced (0, 3)); break;
                case Item::Kind::choice:
                    label->setBounds (r.removeFromLeft (lw));
                    combo->setBounds (r.removeFromLeft (torq::jmin (r.getWidth(), 260)).reduced (0, 3));
                    break;
                case Item::Kind::number:
                    label->setBounds (r.removeFromLeft (lw));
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
            label->setFont (torq::FontOptions (13.5f, torq::Font::bold));
            label->setTooltip (item.help);
            addAndMakeVisible (*label);
        }

        /** A toggle's help shows under it; a choice's or number's too, since the tooltip alone is
            easy to miss. A button's is its tooltip. */
        bool helpBelow() const                      { return item.help.isNotEmpty() && item.kind != Item::Kind::button && item.kind != Item::Kind::component; }

        Item item;
        bool drawDivider = false;
        std::unique_ptr<torq::Label> label;
        std::unique_ptr<torq::ToggleButton> toggle;
        std::unique_ptr<torq::ComboBox> combo;
        std::unique_ptr<torq::Slider> slider;
        std::unique_ptr<torq::TextButton> button;
        std::unique_ptr<torq::Component> made;
    };

    //==============================================================================
    class Panel::PageCanvas final : public torq::Component
    {
    public:
        void setCardArea (torq::Rectangle<int> area)
        {
            cardArea = area;
            repaint();
        }

        void paint (torq::Graphics& g) override
        {
            if (cardArea.isEmpty())
                return;

            const auto light = Theme::current().light;
            const auto r = cardArea.toFloat().reduced (0.5f);
            g.setGradientFill (torq::ColourGradient (Theme::surface.brighter (light ? 0.02f : 0.03f), 0.0f, r.getY(),
                                                     Theme::surface.darker (light ? 0.02f : 0.04f), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (torq::Colours::white.withAlpha (light ? 0.60f : 0.06f));
            g.drawHorizontalLine ((int) std::round (r.getY() + 1.0f), r.getX() + 8.0f, r.getRight() - 8.0f);
            g.setColour (Theme::line);
            g.drawRoundedRectangle (r, 8.0f, 1.0f);
        }

    private:
        torq::Rectangle<int> cardArea;
    };

    //==============================================================================
    Panel::Panel (Model m) : model (std::move (m)), page (std::make_unique<PageCanvas>())
    {
        sections.setModel (this);
        sections.setRowHeight (30);
        sections.setColour (torq::ListBox::backgroundColourId, torq::Colours::transparentBlack);
        addAndMakeVisible (sections);

        intro.setFont (torq::FontOptions (13.0f));
        intro.setMinimumHorizontalScale (1.0f);
        intro.setJustificationType (torq::Justification::topLeft);
        Theme::follow (intro, torq::Label::textColourId, Theme::dimText);
        addAndMakeVisible (intro);

        viewport.setViewedComponent (page.get(), false);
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

    void Panel::relayout()
    {
        resized();
        repaint();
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
        const auto light = Theme::current().light;
        g.fillAll (Theme::base);

        const int sbW = getWidth() < 560 ? 108 : sidebarWidth;
        const int margin = getWidth() < 560 ? 10 : pageMargin;
        const auto sidebar = getLocalBounds().removeFromLeft (sbW);
        g.setGradientFill (torq::ColourGradient (Theme::surface.brighter (light ? 0.02f : 0.02f), 0.0f, 0.0f,
                                                 Theme::surface.darker (light ? 0.02f : 0.04f), 0.0f, (float) getHeight(), false));
        g.fillRect (sidebar);
        g.setColour (Theme::line);
        g.drawVerticalLine (sbW, 0.0f, (float) getHeight());

        if (torq::isPositiveAndBelow (shown, (int) model.size()))
        {
            auto titleArea = getLocalBounds().withTrimmedLeft (sbW).reduced (margin, margin).removeFromTop (26);
            g.setColour (Theme::accent);
            g.fillRoundedRectangle ((float) titleArea.getX(), (float) titleArea.getCentreY() - 7.5f, 3.5f, 15.0f, 1.75f);
            g.setColour (Theme::textStrong);
            g.setFont (torq::FontOptions (17.0f, torq::Font::bold));
            g.drawText (model[(size_t) shown].name, titleArea.withTrimmedLeft (11), torq::Justification::centredLeft, true);
        }
    }

    void Panel::resized()
    {
        auto r = getLocalBounds();
        const int sbW = getWidth() < 560 ? 108 : sidebarWidth;
        const int margin = getWidth() < 560 ? 10 : pageMargin;
        sections.setBounds (r.removeFromLeft (sbW).reduced (0, 10));
        r.reduce (margin, margin);
        r.removeFromTop (30);   // space for the painted section heading

        const auto introHeight = torq::isPositiveAndBelow (shown, (int) model.size()) && model[(size_t) shown].intro.isNotEmpty() ? 24 : 0;
        intro.setBounds (r.removeFromTop (introHeight));

        if (introHeight > 0)
            r.removeFromTop (10);

        viewport.setBounds (r);
        const auto width = r.getWidth() - (viewport.isVerticalScrollBarShown() ? viewport.getScrollBarThickness() : 0);

        bool hasFullPage = false;
        for (auto* row : rows)
            if (row->fillsPage())
                hasFullPage = true;

        if (hasFullPage)
        {
            auto y = 0;
            for (auto* row : rows)
            {
                row->setDrawDivider (false);
                const auto height = row->fillsPage() ? torq::jmax (row->getWantedHeight(), r.getHeight() - y) : row->getWantedHeight();
                row->setBounds (0, y, width, height);
                y += height + 4;
            }
            page->setCardArea ({});
            page->setSize (width, torq::jmax (0, y - 4));
            return;
        }

        // Standard preference rows sit inside a clean rounded surface card capped at a readable width.
        const auto cardWidth = torq::jmin (width, 760);
        const int padX = width < 340 ? 10 : 16;
        constexpr int padY = 12, rowGap = 10;
        auto y = padY;

        for (int i = 0; i < rows.size(); ++i)
        {
            auto* row = rows[i];
            const bool last = (i == rows.size() - 1);
            row->setDrawDivider (! last);
            const auto height = row->getWantedHeight() + (last ? 0 : 8);
            row->setBounds (padX, y, torq::jmax (120, cardWidth - padX * 2), height);
            y += height + (last ? 0 : rowGap);
        }

        const auto cardHeight = rows.isEmpty() ? 0 : (y + padY);
        page->setCardArea (rows.isEmpty() ? torq::Rectangle<int>() : torq::Rectangle<int> (0, 0, cardWidth, cardHeight));
        page->setSize (width, cardHeight);
    }

    void Panel::paintListBoxItem (int rowNumber, torq::Graphics& g, int width, int height, bool selected)
    {
        if (! torq::isPositiveAndBelow (rowNumber, (int) model.size()))
            return;

        if (selected)
        {
            const auto pill = torq::Rectangle<int> (8, 2, width - 16, height - 4).toFloat();
            g.setColour (Theme::accentDeep);
            g.fillRoundedRectangle (pill, 5.0f);
            g.setColour (Theme::accent);
            g.fillRoundedRectangle (pill.getX(), pill.getY() + 4.0f, 3.0f, pill.getHeight() - 8.0f, 1.5f);
        }

        g.setColour (selected ? Theme::textStrong : Theme::text);
        g.setFont (torq::FontOptions (13.5f, selected ? torq::Font::bold : torq::Font::plain));
        g.drawText (model[(size_t) rowNumber].name, 18, 0, width - 24, height, torq::Justification::centredLeft, true);
    }

    void Panel::selectedRowsChanged (int lastRowSelected)
    {
        if (lastRowSelected == shown || ! torq::isPositiveAndBelow (lastRowSelected, (int) model.size()))
            return;

        shown = lastRowSelected;
        buildPage();
        repaint();
    }

    void Panel::buildPage()
    {
        rows.clear();
        page->removeAllChildren();

        if (! torq::isPositiveAndBelow (shown, (int) model.size()))
            return;

        const auto& section = model[(size_t) shown];
        intro.setText (section.intro, torq::dontSendNotification);

        for (const auto& item : section.items)
            page->addAndMakeVisible (rows.add (new Row (item)));

        resized();
    }
}
