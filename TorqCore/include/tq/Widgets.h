#pragma once

#include "tq/Gui.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace tq
{
    //==========================================================================
    class ToggleButton : public Component
    {
    public:
        explicit ToggleButton (std::string label = {}, const FontFace* fontFace = nullptr);

        void setButtonText (std::string t) { text = std::move (t); repaint(); }
        [[nodiscard]] const std::string& getButtonText() const noexcept { return text; }
        void setToggleState (bool on, bool notify = false);
        [[nodiscard]] bool getToggleState() const noexcept { return checked; }

        std::function<void()> onClick;

        void paint (Canvas& g) override;
        void mouseUp (const MouseEvent& e) override;

    private:
        std::string text;
        const FontFace* font = nullptr;
        bool checked = false;
    };

    //==========================================================================
    class ComboBox : public Component
    {
    public:
        explicit ComboBox (const FontFace* fontFace = nullptr);

        void addItem (std::string text, int itemId);
        void clear();
        void setSelectedId (int itemId, bool notify = true);
        void setSelectedItemIndex (int idx, bool notify = true);
        [[nodiscard]] int getSelectedId() const noexcept { return selectedId; }
        [[nodiscard]] int getNumItems() const noexcept   { return static_cast<int> (items.size()); }
        [[nodiscard]] std::string getText() const;

        std::function<void()> onChange;

        void paint (Canvas& g) override;
        void mouseDown (const MouseEvent& e) override;

    private:
        struct Item { int id = 0; std::string text; };
        std::vector<Item> items;
        int selectedId = 0;
        const FontFace* font = nullptr;
    };

    //==========================================================================
    class TextEditor : public Component
    {
    public:
        explicit TextEditor (const FontFace* fontFace = nullptr);

        void setText (std::string t, bool notify = true);
        [[nodiscard]] const std::string& getText() const noexcept { return text; }
        void setTextToShowWhenEmpty (std::string placeholder, Colour c = Colour (0xff6e7685u));
        void setReadOnly (bool ro) { readOnly = ro; repaint(); }
        [[nodiscard]] bool isReadOnly() const noexcept { return readOnly; }
        void setMultiLine (bool ml) { multiLine = ml; repaint(); }
        void insertTextAtCaret (std::string_view s);
        void clear() { setText ({}, true); }

        std::function<void()> onTextChange;
        std::function<void()> onReturnKey;
        std::function<void()> onEscapeKey;

        void paint (Canvas& g) override;
        void mouseDown (const MouseEvent& e) override;
        bool keyPressed (const KeyEvent& e) override;

    private:
        std::string text;
        std::string emptyText;
        Colour emptyColour { 0xff6e7685u };
        const FontFace* font = nullptr;
        size_t caretPos = 0;
        bool readOnly = false;
        bool multiLine = false;
        bool focused = false;
    };

    //==========================================================================
    class ScrollBar : public Component
    {
    public:
        explicit ScrollBar (bool isVertical = true);

        void setRangeLimits (double minimum, double maximum);
        void setCurrentRange (double start, double size, bool notify = true);
        [[nodiscard]] double getCurrentRangeStart() const noexcept { return rangeStart; }
        [[nodiscard]] double getCurrentRangeSize() const noexcept  { return rangeSize; }

        std::function<void (double)> onScroll;

        void paint (Canvas& g) override;
        void mouseDown (const MouseEvent& e) override;
        void mouseDrag (const MouseEvent& e) override;

    private:
        bool vertical = true;
        double minLim = 0.0, maxLim = 1.0;
        double rangeStart = 0.0, rangeSize = 1.0;
        double dragStartVal = 0.0;
        Point<float> dragStartPos;
    };

    //==========================================================================
    class Viewport : public Component
    {
    public:
        Viewport();

        void setViewedComponent (Component* content);
        [[nodiscard]] Component* getViewedComponent() const noexcept { return viewed; }
        void setViewPosition (int x, int y);
        [[nodiscard]] Point<int> getViewPosition() const noexcept { return { viewX, viewY }; }

        void resized() override;
        void mouseWheelMove (const MouseWheelEvent& e) override;

    private:
        Component* viewed = nullptr;
        ScrollBar vBar { true };
        ScrollBar hBar { false };
        int viewX = 0, viewY = 0;
        void updateScrollBars();
    };

    //==========================================================================
    class ListBoxModel
    {
    public:
        virtual ~ListBoxModel() = default;
        virtual int getNumRows() = 0;
        virtual void paintListBoxItem (int rowNumber, Canvas& g, int width, int height, bool rowIsSelected) = 0;
        virtual void listBoxItemClicked (int, const MouseEvent&) {}
        virtual void selectedRowsChanged (int) {}
    };

    class ListBox : public Component
    {
    public:
        explicit ListBox (ListBoxModel* m = nullptr);

        void setModel (ListBoxModel* m) { model = m; updateContent(); }
        void setRowHeight (int h) { rowHeight = max (12, h); updateContent(); }
        [[nodiscard]] int getRowHeight() const noexcept { return rowHeight; }
        void selectRow (int row, bool notify = true);
        [[nodiscard]] int getSelectedRow() const noexcept { return selectedRow; }
        void updateContent() { repaint(); }

        void paint (Canvas& g) override;
        void mouseDown (const MouseEvent& e) override;
        void mouseWheelMove (const MouseWheelEvent& e) override;

    private:
        ListBoxModel* model = nullptr;
        int rowHeight = 24;
        int selectedRow = -1;
        int scrollY = 0;
    };

    //==========================================================================
    class TabbedComponent : public Component
    {
    public:
        explicit TabbedComponent (const FontFace* fontFace = nullptr);

        void addTab (std::string tabName, Component* content);
        void setCurrentTabIndex (int idx);
        [[nodiscard]] int getCurrentTabIndex() const noexcept { return currentIdx; }
        [[nodiscard]] int getNumTabs() const noexcept         { return static_cast<int> (tabs.size()); }

        std::function<void (int)> onTabChanged;

        void paint (Canvas& g) override;
        void resized() override;
        void mouseDown (const MouseEvent& e) override;

    private:
        struct Tab { std::string name; Component* content = nullptr; };
        std::vector<Tab> tabs;
        int currentIdx = -1;
        int tabBarHeight = 28;
        const FontFace* font = nullptr;
    };

    //==========================================================================
    class PopupMenu
    {
    public:
        struct Item
        {
            int itemId = 0;
            std::string text;
            bool enabled = true;
            bool ticked = false;
            bool isSeparator = false;
            std::function<void()> action;
        };

        void addItem (int itemId, std::string text, bool enabled = true, bool ticked = false);
        void addItem (std::string text, std::function<void()> callback, bool enabled = true, bool ticked = false);
        void addSeparator();
        void clear() { items.clear(); }
        [[nodiscard]] int getNumItems() const noexcept { return static_cast<int> (items.size()); }
        [[nodiscard]] const std::vector<Item>& getItems() const noexcept { return items; }

        /** Programmatically invokes an item by ID (also used by headless tests & popup view). */
        bool triggerItem (int itemId) const;

    private:
        std::vector<Item> items;
    };

    //==========================================================================
    class GroupComponent : public Component
    {
    public:
        explicit GroupComponent (std::string titleText = {}, const FontFace* fontFace = nullptr);
        void setText (std::string t) { text = std::move (t); repaint(); }
        void paint (Canvas& g) override;

    private:
        std::string text;
        const FontFace* font = nullptr;
    };

    //==========================================================================
    /** Clean-room command & keyboard shortcut dispatcher (replaces ApplicationCommandManager). */
    class CommandManager
    {
    public:
        struct CommandInfo
        {
            int commandId = 0;
            std::string name;
            std::string category;
            int defaultKeyCode = 0;
            uint8_t defaultMods = 0;
            std::function<void()> handler;
        };

        void registerCommand (CommandInfo info);
        bool invoke (int commandId) const;
        bool handleKeyPress (const KeyEvent& e) const;
        [[nodiscard]] const std::map<int, CommandInfo>& allCommands() const noexcept { return commands; }

    private:
        std::map<int, CommandInfo> commands;
    };
}
