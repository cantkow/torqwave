#pragma once

#include "tq/Events.h"
#include "tq/Font.h"
#include "tq/Graphics.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tq
{
    struct ModifierKeys
    {
        uint8_t bits = 0;
        static constexpr uint8_t shift   = 1u << 0;
        static constexpr uint8_t ctrl    = 1u << 1;
        static constexpr uint8_t alt     = 1u << 2;
        static constexpr uint8_t command = 1u << 3;
        static constexpr uint8_t leftBtn = 1u << 4;
        static constexpr uint8_t rightBtn = 1u << 5;

        [[nodiscard]] bool isShiftDown() const noexcept   { return (bits & shift) != 0; }
        [[nodiscard]] bool isCtrlDown() const noexcept    { return (bits & ctrl) != 0; }
        [[nodiscard]] bool isAltDown() const noexcept     { return (bits & alt) != 0; }
        [[nodiscard]] bool isCommandDown() const noexcept { return (bits & command) != 0; }
        [[nodiscard]] bool isRightButton() const noexcept { return (bits & rightBtn) != 0; }
    };

    struct MouseEvent
    {
        Point<float> position;
        Point<float> downPosition;
        ModifierKeys mods;
        int clickCount = 1;
    };

    struct MouseWheelEvent
    {
        Point<float> position;
        float deltaX = 0.0f;
        float deltaY = 0.0f;
        ModifierKeys mods;
    };

    struct KeyEvent
    {
        int keyCode = 0;
        uint32_t unicodeChar = 0;
        ModifierKeys mods;
    };

    //==========================================================================
    /** Clean-room Design G1 UI Component base class (tree, layout, hit-testing, input, offscreen & native rendering). */
    class Component
    {
    public:
        Component() = default;
        virtual ~Component();

        Component (const Component&) = delete;
        Component& operator= (const Component&) = delete;

        void setName (std::string n) { name = std::move (n); }
        [[nodiscard]] const std::string& getName() const noexcept { return name; }

        void setBounds (Rect<int> r);
        void setBounds (int x, int y, int w, int h) { setBounds ({ x, y, w, h }); }
        [[nodiscard]] Rect<int> getBounds() const noexcept      { return bounds; }
        [[nodiscard]] Rect<int> getLocalBounds() const noexcept { return { 0, 0, bounds.w, bounds.h }; }
        [[nodiscard]] int getWidth() const noexcept             { return bounds.w; }
        [[nodiscard]] int getHeight() const noexcept            { return bounds.h; }

        void setVisible (bool shouldBeVisible);
        [[nodiscard]] bool isVisible() const noexcept { return visible; }

        void setEnabled (bool shouldBeEnabled) { enabled = shouldBeEnabled; repaint(); }
        [[nodiscard]] bool isEnabled() const noexcept { return enabled; }

        void addChildComponent (Component* child);
        void addAndMakeVisible (Component* child);
        void removeChildComponent (Component* child);
        [[nodiscard]] Component* getParentComponent() const noexcept { return parent; }
        [[nodiscard]] const std::vector<Component*>& getChildren() const noexcept { return children; }

        virtual void paint (Canvas&) {}
        virtual void paintOverChildren (Canvas&) {}
        virtual void resized() {}

        virtual void mouseEnter (const MouseEvent&) {}
        virtual void mouseExit (const MouseEvent&) {}
        virtual void mouseDown (const MouseEvent&) {}
        virtual void mouseDrag (const MouseEvent&) {}
        virtual void mouseUp (const MouseEvent&) {}
        virtual void mouseWheelMove (const MouseWheelEvent&) {}
        virtual bool keyPressed (const KeyEvent&) { return false; }

        void repaint();
        [[nodiscard]] bool needsRepaint() const noexcept { return dirty; }

        /** Hit-tests this component tree in local coordinates. */
        [[nodiscard]] Component* findComponentAt (Point<float> localPt);

        /** Renders this entire visible component subtree into target Canvas. */
        void renderSubtree (Canvas& g);

        /** Convenience headless render to an ImageBuffer (used by tests & native window blit). */
        void renderToImage (ImageBuffer& target, float scaleFactor = 1.0f);

        std::function<void()> onNeedsHostRepaint;

    protected:
        void markClean() noexcept { dirty = false; }

    private:
        std::string name;
        Rect<int> bounds;
        bool visible = false;
        bool enabled = true;
        bool dirty = true;
        Component* parent = nullptr;
        std::vector<Component*> children;
    };

    //==========================================================================
    /** Design G1 Core UI Theme & Standard Widgets (zero OS native widget dependencies). */
    struct UiPalette
    {
        Colour base       { 0xff14161au };
        Colour surface    { 0xff1c1f25u };
        Colour raised     { 0xff262a32u };
        Colour hover      { 0xff323842u };
        Colour line       { 0xff3a404cu };
        Colour text       { 0xffe6e9efu };
        Colour dimText    { 0xff9aa3b2u };
        Colour brandOrange { 0xffff5c1fu };
    };

    class Label : public Component
    {
    public:
        explicit Label (std::string textValue = {}, const FontFace* fontFace = nullptr);

        void setText (std::string t);
        [[nodiscard]] const std::string& getText() const noexcept { return text; }
        void setFont (const FontFace* f, float sizePx = 13.0f) { font = f; fontSize = sizePx; repaint(); }
        void setTextColour (Colour c) { colour = c; repaint(); }

        void paint (Canvas& g) override;

    private:
        std::string text;
        const FontFace* font = nullptr;
        float fontSize = 13.0f;
        Colour colour { 0xffe6e9efu };
    };

    class TextButton : public Component
    {
    public:
        explicit TextButton (std::string label = {}, const FontFace* fontFace = nullptr);

        void setButtonText (std::string t) { text = std::move (t); repaint(); }
        [[nodiscard]] const std::string& getButtonText() const noexcept { return text; }
        void setToggleState (bool on) { toggled = on; repaint(); }
        [[nodiscard]] bool getToggleState() const noexcept { return toggled; }
        void setClickingTogglesState (bool shouldToggle) { clickingToggles = shouldToggle; }

        std::function<void()> onClick;

        void paint (Canvas& g) override;
        void mouseEnter (const MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const MouseEvent&) override  { hovered = false; down = false; repaint(); }
        void mouseDown (const MouseEvent&) override  { if (isEnabled()) { down = true; repaint(); } }
        void mouseUp (const MouseEvent& e) override;

    private:
        std::string text;
        const FontFace* font = nullptr;
        bool hovered = false, down = false, toggled = false, clickingToggles = false;
    };

    class Slider : public Component
    {
    public:
        enum class Style { linearHorizontal, linearVertical, rotary };

        explicit Slider (Style s = Style::linearHorizontal);

        void setRange (double minVal, double maxVal);
        void setValue (double v, bool notify = true);
        [[nodiscard]] double getValue() const noexcept { return value; }

        std::function<void (double)> onValueChange;

        void paint (Canvas& g) override;
        void mouseDown (const MouseEvent& e) override;
        void mouseDrag (const MouseEvent& e) override;

    private:
        Style style;
        double minValue = 0.0, maxValue = 1.0, value = 0.0;
        double dragStartVal = 0.0;
        Point<float> dragStartPos;

        void updateFromMouse (const MouseEvent& e);
    };

    //==========================================================================
    /** Clean-room native OS top-level window hosting a root tq::Component via Design G1 framebuffer blit,
        plus native child-view embedding (NSView* / HWND / X11 Window) for AU/VST3/LV2/CLAP editors. */
    class NativeWindow
    {
    public:
        NativeWindow (std::string title, int width, int height, bool headless = false);
        ~NativeWindow();

        NativeWindow (const NativeWindow&) = delete;
        NativeWindow& operator= (const NativeWindow&) = delete;

        void setContentComponent (Component* root);
        void setVisible (bool visible);
        void setTitle (std::string_view title);
        void presentNow();

        /** Opaque native host view handle (NSView* on macOS). */
        [[nodiscard]] void* nativeViewHandle() const noexcept;

        /** Embeds a third-party plugin's native child view inside this window at the given rect. */
        void attachNativeChildView (void* childHandle, Rect<int> bounds);

        std::function<void()> onCloseRequested;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
