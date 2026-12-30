#pragma once

#include <torq/TorqHeader.h>

/** One place for every setting of the app: sections down the left, each a page of rows. A row is
    a switch, a choice, a number or a button, each reading and writing its setting through the
    functions it is given, so the panel holds no settings of its own: what it shows is what the
    app does, and a change takes effect at once (there is no OK). */
namespace Settings
{
    struct Item
    {
        enum class Kind { toggle, choice, number, button, component };

        Kind kind = Kind::toggle;
        torq::String label;                          // beside the control
        torq::String help;                           // the tooltip, and a line under the label when it is long
        std::function<bool()> getBool;               // toggle
        std::function<void (bool)> setBool;
        torq::StringArray choices;                   // choice
        std::function<int()> getChoice;
        std::function<void (int)> setChoice;
        std::function<double()> getNumber;           // number
        std::function<void (double)> setNumber;
        double lowest = 0.0, highest = 1.0, step = 1.0;
        int decimals = 0;
        torq::String unit;                           // after a number
        std::function<void()> onClick;               // button
        std::function<std::unique_ptr<torq::Component>()> makeComponent;   // component: made when the page shows
        int componentHeight = 0;                     // fillPage: the rest of the page

        static constexpr int fillPage = -1;

        static Item toggle (torq::String label, torq::String help, std::function<bool()> get, std::function<void (bool)> set);
        static Item choice (torq::String label, torq::String help, torq::StringArray choices, std::function<int()> get, std::function<void (int)> set);
        static Item number (torq::String label, torq::String help, double lowest, double highest, double step, int decimals, torq::String unit,
                            std::function<double()> get, std::function<void (double)> set);
        static Item button (torq::String label, torq::String help, std::function<void()> onClick);
        static Item component (torq::String label, int height, std::function<std::unique_ptr<torq::Component>()> make);
    };

    struct Section
    {
        torq::String name;
        torq::String intro;   // a line at the top of the page
        std::vector<Item> items;
    };

    using Model = std::vector<Section>;

    class Panel final : public torq::Component,
                        private torq::ListBoxModel
    {
    public:
        explicit Panel (Model model);
        ~Panel() override;

        /** Shows a section by its name (the first when it isn't there). */
        void showSection (const torq::String& name);
        int getShownSection() const noexcept       { return shown; }
        torq::String getShownSectionName() const;
        int getNumSections() const noexcept        { return (int) model.size(); }

        /** Reads every row of the shown page again from its setting (after a change made elsewhere). */
        void refresh();

        /** Re-computes page layout and scroll height (used when a dynamic component expands/collapses). */
        void relayout();

        /** The row's control, for the tests: a ToggleButton, ComboBox, Slider or TextButton, or
            the component made for a component row; nullptr when not on the shown page. */
        torq::Component* getControl (const torq::String& label) const;

        void paint (torq::Graphics&) override;
        void resized() override;

        static constexpr int sidebarWidth = 160, rowHeight = 30, pageMargin = 16;

    private:
        class Row;
        class PageCanvas;

        int getNumRows() override                   { return (int) model.size(); }
        void paintListBoxItem (int row, torq::Graphics&, int width, int height, bool selected) override;
        void selectedRowsChanged (int lastRowSelected) override;

        void buildPage();

        Model model;
        int shown = -1;
        torq::ListBox sections;
        torq::Label intro;
        torq::Viewport viewport;
        std::unique_ptr<PageCanvas> page;
        torq::OwnedArray<Row> rows;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Panel)
    };
}
