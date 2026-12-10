#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqThreads.h"
#include "torq/TorqIo.h"
#include "torq/TorqEvents.h"
#include "torq/TorqAudio.h"
#include "torq/TorqPlugins.h"
#include "torq/TorqGraphics.h"
#include "tq/Gui.h"
#include "tq/VideoPlayer.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace torq
{
    class Component;
    class Button;
    class TextButton;
    class ToggleButton;
    class Label;
    class Slider;
    class ComboBox;
    class TextEditor;
    class ScrollBar;
    class PopupMenu;
    class LookAndFeel;

    //==========================================================================
    // MouseCursor, MouseInputSource, MouseEvent, MouseWheelDetails, ModalCallbackFunction
    struct MouseCursor
    {
        enum StandardCursorType
        {
            NormalCursor = 0, WaitCursor, IBeamCursor, CrosshairCursor,
            CopyingCursor, PointingHandCursor, DraggingHandCursor,
            LeftRightResizeCursor, UpDownResizeCursor, UpDownLeftRightResizeCursor,
            TopEdgeResizeCursor, BottomEdgeResizeCursor, LeftEdgeResizeCursor, RightEdgeResizeCursor,
            TopLeftCornerResizeCursor, TopRightCornerResizeCursor,
            BottomLeftCornerResizeCursor, BottomRightCornerResizeCursor,
            NoCursor
        };
        StandardCursorType type = NormalCursor;
        bool custom = false;
        Image customImg;
        int hotSpotX = 0, hotSpotY = 0;
        float scaleFactor = 1.0f;
        constexpr MouseCursor (StandardCursorType t = NormalCursor) noexcept : type (t), custom (false) {}
        MouseCursor (const Image& img, int hx, int hy, float scale = 1.0f) noexcept
            : type (NormalCursor), custom (img.isValid()), customImg (img), hotSpotX (hx), hotSpotY (hy),
              scaleFactor (scale > 0.1f ? scale : 1.0f) {}
        MouseCursor (const ScaledImage& img, Point<int> hs) noexcept
            : type (NormalCursor), custom (img.isValid()), customImg (img.getImage()), hotSpotX (hs.x), hotSpotY (hs.y),
              scaleFactor (img.getScale() > 0.1 ? static_cast<float> (img.getScale()) : 1.0f) {}
        bool operator== (const MouseCursor& o) const noexcept
        {
            return type == o.type && custom == o.custom
                   && (! custom || (hotSpotX == o.hotSpotX && hotSpotY == o.hotSpotY && approximatelyEqual (scaleFactor, o.scaleFactor, 1.0e-3f)));
        }
        bool operator!= (const MouseCursor& o) const noexcept { return ! (*this == o); }
    };

    class MouseInputSource
    {
    public:
        enum InputSourceType { mouse = 0, touch, pen };
        static constexpr float defaultPressure    = 0.0f;
        static constexpr float defaultOrientation = 0.0f;
        static constexpr float defaultRotation    = 0.0f;
        static constexpr float defaultTiltX       = 0.0f;
        static constexpr float defaultTiltY       = 0.0f;
        [[nodiscard]] int getIndex() const noexcept { return 0; }
        [[nodiscard]] InputSourceType getType() const noexcept { return mouse; }
        [[nodiscard]] bool isMouse() const noexcept { return true; }
        [[nodiscard]] Point<float> getScreenPosition() const noexcept { return screenPos; }
        [[nodiscard]] ModifierKeys getCurrentModifiers() const noexcept { return ModifierKeys::getCurrentModifiers(); }
        Point<float> screenPos;
    };

    struct MouseWheelDetails
    {
        float deltaX = 0.0f;
        float deltaY = 0.0f;
        bool isReversed = false;
        bool isSmooth = false;
        bool isInertial = false;
    };

    class MouseEvent
    {
    public:
        MouseInputSource source;
        Point<float> position;
        ModifierKeys mods;
        Component* eventComponent = nullptr;
        Component* originalComponent = nullptr;
        Time eventTime;
        Point<float> mouseDownPos;
        Point<float> mouseDownPosition;
        Time mouseDownTime;
        int numberOfClicks = 1;
        int x = 0;
        int y = 0;
        bool wasDraggedFlag = false;

        MouseEvent() = default;
        MouseEvent (MouseInputSource src, Point<float> pos, ModifierKeys m, float, float, float, float, float,
                    Component* evComp, Component* origComp, Time evTime, Point<float> downPos, Time downTime, int clicks, bool dragged)
            : source (src), position (pos), mods (m), eventComponent (evComp), originalComponent (origComp),
              eventTime (evTime), mouseDownPos (downPos), mouseDownPosition (downPos), mouseDownTime (downTime), numberOfClicks (clicks),
              x (roundToInt (pos.x)), y (roundToInt (pos.y)), wasDraggedFlag (dragged) {}

        [[nodiscard]] Point<int> getPosition() const noexcept { return { x, y }; }
        [[nodiscard]] Point<int> getMouseDownPosition() const noexcept { return mouseDownPos.roundToInt(); }
        [[nodiscard]] int getMouseDownX() const noexcept { return roundToInt (mouseDownPos.x); }
        [[nodiscard]] int getMouseDownY() const noexcept { return roundToInt (mouseDownPos.y); }
        [[nodiscard]] int getDistanceFromDragStartX() const noexcept { return x - getMouseDownX(); }
        [[nodiscard]] int getDistanceFromDragStartY() const noexcept { return y - getMouseDownY(); }
        [[nodiscard]] int getDistanceFromDragStart() const noexcept { return roundToInt (position.getDistanceFrom (mouseDownPos)); }
        [[nodiscard]] bool mouseWasClicked() const noexcept { return ! wasDraggedFlag && getDistanceFromDragStart() < 6; }
        [[nodiscard]] bool mouseWasDraggedSinceMouseDown() const noexcept { return wasDraggedFlag || getDistanceFromDragStart() >= 4; }
        [[nodiscard]] int getNumberOfClicks() const noexcept { return numberOfClicks; }
        [[nodiscard]] Point<int> getScreenPosition() const noexcept { return source.screenPos.roundToInt(); }
        [[nodiscard]] MouseEvent getEventRelativeTo (Component* other) const noexcept;
    };

    namespace ModalCallbackFunction
    {
        struct Callback
        {
            std::function<void (int)> fn;
            void modalStateFinished (int r) const { if (fn) fn (r); }
        };
        inline Callback* create (std::function<void (int)> f) { return new Callback { std::move (f) }; }
    }

    //==========================================================================
    // LookAndFeel, LookAndFeel_V4, Desktop, ComponentPeer
    class LookAndFeel
    {
    public:
        virtual ~LookAndFeel() = default;

        static void setDefaultLookAndFeel (LookAndFeel* lf) noexcept { defaultLaf() = lf; }
        static LookAndFeel& getDefaultLookAndFeel()
        {
            static LookAndFeel fallback;
            return defaultLaf() ? *defaultLaf() : fallback;
        }

        void setColour (int colourId, Colour c) { colours[colourId] = c; }
        [[nodiscard]] Colour findColour (int colourId) const
        {
            auto it = colours.find (colourId);
            return it != colours.end() ? it->second : Colour (0xff262a32u);
        }
        [[nodiscard]] bool isColourSpecified (int colourId) const { return colours.find (colourId) != colours.end(); }

        virtual void drawButtonBackground (Graphics& g, Button& button, const Colour& backgroundColour, bool highlighted, bool down);
        virtual void drawButtonText (Graphics&, TextButton&, bool, bool) {}
        virtual void drawToggleButton (Graphics& g, ToggleButton& button, bool highlighted, bool down);
        virtual void drawLinearSlider (Graphics& g, int x, int y, int width, int height, float sliderPos, float minSliderPos, float maxSliderPos, int style, Slider& slider);
        virtual void drawRotarySlider (Graphics& g, int x, int y, int width, int height, float sliderPosProportional, float rotaryStartAngle, float rotaryEndAngle, Slider& slider);
        virtual void drawSliderTextBox (Graphics&, Rectangle<int>, Slider&) {}
        virtual void drawComboBox (Graphics& g, int width, int height, bool isButtonDown, int buttonX, int buttonY, int buttonW, int buttonH, ComboBox& box);
        virtual void drawPopupMenuBackground (Graphics&, int, int) {}
        virtual void drawPopupMenuItem (Graphics&, const Rectangle<int>&, bool, bool, bool, bool, bool, const String&, const String&, const void*, const Colour*) {}
        template <typename OptionsT>
        void getIdealPopupMenuItemSizeWithOptions (const String& text, bool, int standardMenuItemHeight, int& idealWidth, int& idealHeight, const OptionsT&)
        {
            idealWidth = getPopupMenuFont().getStringWidth (text) + 32;
            idealHeight = standardMenuItemHeight > 0 ? standardMenuItemHeight : 22;
        }
        template <typename OptionsT>
        void drawPopupMenuBackgroundWithOptions (Graphics& g, int w, int h, const OptionsT&)
        {
            drawPopupMenuBackground (g, w, h);
        }
        template <typename OptionsT>
        void drawPopupMenuSectionHeaderWithOptions (Graphics& g, const Rectangle<int>& area, const String& sectionName, const OptionsT&)
        {
            g.setColour (Colour (0xff9aa3b2u));
            g.setFont (getPopupMenuFont().boldened());
            g.drawText (sectionName, area.reduced (8, 0), Justification::centredLeft);
        }
        template <typename ItemT, typename OptionsT>
        void drawPopupMenuItemWithOptions (Graphics& g, const Rectangle<int>& area, bool isHighlighted, const ItemT& item, const OptionsT&)
        {
            if (isHighlighted) { g.setColour (Colour (0xffff5c1fu)); g.fillRect (area); }
            g.setColour (isHighlighted ? Colours::white : Colour (0xffe6e9efu));
            g.setFont (getPopupMenuFont());
            g.drawText (item.text, area.reduced (8, 0), Justification::centredLeft);
        }
        virtual void drawLabel (Graphics&, Label&) {}
        virtual void drawScrollbar (Graphics& g, ScrollBar& bar, int x, int y, int width, int height, bool isVertical, int thumbStartPosition, int thumbSize, bool isMouseOver, bool isMouseDown);
        virtual void drawTextEditorOutline (Graphics& g, int width, int height, TextEditor& editor);
        virtual void fillTextEditorBackground (Graphics& g, int width, int height, TextEditor& editor);
        virtual Font getTextButtonFont (TextButton&, int) { return Font (13.0f); }
        virtual Font getLabelFont (Label&) { return Font (13.0f); }
        virtual Font getComboBoxFont (ComboBox&) { return Font (13.0f); }
        virtual Font getPopupMenuFont() { return Font (13.0f); }
        virtual Font getAlertWindowMessageFont() { return Font (13.0f); }
        virtual void drawTooltip (Graphics&, const String&, int, int) {}
        virtual Rectangle<int> getTooltipBounds (const String&, Point<int> screenPos, Rectangle<int>) { return { screenPos.x, screenPos.y, 120, 24 }; }

    private:
        std::map<int, Colour> colours;
        static LookAndFeel*& defaultLaf() noexcept { static LookAndFeel* p = nullptr; return p; }
    };

    class LookAndFeel_V4 : public LookAndFeel
    {
    public:
        struct ColourScheme
        {
            Colour windowBackground, widgetBackground, menuBackground, outline, defaultText,
                   defaultFill, highlightedText, highlightedFill, menuText;
            ColourScheme() = default;
            ColourScheme (Colour wb, Colour wgb, Colour mb, Colour ol, Colour dt,
                          Colour df, Colour ht, Colour hf, Colour mt) noexcept
                : windowBackground (wb), widgetBackground (wgb), menuBackground (mb), outline (ol),
                  defaultText (dt), defaultFill (df), highlightedText (ht), highlightedFill (hf), menuText (mt) {}
        };
        LookAndFeel_V4() = default;
        void setColourScheme (const ColourScheme& cs) { scheme = cs; }
        [[nodiscard]] const ColourScheme& getCurrentColourScheme() const noexcept { return scheme; }
    private:
        ColourScheme scheme;
    };

    class ComponentPeer
    {
    public:
        enum StyleFlags
        {
            windowAppearsOnTaskbar  = 1 << 0,
            windowIsTemporary       = 1 << 1,
            windowIgnoresMouseClicks = 1 << 2,
            windowHasTitleBar       = 1 << 3,
            windowIsResizable       = 1 << 4,
            windowHasMinimiseButton = 1 << 5,
            windowHasMaximiseButton = 1 << 6,
            windowHasCloseButton    = 1 << 7,
            windowHasDropShadow     = 1 << 8,
            windowRepaintedExplicitly = 1 << 9,
            windowIgnoresKeyPresses = 1 << 10,
            windowIsSemiTransparent = 1 << 11
        };
        virtual ~ComponentPeer() = default;
        [[nodiscard]] void* getNativeHandle() const noexcept { return nativeHandle; }
        void setNativeHandle (void* h) noexcept { nativeHandle = h; }
        [[nodiscard]] double getPlatformScaleFactor() const noexcept { return scaleFactor; }
        void setPlatformScaleFactor (double s) noexcept { scaleFactor = s; }

        virtual void setBounds (Rectangle<int>) {}
        virtual void setVisible (bool) {}
        virtual void setTitle (const String&) {}
        virtual void toFront (bool) {}
        virtual void repaint() {}
        virtual void repaint (Rectangle<int>) { repaint(); }
        virtual void setResizable (bool) {}
        virtual void setResizeLimits (int, int, int, int) {}
        virtual void setFullScreen (bool) {}
        [[nodiscard]] virtual bool isFullScreen() const { return false; }
        virtual void setAlwaysOnTop (bool) {}
        virtual void setMouseCursor (const MouseCursor&) {}
        virtual void setMinimised (bool) {}
        [[nodiscard]] virtual bool isMinimised() const { return false; }
        [[nodiscard]] virtual bool isFocused() const { return true; }

        static bool isDesktopGuiRunning() noexcept;
        static void setDesktopGuiEnabledForTesting (bool enabled);
        static void pumpNativeEventLoop (int milliseconds);
        static std::unique_ptr<ComponentPeer> createPlatformPeer (Component& owner, int styleFlags, void* nativeParent);

    protected:
        void* nativeHandle = nullptr;
        double scaleFactor = 1.0;
    };

    class Desktop
    {
    public:
        struct Display
        {
            Rectangle<int> totalArea { 0, 0, 1440, 900 };
            Rectangle<int> userArea  { 0, 25, 1440, 875 };
            Rectangle<int> userBounds { 0, 25, 1440, 875 };
            double scale = 1.0;
            bool isMain = true;
        };
        struct Displays
        {
            Array<Display> displays { Display {} };
            [[nodiscard]] const Display* getPrimaryDisplay() const noexcept { return displays.isEmpty() ? nullptr : &displays.getReference (0); }
            [[nodiscard]] const Display* getDisplayForRect (Rectangle<int> rect) const noexcept
            {
                if (displays.isEmpty()) return nullptr;
                const Display* best = &displays.getReference (0);
                int64 bestArea = -1;
                for (int i = 0; i < displays.size(); ++i)
                {
                    const auto& d = displays.getReference (i);
                    const auto inter = d.totalArea.getIntersection (rect);
                    const int64 a = static_cast<int64> (inter.getWidth()) * static_cast<int64> (inter.getHeight());
                    if (a > bestArea) { bestArea = a; best = &d; }
                }
                if (bestArea > 0) return best;
                return getDisplayForPoint (rect.getCentre());
            }
            [[nodiscard]] const Display* getDisplayForPoint (Point<int> pt) const noexcept
            {
                if (displays.isEmpty()) return nullptr;
                const Display* nearest = &displays.getReference (0);
                double bestDist = 1.0e30;
                for (int i = 0; i < displays.size(); ++i)
                {
                    const auto& d = displays.getReference (i);
                    if (d.totalArea.contains (pt)) return &d;
                    const double dx = static_cast<double> (pt.x - d.totalArea.getCentreX());
                    const double dy = static_cast<double> (pt.y - d.totalArea.getCentreY());
                    const double dist = dx * dx + dy * dy;
                    if (dist < bestDist) { bestDist = dist; nearest = &d; }
                }
                return nearest;
            }
            [[nodiscard]] Rectangle<int> getTotalBounds (bool userAreaOnly) const noexcept
            {
                Rectangle<int> total;
                for (int i = 0; i < displays.size(); ++i)
                {
                    const auto& d = displays.getReference (i);
                    total = total.getUnion (userAreaOnly ? d.userArea : d.totalArea);
                }
                return total.isEmpty() ? Rectangle<int> (0, 0, 1440, 900) : total;
            }
        };

        static Desktop& getInstance() { static Desktop d; return d; }
        void setGlobalScaleFactor (float s) noexcept { scaleFactor = jmax (0.5f, s); }
        [[nodiscard]] float getGlobalScaleFactor() const noexcept { return scaleFactor; }
        void refreshPlatformDisplays();
        [[nodiscard]] const Displays& getDisplays() const noexcept
        {
            const_cast<Desktop*> (this)->refreshPlatformDisplays();
            return disp;
        }
        [[nodiscard]] Displays& mutableDisplays() noexcept { return disp; }
        [[nodiscard]] MouseInputSource getMainMouseSource() const noexcept { return mainMouse; }
        void setMainMousePosition (Point<float> p) noexcept { mainMouse.screenPos = p; }
        [[nodiscard]] static Point<int> getMousePosition() noexcept { return getInstance().mainMouse.screenPos.roundToInt(); }
        [[nodiscard]] int getNumComponents() const noexcept { return static_cast<int> (topLevel.size()); }
        [[nodiscard]] Component* getComponent (int i) const noexcept { return isPositiveAndBelow (i, getNumComponents()) ? topLevel[static_cast<size_t> (i)] : nullptr; }
        void registerTopLevel (Component* c) { if (c && std::find (topLevel.begin(), topLevel.end(), c) == topLevel.end()) topLevel.push_back (c); }
        void unregisterTopLevel (Component* c) { topLevel.erase (std::remove (topLevel.begin(), topLevel.end(), c), topLevel.end()); }
        [[nodiscard]] LookAndFeel& getDefaultLookAndFeel() { return LookAndFeel::getDefaultLookAndFeel(); }
        void setDefaultLookAndFeel (LookAndFeel* lf) { LookAndFeel::setDefaultLookAndFeel (lf); }
        void setScreenSaverEnabled (bool) {}

    private:
        float scaleFactor = 1.0f;
        Displays disp;
        MouseInputSource mainMouse;
        std::vector<Component*> topLevel;
    };

    //==========================================================================
    // ComponentListener, SettableTooltipClient, Component (Design G1 tree)
    class ComponentListener
    {
    public:
        virtual ~ComponentListener() = default;
        virtual void componentMovedOrResized (Component&, bool, bool) {}
        virtual void componentVisibilityChanged (Component&) {}
        virtual void componentBeingDeleted (Component&) {}
        virtual void componentParentHierarchyChanged (Component&) {}
    };

    class SettableTooltipClient
    {
    public:
        virtual ~SettableTooltipClient() = default;
        virtual void setTooltip (const String& t) { tooltip = t; }
        [[nodiscard]] virtual String getTooltip() { return tooltip; }
    private:
        String tooltip;
    };

    class MouseListener
    {
    public:
        virtual ~MouseListener() = default;
        virtual void mouseMove (const MouseEvent&) {}
        virtual void mouseEnter (const MouseEvent&) {}
        virtual void mouseExit (const MouseEvent&) {}
        virtual void mouseDown (const MouseEvent&) {}
        virtual void mouseDrag (const MouseEvent&) {}
        virtual void mouseUp (const MouseEvent&) {}
        virtual void mouseDoubleClick (const MouseEvent&) {}
        virtual void mouseWheelMove (const MouseEvent&, const MouseWheelDetails&) {}
        virtual void mouseMagnify (const MouseEvent&, float) {}
    };

    class Component : public MouseListener
    {
        TORQ_DECLARE_WEAK_REFERENCEABLE (Component)
    public:
        template <typename ComponentType = Component>
        class SafePointer
        {
        public:
            SafePointer() = default;
            SafePointer (std::nullptr_t) noexcept {}
            SafePointer (ComponentType* c) : ref (c) {}
            SafePointer& operator= (ComponentType* c) { ref = c; return *this; }
            SafePointer& operator= (std::nullptr_t) noexcept { ref = nullptr; return *this; }
            [[nodiscard]] ComponentType* getComponent() const noexcept { return ref.get(); }
            [[nodiscard]] ComponentType* get() const noexcept          { return ref.get(); }
            [[nodiscard]] operator ComponentType*() const noexcept     { return ref.get(); }
            [[nodiscard]] ComponentType* operator->() const noexcept   { return ref.get(); }
            [[nodiscard]] ComponentType& operator*() const noexcept    { return *ref.get(); }
            [[nodiscard]] explicit operator bool() const noexcept      { return ref.get() != nullptr; }
            void deleteAndZero() { if (auto* p = ref.get()) { ref = nullptr; delete p; } }
            bool operator== (const SafePointer& o) const noexcept { return ref.get() == o.ref.get(); }
            bool operator!= (const SafePointer& o) const noexcept { return ref.get() != o.ref.get(); }
            bool operator== (const ComponentType* p) const noexcept { return ref.get() == p; }
            bool operator!= (const ComponentType* p) const noexcept { return ref.get() != p; }
            bool operator== (std::nullptr_t) const noexcept { return ref.get() == nullptr; }
            bool operator!= (std::nullptr_t) const noexcept { return ref.get() != nullptr; }
        private:
            WeakReference<ComponentType> ref;
        };
        Component() = default;
        explicit Component (const String& n) : compName (n) {}
        ~Component() override
        {
            if (focusedComponent() == this) focusedComponent() = nullptr;
            if (hoveredComponent() == this) hoveredComponent() = nullptr;
            if (pressedComponent() == this) pressedComponent() = nullptr;
            peer.reset();
            for (auto* l : compListeners) l->componentBeingDeleted (*this);
            Desktop::getInstance().unregisterTopLevel (this);
            if (parent) parent->removeChildComponent (this);
            for (auto* c : children) c->parent = nullptr;
        }

        Component (const Component&) = delete;
        Component& operator= (const Component&) = delete;

        void setName (const String& n) { compName = n; if (peer) peer->setTitle (compName); }
        [[nodiscard]] const String& getName() const noexcept { return compName; }
        void setComponentID (const String& id) { compId = id; }
        [[nodiscard]] const String& getComponentID() const noexcept { return compId; }

        void setBounds (Rectangle<int> r)
        {
            const bool moved = (r.getX() != bounds.getX() || r.getY() != bounds.getY());
            const bool resizedFlag = (r.getWidth() != bounds.getWidth() || r.getHeight() != bounds.getHeight());
            bounds = r;
            if (peer && (moved || resizedFlag)) peer->setBounds (bounds);
            if (moved) this->moved();
            if (resizedFlag) resized();
            if (moved || resizedFlag)
            {
                if (parent) parent->childBoundsChanged (this);
                for (auto* l : compListeners) l->componentMovedOrResized (*this, moved, resizedFlag);
                repaint();
            }
        }
        void setBounds (int x, int y, int w, int h) { setBounds ({ x, y, w, h }); }
        void setSize (int w, int h) { setBounds (bounds.withSize (w, h)); }
        void setTopLeftPosition (int x, int y) { setBounds (bounds.withPosition (x, y)); }
        void setTopLeftPosition (Point<int> p) { setTopLeftPosition (p.x, p.y); }
        void setCentrePosition (int cx, int cy) { setBounds (bounds.withCentre ({ cx, cy })); }
        void centreWithSize (int w, int h)
        {
            const auto& displays = Desktop::getInstance().getDisplays();
            const Desktop::Display* d = nullptr;
            if (parent == nullptr)
            {
                Component* ref = nullptr;
                auto& desk = Desktop::getInstance();
                for (int i = 0; i < desk.getNumComponents(); ++i)
                {
                    auto* c = desk.getComponent (i);
                    if (c == nullptr || c == this || ! c->isVisible() || c->getBounds().isEmpty())
                        continue;
                    if (c->isActiveWindow()) { ref = c; break; }
                    if (ref == nullptr) ref = c;
                }
                if (ref != nullptr)
                    d = displays.getDisplayForRect (ref->getScreenBounds());
            }
            if (d == nullptr) d = displays.getPrimaryDisplay();
            const auto area = d ? d->userArea : Rectangle<int> (0, 25, 1440, 875);
            const Rectangle<int> r (area.getX() + (area.getWidth() - w) / 2,
                                    area.getY() + (area.getHeight() - h) / 2, w, h);
            setBounds (r.constrainedWithin (area));
        }
        void centreAroundComponent (Component* target, int w, int h)
        {
            if (target == nullptr) { centreWithSize (w, h); return; }
            const auto* ref = target->getTopLevelComponent();
            auto refBounds = (ref != nullptr && ! ref->getScreenBounds().isEmpty()) ? ref->getScreenBounds() : target->getScreenBounds();
            if (refBounds.isEmpty()) { centreWithSize (w, h); return; }
            const auto* d = Desktop::getInstance().getDisplays().getDisplayForRect (refBounds);
            const auto area = d ? d->userArea : Rectangle<int> (0, 25, 1440, 875);
            const Rectangle<int> r (refBounds.getCentreX() - w / 2, refBounds.getCentreY() - h / 2, w, h);
            setBounds (r.constrainedWithin (area));
        }

        [[nodiscard]] Rectangle<int> getBounds() const noexcept      { return bounds; }
        [[nodiscard]] Rectangle<int> getBoundsInParent() const noexcept { return bounds; }
        [[nodiscard]] Rectangle<int> getLocalBounds() const noexcept { return { 0, 0, bounds.getWidth(), bounds.getHeight() }; }
        [[nodiscard]] int getX() const noexcept      { return bounds.getX(); }
        [[nodiscard]] int getY() const noexcept      { return bounds.getY(); }
        [[nodiscard]] int getWidth() const noexcept  { return bounds.getWidth(); }
        [[nodiscard]] int getHeight() const noexcept { return bounds.getHeight(); }
        [[nodiscard]] int getRight() const noexcept  { return bounds.getRight(); }
        [[nodiscard]] int getBottom() const noexcept { return bounds.getBottom(); }
        [[nodiscard]] Point<int> getPosition() const noexcept { return bounds.getPosition(); }

        [[nodiscard]] AffineTransform localToParentTransform() const noexcept
        {
            const auto tr = AffineTransform::translation (static_cast<float> (bounds.getX()), static_cast<float> (bounds.getY()));
            return transform.isIdentity() ? tr : tr.followedBy (transform);
        }
        [[nodiscard]] Point<float> localPointToParent (Point<float> pt) const noexcept
        {
            const Point<float> shifted { pt.x + static_cast<float> (bounds.getX()), pt.y + static_cast<float> (bounds.getY()) };
            return transform.isIdentity() ? shifted : Point<float> (transform.transformPoint (shifted));
        }
        [[nodiscard]] Point<float> parentPointToLocal (Point<float> pt) const noexcept
        {
            const Point<float> un = transform.isIdentity() ? pt : Point<float> (transform.inverted().transformPoint (pt));
            return { un.x - static_cast<float> (bounds.getX()), un.y - static_cast<float> (bounds.getY()) };
        }
        [[nodiscard]] Point<float> localPointToGlobalFloat (Point<float> pt) const noexcept
        {
            Point<float> p = pt;
            for (const Component* c = this; c != nullptr; c = c->parent)
                p = (c->parent != nullptr) ? c->localPointToParent (p) : (p + c->bounds.getPosition().toFloat());
            return p;
        }
        [[nodiscard]] Point<float> globalPointToLocalFloat (Point<float> pt) const noexcept
        {
            const Component* chain[32];
            int depth = 0;
            for (const Component* c = this; c != nullptr && depth < 32; c = c->parent)
                chain[depth++] = c;
            Point<float> p = pt;
            for (int i = depth - 1; i >= 0; --i)
            {
                const Component* c = chain[i];
                p = (c->parent != nullptr) ? c->parentPointToLocal (p) : (p - c->bounds.getPosition().toFloat());
            }
            return p;
        }
        [[nodiscard]] Point<int> localPointToGlobal (Point<int> pt) const noexcept
        {
            return localPointToGlobalFloat (pt.toFloat()).roundToInt();
        }
        [[nodiscard]] Point<int> getLocalPoint (const Component* source, Point<int> pt) const noexcept
        {
            return getLocalPoint (source, pt.toFloat()).roundToInt();
        }
        [[nodiscard]] Point<float> getLocalPoint (const Component* source, Point<float> pt) const noexcept
        {
            const Point<float> g = source ? source->localPointToGlobalFloat (pt) : pt;
            return globalPointToLocalFloat (g);
        }
        [[nodiscard]] bool contains (Point<int> pt) const noexcept
        {
            return pt.x >= 0 && pt.y >= 0 && pt.x < bounds.getWidth() && pt.y < bounds.getHeight();
        }
        [[nodiscard]] bool contains (Point<float> pt) const noexcept
        {
            return pt.x >= 0.0f && pt.y >= 0.0f && pt.x < static_cast<float> (bounds.getWidth()) && pt.y < static_cast<float> (bounds.getHeight());
        }
        [[nodiscard]] Component* getComponentAt (int x, int y)
        {
            if (! visible || ! contains (Point<int> { x, y })) return nullptr;
            if (interceptsChildClicks)
            {
                for (int i = static_cast<int> (children.size()) - 1; i >= 0; --i)
                {
                    auto* c = children[static_cast<size_t> (i)];
                    if (! c->isVisible()) continue;
                    const auto lp = c->parentPointToLocal ({ static_cast<float> (x), static_cast<float> (y) }).roundToInt();
                    if (auto* hit = c->getComponentAt (lp.x, lp.y))
                        return hit;
                }
            }
            return hitTest (x, y) ? this : nullptr;
        }
        [[nodiscard]] Component* getComponentAt (Point<int> p) { return getComponentAt (p.x, p.y); }
        [[nodiscard]] Rectangle<int> localAreaToGlobal (Rectangle<int> area) const noexcept
        {
            return area.withPosition (localPointToGlobal (area.getPosition()));
        }
        [[nodiscard]] Rectangle<int> getLocalArea (const Component* source, Rectangle<int> area) const noexcept
        {
            return area.withPosition (getLocalPoint (source, area.getPosition()));
        }
        void setTransform (const AffineTransform& t) noexcept { transform = t; repaint(); }
        [[nodiscard]] AffineTransform getTransform() const noexcept { return transform; }
        [[nodiscard]] Rectangle<int> getScreenBounds() const noexcept { return bounds.withPosition (localPointToGlobal ({ 0, 0 })); }
        [[nodiscard]] Point<int> getScreenPosition() const noexcept   { return localPointToGlobal ({ 0, 0 }); }
        [[nodiscard]] int getScreenX() const noexcept { return getScreenBounds().getX(); }
        [[nodiscard]] int getScreenY() const noexcept { return getScreenBounds().getY(); }

        virtual void setVisible (bool shouldBeVisible)
        {
            if (visible == shouldBeVisible) return;
            visible = shouldBeVisible;
            if (! visible)
            {
                if (auto* f = focusedComponent(); f != nullptr)
                {
                    for (auto* p = f; p != nullptr; p = p->parent)
                        if (p == this) { f->giveAwayKeyboardFocus(); break; }
                }
            }
            if (peer) peer->setVisible (visible);
            visibilityChanged();
            for (auto* l : compListeners) l->componentVisibilityChanged (*this);
            repaint();
        }
        [[nodiscard]] bool isVisible() const noexcept { return visible; }
        [[nodiscard]] bool isShowing() const noexcept
        {
            for (const Component* c = this; c != nullptr; c = c->parent) if (! c->visible) return false;
            return true;
        }
        void setEnabled (bool e) { if (enabled != e) { enabled = e; enablementChanged(); repaint(); } }
        [[nodiscard]] bool isEnabled() const noexcept { return enabled; }
        void setOpaque (bool o) noexcept { opaque = o; }
        [[nodiscard]] bool isOpaque() const noexcept { return opaque; }
        void setAlpha (float a) noexcept { alpha = jlimit (0.0f, 1.0f, a); repaint(); }
        [[nodiscard]] float getAlpha() const noexcept { return alpha; }
        void setInterceptsMouseClicks (bool allow, bool allowChildren) noexcept { interceptsClicks = allow; interceptsChildClicks = allowChildren; }
        void setWantsKeyboardFocus (bool w) noexcept { wantsFocus = w; }
        [[nodiscard]] bool getWantsKeyboardFocus() const noexcept { return wantsFocus; }
        void setMouseClickGrabsKeyboardFocus (bool b) noexcept { mouseClickGrabsFocus = b; }
        [[nodiscard]] bool getMouseClickGrabsKeyboardFocus() const noexcept { return mouseClickGrabsFocus; }
        void setFocusContainerType (int) noexcept {}
        void setAlwaysOnTop (bool onTop) noexcept { alwaysOnTop = onTop; if (peer) peer->setAlwaysOnTop (onTop); }
        [[nodiscard]] bool isAlwaysOnTop() const noexcept { return alwaysOnTop; }
        void setMouseCursor (const MouseCursor& c) noexcept
        {
            cursor = c;
            if (auto* top = getTopLevelComponent(); top && top->peer && hoveredComponent() == this)
                top->peer->setMouseCursor (c);
        }
        [[nodiscard]] MouseCursor getMouseCursor() const noexcept { return cursor; }
        void setTitle (const String& t) { accessibleTitle = t; }
        [[nodiscard]] const String& getTitle() const noexcept { return accessibleTitle; }
        void setDescription (const String& d) { accessibleDesc = d; }
        void setHelpText (const String& h) { helpText = h; }
        void setBufferedToImage (bool) noexcept {}
        void setRepaintsOnMouseActivity (bool) noexcept {}

        void grabKeyboardFocus()
        {
            if (auto* prev = focusedComponent(); prev != this)
            {
                focusedComponent() = this;
                if (prev) prev->focusLost (0);
                focusGained (0);
            }
        }
        void giveAwayKeyboardFocus() { if (focusedComponent() == this) { focusedComponent() = nullptr; focusLost (0); } }
        [[nodiscard]] bool hasKeyboardFocus (bool includeChildren) const noexcept
        {
            auto* f = focusedComponent();
            if (f == this) return true;
            if (includeChildren && f)
                for (auto* p = f->parent; p != nullptr; p = p->parent) if (p == this) return true;
            return false;
        }
        [[nodiscard]] static Component* getCurrentlyFocusedComponent() noexcept { return focusedComponent(); }

        void addChildComponent (Component* child, int zOrder = -1)
        {
            if (! child || child == this) return;
            if (child->parent) child->parent->removeChildComponent (child);
            child->parent = this;
            if (zOrder < 0 || zOrder >= static_cast<int> (children.size())) children.push_back (child);
            else children.insert (children.begin() + zOrder, child);
            child->parentHierarchyChanged();
            repaint();
        }
        void addChildComponent (Component& child, int zOrder = -1) { addChildComponent (&child, zOrder); }
        void addAndMakeVisible (Component* child, int zOrder = -1) { if (child) { child->setVisible (true); addChildComponent (child, zOrder); } }
        void addAndMakeVisible (Component& child, int zOrder = -1) { addAndMakeVisible (&child, zOrder); }
        void removeChildComponent (Component* child)
        {
            if (! child) return;
            children.erase (std::remove (children.begin(), children.end(), child), children.end());
            if (child->parent == this) child->parent = nullptr;
            repaint();
        }
        void removeAllChildren()
        {
            for (auto* c : children) c->parent = nullptr;
            children.clear();
            repaint();
        }
        void toFront (bool setFocus)
        {
            if (parent)
            {
                auto& sibs = parent->children;
                sibs.erase (std::remove (sibs.begin(), sibs.end(), this), sibs.end());
                sibs.push_back (this);
            }
            if (peer) peer->toFront (setFocus);
            if (setFocus) grabKeyboardFocus();
            repaint();
        }
        void toBack()
        {
            if (parent)
            {
                auto& sibs = parent->children;
                sibs.erase (std::remove (sibs.begin(), sibs.end(), this), sibs.end());
                sibs.insert (sibs.begin(), this);
            }
            repaint();
        }
        void addToDesktop (int styleFlags = 0, void* nativeParent = nullptr)
        {
            Desktop::getInstance().registerTopLevel (this);
            if (! peer)
            {
                peer = ComponentPeer::createPlatformPeer (*this, styleFlags, nativeParent);
                if (peer)
                {
                    if (! bounds.isEmpty()) peer->setBounds (bounds);
                    if (compName.isNotEmpty()) peer->setTitle (compName);
                    if (visible) peer->setVisible (true);
                }
            }
        }
        void removeFromDesktop()
        {
            peer.reset();
            Desktop::getInstance().unregisterTopLevel (this);
        }
        void attachPeer (std::unique_ptr<ComponentPeer> p) { peer = std::move (p); }
        void detachPeer() { peer.reset(); }
        [[nodiscard]] bool isOnDesktop() const noexcept { return parent == nullptr; }
        [[nodiscard]] ComponentPeer* getPeer() const noexcept { return peer.get(); }
        [[nodiscard]] Component* getParentComponent() const noexcept { return parent; }
        [[nodiscard]] Component* getTopLevelComponent() noexcept
        {
            Component* c = this;
            while (c->parent) c = c->parent;
            return c;
        }
        template <typename Target>
        [[nodiscard]] Target* findParentComponentOfClass() const noexcept
        {
            for (Component* p = parent; p != nullptr; p = p->parent)
                if (auto* t = dynamic_cast<Target*> (p)) return t;
            return nullptr;
        }
        [[nodiscard]] int getNumChildComponents() const noexcept { return static_cast<int> (children.size()); }
        [[nodiscard]] Component* getChildComponent (int i) const noexcept { return isPositiveAndBelow (i, getNumChildComponents()) ? children[static_cast<size_t> (i)] : nullptr; }
        [[nodiscard]] const std::vector<Component*>& getChildren() const noexcept { return children; }

        void setLookAndFeel (LookAndFeel* lf) { customLaf = lf; sendLookAndFeelChange(); repaint(); }
        void sendLookAndFeelChange()
        {
            lookAndFeelChanged();
            for (auto* c : children) c->sendLookAndFeelChange();
        }
        [[nodiscard]] LookAndFeel& getLookAndFeel() const noexcept
        {
            for (const Component* c = this; c != nullptr; c = c->parent)
                if (c->customLaf) return *c->customLaf;
            return LookAndFeel::getDefaultLookAndFeel();
        }
        void setColour (int colourId, Colour c) { compColours[colourId] = c; colourChanged(); repaint(); }
        [[nodiscard]] Colour findColour (int colourId, bool inheritFromParent = false) const
        {
            if (auto it = compColours.find (colourId); it != compColours.end()) return it->second;
            if (inheritFromParent && parent) return parent->findColour (colourId, true);
            return getLookAndFeel().findColour (colourId);
        }
        [[nodiscard]] bool isColourSpecified (int colourId) const { return compColours.find (colourId) != compColours.end(); }

        void addKeyListener (KeyListener* kl) { if (kl && std::find (keyListeners.begin(), keyListeners.end(), kl) == keyListeners.end()) keyListeners.push_back (kl); }
        void removeKeyListener (KeyListener* kl) { keyListeners.erase (std::remove (keyListeners.begin(), keyListeners.end(), kl), keyListeners.end()); }
        void addMouseListener (MouseListener* ml, bool wantsEventsForAllNestedChildComponents)
        {
            if (! ml) return;
            for (auto& e : mouseListeners)
                if (e.listener == ml) { e.wantsNested = wantsEventsForAllNestedChildComponents; return; }
            mouseListeners.push_back ({ ml, wantsEventsForAllNestedChildComponents });
        }
        void removeMouseListener (MouseListener* ml)
        {
            mouseListeners.erase (std::remove_if (mouseListeners.begin(), mouseListeners.end(),
                                                  [ml] (const MouseListenerEntry& e) { return e.listener == ml; }),
                                  mouseListeners.end());
        }
        void addComponentListener (ComponentListener* cl) { if (cl && std::find (compListeners.begin(), compListeners.end(), cl) == compListeners.end()) compListeners.push_back (cl); }
        void removeComponentListener (ComponentListener* cl) { compListeners.erase (std::remove (compListeners.begin(), compListeners.end(), cl), compListeners.end()); }

        bool notifyKeyListenersPressed (const KeyPress& k, Component* origin)
        {
            const auto copy = keyListeners;
            for (int i = static_cast<int> (copy.size()) - 1; i >= 0; --i)
                if (copy[static_cast<size_t> (i)] && copy[static_cast<size_t> (i)]->keyPressed (k, origin))
                    return true;
            return false;
        }
        bool notifyKeyListenersStateChanged (bool isDown, Component* origin)
        {
            const auto copy = keyListeners;
            for (int i = static_cast<int> (copy.size()) - 1; i >= 0; --i)
                if (copy[static_cast<size_t> (i)] && copy[static_cast<size_t> (i)]->keyStateChanged (isDown, origin))
                    return true;
            return false;
        }
        static Component*& activeKeyDispatchComp() noexcept { thread_local Component* c = nullptr; return c; }

        enum class MouseListenerOp { down, drag, up, doubleClick, move, enter, exit, wheel };
        static void notifyMouseListeners (Component* target, MouseListenerOp op, const MouseEvent& me, const MouseWheelDetails* wheel = nullptr)
        {
            if (! target) return;
            for (Component* c = target; c != nullptr; c = c->getParentComponent())
            {
                const bool isNested = (c != target);
                const auto copy = c->mouseListeners;
                for (const auto& entry : copy)
                {
                    if (! entry.listener || (isNested && ! entry.wantsNested)) continue;
                    const MouseEvent rel = isNested ? me.getEventRelativeTo (c) : me;
                    switch (op)
                    {
                        case MouseListenerOp::down:        entry.listener->mouseDown (rel); break;
                        case MouseListenerOp::drag:        entry.listener->mouseDrag (rel); break;
                        case MouseListenerOp::up:          entry.listener->mouseUp (rel); break;
                        case MouseListenerOp::doubleClick: entry.listener->mouseDoubleClick (rel); break;
                        case MouseListenerOp::move:        entry.listener->mouseMove (rel); break;
                        case MouseListenerOp::enter:       entry.listener->mouseEnter (rel); break;
                        case MouseListenerOp::exit:        entry.listener->mouseExit (rel); break;
                        case MouseListenerOp::wheel:       if (wheel) entry.listener->mouseWheelMove (rel, *wheel); break;
                    }
                }
            }
        }

        static bool dispatchKeyPressedToTree (Component* root, const KeyPress& kp)
        {
            if (! root) return false;
            auto* focused = getCurrentlyFocusedComponent();
            auto isInside = [root] (Component* c) {
                for (auto* p = c; p != nullptr; p = p->getParentComponent())
                    if (p == root) return true;
                return false;
            };
            Component* start = (focused && focused->isShowing() && isInside (focused)) ? focused : root;
            if (start == root && root->getNumChildComponents() > 0)
            {
                for (int i = root->getNumChildComponents() - 1; i >= 0; --i)
                    if (auto* ch = root->getChildComponent (i); ch && ch->isVisible())
                    {
                        start = ch;
                        break;
                    }
            }
            SafePointer<Component> safeRoot (root);
            SafePointer<Component> safeStart (start);
            for (SafePointer<Component> cur (start); cur.getComponent() != nullptr; )
            {
                auto* c = cur.getComponent();
                SafePointer<Component> next (c == safeRoot.getComponent() ? nullptr : c->getParentComponent());
                if (c->notifyKeyListenersPressed (kp, safeStart.getComponent())) return true;
                if (! cur.getComponent()) return true;
                activeKeyDispatchComp() = c;
                const bool ok = c->keyPressed (kp);
                activeKeyDispatchComp() = nullptr;
                if (ok) return true;
                cur = next;
            }
            return false;
        }

        static bool dispatchKeyStateChangedToTree (Component* root, bool isDown)
        {
            if (! root) return false;
            auto* focused = getCurrentlyFocusedComponent();
            auto isInside = [root] (Component* c) {
                for (auto* p = c; p != nullptr; p = p->getParentComponent())
                    if (p == root) return true;
                return false;
            };
            Component* start = (focused && focused->isShowing() && isInside (focused)) ? focused : root;
            if (start == root && root->getNumChildComponents() > 0)
            {
                for (int i = root->getNumChildComponents() - 1; i >= 0; --i)
                    if (auto* ch = root->getChildComponent (i); ch && ch->isVisible())
                    {
                        start = ch;
                        break;
                    }
            }
            bool handled = false;
            SafePointer<Component> safeRoot (root);
            SafePointer<Component> safeStart (start);
            for (SafePointer<Component> cur (start); cur.getComponent() != nullptr; )
            {
                auto* c = cur.getComponent();
                SafePointer<Component> next (c == safeRoot.getComponent() ? nullptr : c->getParentComponent());
                if (c->notifyKeyListenersStateChanged (isDown, safeStart.getComponent())) handled = true;
                if (! cur.getComponent()) return true;
                activeKeyDispatchComp() = c;
                if (c->keyStateChanged (isDown)) handled = true;
                activeKeyDispatchComp() = nullptr;
                cur = next;
            }
            return handled;
        }

        static void dispatchModifierKeysChangedToTree (Component* root, const ModifierKeys& mods)
        {
            ModifierKeys::setCurrentModifiers (mods);
            if (! root) return;
            std::vector<Component*> visited;
            auto notifyChain = [&] (Component* start)
            {
                SafePointer<Component> safeRoot (root);
                for (SafePointer<Component> cur (start); cur.getComponent() != nullptr; )
                {
                    auto* c = cur.getComponent();
                    SafePointer<Component> next (c == safeRoot.getComponent() ? nullptr : c->getParentComponent());
                    if (std::find (visited.begin(), visited.end(), c) == visited.end())
                    {
                        visited.push_back (c);
                        c->modifierKeysChanged (mods);
                    }
                    cur = next;
                }
            };
            auto* focused = getCurrentlyFocusedComponent();
            notifyChain (focused ? focused : root);
            if (auto* hov = hoveredComponent(); hov != nullptr)
            {
                for (auto* p = hov; p != nullptr; p = p->getParentComponent())
                    if (p == root) { notifyChain (hov); break; }
            }
        }

        virtual void paint (Graphics&) {}
        virtual void paintOverChildren (Graphics&) {}
        virtual void moved() {}
        virtual void resized() {}
        virtual void visibilityChanged() {}
        virtual void enablementChanged() {}
        virtual void parentHierarchyChanged() {}
        virtual void lookAndFeelChanged() {}
        virtual void colourChanged() {}
        virtual void focusGained (int) {}
        virtual void focusLost (int) {}
        virtual void childrenChanged() {}
        virtual void childBoundsChanged (Component*) {}
        virtual bool keyPressed (const KeyPress& k)
        {
            if (activeKeyDispatchComp() == this) return false;
            return notifyKeyListenersPressed (k, this);
        }
        virtual bool keyStateChanged (bool isDown)
        {
            if (activeKeyDispatchComp() == this) return false;
            return notifyKeyListenersStateChanged (isDown, this);
        }
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            if (parent) parent->mouseWheelMove (e.getEventRelativeTo (parent), w);
        }
        void mouseMagnify (const MouseEvent& e, float scaleFactor) override
        {
            if (parent) parent->mouseMagnify (e.getEventRelativeTo (parent), scaleFactor);
        }
        virtual void modifierKeysChanged (const ModifierKeys&) {}
        virtual void inputAttemptWhenModal() {}
        virtual bool hitTest (int x, int y) { return interceptsClicks && x >= 0 && y >= 0 && x < bounds.getWidth() && y < bounds.getHeight(); }

        void repaint()
        {
            repaint (getLocalBounds());
        }
        void repaint (Rectangle<int> area)
        {
            dirty = true;
            if (area.isEmpty()) return;
            if (parent)
            {
                const auto mapped = transform.isIdentity()
                                        ? area.translated (bounds.getX(), bounds.getY())
                                        : area.toFloat().translated (static_cast<float> (bounds.getX()), static_cast<float> (bounds.getY()))
                                              .transformedBy (transform).getSmallestIntegerContainer();
                parent->repaint (mapped);
            }
            else if (peer)
            {
                peer->repaint (area);
            }
        }
        void repaint (Rectangle<float> r) { repaint (r.getSmallestIntegerContainer()); }
        void repaint (int x, int y, int w, int h) { repaint (Rectangle<int> (x, y, w, h)); }

        /** Design G1 software paint traversal of this component subtree into a Graphics context. */
        void paintEntireComponent (Graphics& g, bool)
        {
            if (alpha <= 0.001f || bounds.isEmpty() || ! g.clipRegionIntersects (getLocalBounds())) return;
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (getLocalBounds());
            const bool useAlpha = (alpha < 0.999f);
            if (useAlpha)
                g.beginTransparencyLayer (alpha);
            paint (g);
            for (auto* c : children)
            {
                if (! c->isVisible() || c->alpha <= 0.001f || c->getBounds().isEmpty()) continue;
                const auto cParentBounds = c->transform.isIdentity()
                                               ? c->getBounds()
                                               : c->getLocalBounds().toFloat()
                                                     .translated (static_cast<float> (c->getX()), static_cast<float> (c->getY()))
                                                     .transformedBy (c->transform)
                                                     .getSmallestIntegerContainer();
                if (! g.clipRegionIntersects (cParentBounds)) continue;
                Graphics::ScopedSaveState cs (g);
                g.addTransform (c->localToParentTransform());
                c->paintEntireComponent (g, true);
            }
            paintOverChildren (g);
            if (useAlpha)
                g.endTransparencyLayer();
            dirty = false;
        }

        Image createComponentSnapshot (Rectangle<int> areaToGrab, bool = true, float scale = 1.0f)
        {
            const int w = jmax (1, roundToInt (static_cast<float> (areaToGrab.getWidth()) * scale));
            const int h = jmax (1, roundToInt (static_cast<float> (areaToGrab.getHeight()) * scale));
            Image img (Image::ARGB, w, h, true);
            Graphics g (img);
            if (! approximatelyEqual (scale, 1.0f, 1.0e-5f))
                g.addTransform (AffineTransform::scale (scale));
            g.setOrigin (-areaToGrab.getX(), -areaToGrab.getY());
            paintEntireComponent (g, true);
            return img;
        }

        void enterModalState (bool = true, ModalCallbackFunction::Callback* cb = nullptr, bool deleteWhenDismissed = false)
        {
            modalCallback.reset (cb);
            inModal = true;
            deleteOnExitModal = deleteWhenDismissed;
            if (parent == nullptr)
            {
                if (bounds.isEmpty() || (bounds.getX() == 0 && bounds.getY() == 0))
                {
                    const int w = bounds.getWidth() > 0 ? bounds.getWidth() : 420;
                    const int h = bounds.getHeight() > 0 ? bounds.getHeight() : 180;
                    if (modalCentreTarget != nullptr)
                        centreAroundComponent (modalCentreTarget.getComponent(), w, h);
                    else
                        centreWithSize (w, h);
                }
                if (! peer)
                    addToDesktop (ComponentPeer::windowHasTitleBar | ComponentPeer::windowHasCloseButton | ComponentPeer::windowHasDropShadow);
                setVisible (true);
                toFront (true);
            }
        }
        void exitModalState (int returnValue)
        {
            inModal = false;
            if (parent == nullptr && peer)
                setVisible (false);
            auto cb = std::move (modalCallback);
            if (cb) cb->modalStateFinished (returnValue);
            if (deleteOnExitModal) delete this;
        }
        [[nodiscard]] bool isCurrentlyModal() const noexcept { return inModal; }
        [[nodiscard]] bool isMouseOver (bool includeChildren = false) const noexcept
        {
            auto* h = hoveredComponent();
            if (h == this) return true;
            if (includeChildren && h)
                for (auto* p = h->parent; p != nullptr; p = p->parent) if (p == this) return true;
            return false;
        }
        [[nodiscard]] bool isMouseButtonDown (bool includeChildren = false) const noexcept
        {
            auto* d = pressedComponent();
            if (d == this) return true;
            if (includeChildren && d)
                for (auto* p = d->parent; p != nullptr; p = p->parent) if (p == this) return true;
            return false;
        }
        [[nodiscard]] bool isMouseOverOrDragging (bool includeChildren = false) const noexcept
        {
            return isMouseOver (includeChildren) || isMouseButtonDown (includeChildren);
        }
        [[nodiscard]] Point<int> getMouseXYRelative() const noexcept
        {
            return Desktop::getMousePosition() - localPointToGlobal ({ 0, 0 });
        }
        static Component*& hoveredComponent() noexcept { static Component* c = nullptr; return c; }
        static Component*& pressedComponent() noexcept { static Component* c = nullptr; return c; }
        [[nodiscard]] bool isActiveWindow() const noexcept
        {
            const Component* top = this;
            while (top->parent) top = top->parent;
            if (top->peer) return top->visible && top->peer->isFocused();
            return visible;
        }
        void setBoundsInset (int) {}

    protected:
        SafePointer<Component> modalCentreTarget;

    private:
        struct MouseListenerEntry { MouseListener* listener = nullptr; bool wantsNested = false; };
        String compName, compId, accessibleTitle, accessibleDesc, helpText;
        Rectangle<int> bounds;
        bool visible = false, enabled = true, opaque = false, dirty = true, alwaysOnTop = false;
        bool interceptsClicks = true, interceptsChildClicks = true, wantsFocus = false, mouseClickGrabsFocus = true;
        bool inModal = false, deleteOnExitModal = false;
        float alpha = 1.0f;
        AffineTransform transform;
        MouseCursor cursor;
        Component* parent = nullptr;
        std::vector<Component*> children;
        LookAndFeel* customLaf = nullptr;
        std::map<int, Colour> compColours;
        std::vector<KeyListener*> keyListeners;
        std::vector<MouseListenerEntry> mouseListeners;
        std::vector<ComponentListener*> compListeners;
        std::unique_ptr<ComponentPeer> peer;
        std::unique_ptr<ModalCallbackFunction::Callback> modalCallback;

        static Component*& focusedComponent() noexcept { static Component* f = nullptr; return f; }
    };

    inline MouseEvent MouseEvent::getEventRelativeTo (Component* other) const noexcept
    {
        auto e = *this;
        if (other != nullptr && eventComponent != nullptr && other != eventComponent)
        {
            e.position = other->getLocalPoint (eventComponent, position);
            e.mouseDownPos = other->getLocalPoint (eventComponent, mouseDownPos);
            e.mouseDownPosition = e.mouseDownPos;
            e.x = roundToInt (e.position.x);
            e.y = roundToInt (e.position.y);
        }
        e.eventComponent = other;
        return e;
    }

    class TooltipWindow : public Component, private Timer
    {
    public:
        enum ColourIds { backgroundColourId = 0x1001b00, textColourId, outlineColourId };
        explicit TooltipWindow (Component* parentComp = nullptr, int msBeforeTip = 700)
            : hostParent (parentComp), delayMs (jmax (100, msBeforeTip))
        {
            activeTooltips().push_back (this);
            setInterceptsMouseClicks (false, false);
            setAlwaysOnTop (true);
            if (ComponentPeer::isDesktopGuiRunning())
                startTimer (150);
        }
        ~TooltipWindow() override
        {
            auto& list = activeTooltips();
            list.erase (std::remove (list.begin(), list.end(), this), list.end());
            stopTimer();
            setVisible (false);
        }
        static void hideAllTooltips()
        {
            const auto copy = activeTooltips();
            for (auto* tw : copy)
                if (tw) tw->hideTip();
        }
        void setMillisecondsBeforeTipAppears (int ms) noexcept { delayMs = jmax (100, ms); }
        [[nodiscard]] String getCurrentTip() const { return currentTip; }

        void displayTip (Point<int> screenPos, const String& tip)
        {
            if (tip.isEmpty()) { hideTip(); return; }
            currentTip = tip;
            const auto* disp = Desktop::getInstance().getDisplays().getDisplayForPoint (screenPos);
            const auto area = disp ? disp->userArea : Rectangle<int> (0, 25, 1440, 875);
            const auto bounds = getLookAndFeel().getTooltipBounds (tip, screenPos, area);
            if (! getPeer())
                addToDesktop (ComponentPeer::windowIsTemporary | ComponentPeer::windowIgnoresMouseClicks | ComponentPeer::windowHasDropShadow);
            setAlwaysOnTop (true);
            setBounds (bounds);
            setVisible (true);
            repaint();
        }
        void hideTip()
        {
            if (currentTip.isEmpty() && ! isVisible()) return;
            currentTip.clear();
            setVisible (false);
        }
        void paint (Graphics& g) override
        {
            if (currentTip.isEmpty()) return;
            getLookAndFeel().drawTooltip (g, currentTip, getWidth(), getHeight());
        }

    private:
        void timerCallback() override
        {
            if (pressedComponent() != nullptr) { hideTip(); return; }
            const auto pos = Desktop::getMousePosition();
            if (pos.getDistanceFrom (lastMousePos) > 3.0f)
            {
                lastMousePos = pos;
                stillSinceMs = Time::getMillisecondCounter();
                hideTip();
                return;
            }
            if (stillSinceMs == 0) { stillSinceMs = Time::getMillisecondCounter(); return; }
            if (static_cast<int> (Time::getMillisecondCounter() - stillSinceMs) < delayMs)
                return;

            String tip;
            if (auto* hovered = hoveredComponent(); hovered != nullptr && hovered != this)
            {
                if (hostParent == nullptr || hovered == hostParent.getComponent()
                    || hovered->getTopLevelComponent() == hostParent->getTopLevelComponent())
                {
                    for (Component* c = hovered; c != nullptr; c = c->getParentComponent())
                    {
                        if (auto* tc = dynamic_cast<SettableTooltipClient*> (c))
                        {
                            tip = tc->getTooltip();
                            if (tip.isNotEmpty()) break;
                        }
                    }
                }
            }
            if (tip.isNotEmpty())
            {
                if (tip != currentTip || ! isVisible())
                    displayTip (pos, tip);
            }
            else
            {
                hideTip();
            }
        }

        static std::vector<TooltipWindow*>& activeTooltips() noexcept
        {
            static std::vector<TooltipWindow*> list;
            return list;
        }
        SafePointer<Component> hostParent;
        int delayMs = 700;
        Point<int> lastMousePos;
        uint32 stillSinceMs = 0;
        String currentTip;
    };

    //==========================================================================
    // Standard Widgets: Label, Button, TextButton, ToggleButton, HyperlinkButton, Slider, ComboBox, TextEditor, ScrollBar, Viewport
    class Label : public Component, public SettableTooltipClient, private ComponentListener
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000280, textColourId, outlineColourId, backgroundWhenEditingColourId, textWhenEditingColourId, outlineWhenEditingColourId };

        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void labelTextChanged (Label*) = 0;
            virtual void editorShown (Label*, TextEditor&) {}
            virtual void editorHidden (Label*, TextEditor&) {}
        };

        explicit Label (const String& name = {}, const String& text_ = {}) : Component (name), text (text_) {}
        ~Label() override { attachToComponent (nullptr, false); }
        void setText (const String& t, NotificationType n = sendNotificationAsync)
        {
            if (text == t) return;
            text = t;
            repaint();
            if (n != dontSendNotification)
            {
                if (onTextChange) onTextChange();
                for (auto* l : listeners) l->labelTextChanged (this);
            }
        }
        [[nodiscard]] const String& getText (bool = false) const noexcept { return text; }
        void setFont (const Font& f) { font = f; repaint(); }
        [[nodiscard]] const Font& getFont() const noexcept { return font; }
        void setJustificationType (Justification j) noexcept { justification = j; repaint(); }
        [[nodiscard]] Justification getJustificationType() const noexcept { return justification; }
        void setBorderSize (int b) noexcept { borderSize = jmax (0, b); repaint(); }
        void setEditable (bool editOnSingle, bool editOnDouble = false, bool cancelOnFocusLoss_ = false)
        {
            editableSingle = editOnSingle; editableDouble = editOnDouble; cancelOnFocusLoss = cancelOnFocusLoss_;
        }
        [[nodiscard]] bool isEditable() const noexcept { return editableSingle || editableDouble; }
        [[nodiscard]] bool isBeingEdited() const noexcept { return activeEditor != nullptr; }
        void showEditor();
        void hideEditor (bool discardCurrentEditorContents);
        void attachToComponent (Component* owner, bool onLeft)
        {
            if (attachedTo.getComponent() != nullptr)
                attachedTo->removeComponentListener (this);
            attachedTo = owner;
            attachedOnLeft = onLeft;
            if (owner != nullptr)
            {
                setJustificationType (onLeft ? Justification::centredRight : Justification::centredLeft);
                owner->addComponentListener (this);
                if (auto* p = owner->getParentComponent())
                {
                    if (getParentComponent() != p)
                        p->addAndMakeVisible (this);
                    else
                        setVisible (owner->isVisible());
                }
                updateAttachedBounds();
            }
        }
        void setMinimumHorizontalScale (float s) noexcept { minHorizontalScale = jlimit (0.1f, 1.0f, s); repaint(); }
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        [[nodiscard]] TextEditor* getCurrentTextEditor() const noexcept { return activeEditor.get(); }
        std::function<void()> onTextChange;
        std::function<void()> onEditorShow;
        std::function<void()> onEditorHide;

        void mouseDown (const MouseEvent& e) override
        {
            if (isEnabled() && editableSingle && ! e.mods.isPopupMenu() && ! isBeingEdited())
                showEditor();
        }
        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (isEnabled() && editableDouble && ! e.mods.isPopupMenu() && ! isBeingEdited())
                showEditor();
        }

        void paint (Graphics& g) override
        {
            if (isBeingEdited()) return;
            if (isColourSpecified (backgroundColourId)) { g.setColour (findColour (backgroundColourId)); g.fillRect (getLocalBounds()); }
            const auto tc = isColourSpecified (textColourId) ? findColour (textColourId)
                            : getLookAndFeel().isColourSpecified (textColourId) ? getLookAndFeel().findColour (textColourId)
                            : Colour (0xffe6e9efu);
            g.setColour (tc);
            g.setFont (font);
            const auto area = getLocalBounds().reduced (borderSize, 0);
            const int maxLines = jmax (1, static_cast<int> (std::floor (static_cast<float> (area.getHeight()) / jmax (10.0f, font.getHeight() * 1.15f))));
            if (maxLines > 1 || text.containsChar ('\n'))
                g.drawFittedText (text, area, justification, maxLines, minHorizontalScale);
            else
                g.drawText (text, area, justification, true);
        }

    private:
        void componentMovedOrResized (Component& c, bool, bool) override { if (&c == attachedTo.getComponent()) updateAttachedBounds(); }
        void componentVisibilityChanged (Component& c) override { if (&c == attachedTo.getComponent()) setVisible (c.isVisible()); }
        void componentBeingDeleted (Component& c) override { if (&c == attachedTo.getComponent()) attachedTo = nullptr; }
        void updateAttachedBounds()
        {
            auto* owner = attachedTo.getComponent();
            if (! owner) return;
            if (auto* p = owner->getParentComponent(); p != nullptr && getParentComponent() != p)
                p->addAndMakeVisible (this);
            const int textW = jmax (48, roundToInt (font.getStringWidthFloat (text)) + 14);
            const int textH = jmax (18, roundToInt (font.getHeight() * 1.4f));
            if (attachedOnLeft)
            {
                const int w = jmin (textW, jmax (48, owner->getX() - 4));
                setBounds (owner->getX() - w - 4, owner->getY(), w, owner->getHeight());
            }
            else
            {
                setBounds (owner->getX(), owner->getY() - textH - 2, jmax (owner->getWidth(), textW), textH);
            }
        }
        String text;
        Font font { 13.0f };
        Justification justification = Justification::centredLeft;
        int borderSize = 1;
        float minHorizontalScale = 0.7f;
        bool editableSingle = false, editableDouble = false, cancelOnFocusLoss = false, attachedOnLeft = false;
        SafePointer<Component> attachedTo;
        std::vector<Listener*> listeners;
        std::shared_ptr<TextEditor> activeEditor;
    };

    class Button : public Component, public SettableTooltipClient
    {
    public:
        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void buttonClicked (Button*) = 0;
            virtual void buttonStateChanged (Button*) {}
        };

        explicit Button (const String& buttonName = {}) : Component (buttonName), buttonText (buttonName) {}
        void setButtonText (const String& t) { buttonText = t; repaint(); }
        [[nodiscard]] const String& getButtonText() const noexcept { return buttonText; }
        void setToggleState (bool shouldBeOn, NotificationType n)
        {
            if (toggleState == shouldBeOn) return;
            toggleState = shouldBeOn;
            if (toggleState && radioGroupId != 0)
                untoggleRadioSiblings();
            repaint();
            if (n != dontSendNotification)
            {
                if (onStateChange) onStateChange();
                if (onClick) onClick();
                for (auto* l : listeners)
                {
                    l->buttonStateChanged (this);
                    l->buttonClicked (this);
                }
            }
        }
        [[nodiscard]] bool getToggleState() const noexcept { return toggleState; }
        void setClickingTogglesState (bool b) noexcept { clickToggles = b; }
        [[nodiscard]] bool getClickingTogglesState() const noexcept { return clickToggles; }
        void setRadioGroupId (int id, NotificationType = dontSendNotification) noexcept { radioGroupId = id; }
        [[nodiscard]] int getRadioGroupId() const noexcept { return radioGroupId; }
        void setConnectedEdges (int flags) noexcept { connectedEdges = flags; }
        [[nodiscard]] int getConnectedEdgeFlags() const noexcept { return connectedEdges; }
        void setCommandToInvoke (ApplicationCommandManager* mgr, CommandID id, bool) { cmdMgr = mgr; cmdId = id; }
        void setTriggeredOnMouseDown (bool b) noexcept { triggerOnDown = b; }
        void triggerClick()
        {
            if (! isEnabled()) return;
            if (clickToggles)
            {
                if (radioGroupId != 0)
                {
                    if (! toggleState)
                    {
                        toggleState = true;
                        untoggleRadioSiblings();
                    }
                }
                else
                {
                    toggleState = ! toggleState;
                }
            }
            if (cmdMgr && cmdId != 0) cmdMgr->invokeDirectly (cmdId, true);
            if (onStateChange && clickToggles) onStateChange();
            if (onClick) onClick();
            for (auto* l : listeners) l->buttonClicked (this);
            repaint();
        }
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        std::function<void()> onClick;
        std::function<void()> onStateChange;

        void mouseDown (const MouseEvent& e) override
        {
            if (isEnabled() && triggerOnDown && ! e.mods.isPopupMenu())
                triggerClick();
        }
        void mouseUp (const MouseEvent& e) override
        {
            if (isEnabled() && ! triggerOnDown && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()))
                triggerClick();
        }
        bool keyPressed (const KeyPress& k) override
        {
            if (isEnabled() && hasKeyboardFocus (false) && (k.isKeyCode (KeyPress::spaceKey) || k.isKeyCode (KeyPress::returnKey)))
            {
                triggerClick();
                return true;
            }
            return Component::keyPressed (k);
        }
        virtual void paintButton (Graphics&, bool, bool) {}
        void paint (Graphics& g) override { paintButton (g, isMouseOver(), isMouseButtonDown()); }

        enum ConnectedEdgeFlags { ConnectedOnLeft = 1, ConnectedOnRight = 2, ConnectedOnTop = 4, ConnectedOnBottom = 8 };

    protected:
        void untoggleRadioSiblings()
        {
            if (auto* p = getParentComponent())
            {
                for (auto* sib : p->getChildren())
                    if (auto* b = dynamic_cast<Button*> (sib); b != nullptr && b != this && b->radioGroupId == radioGroupId && b->toggleState)
                    {
                        b->toggleState = false;
                        b->repaint();
                    }
            }
        }
        String buttonText;
        bool toggleState = false, clickToggles = false, triggerOnDown = false;
        int radioGroupId = 0, connectedEdges = 0;
        ApplicationCommandManager* cmdMgr = nullptr;
        CommandID cmdId = 0;
        std::vector<Listener*> listeners;
    };

    class TextButton : public Button
    {
    public:
        enum ColourIds { buttonColourId = 0x1000100, buttonOnColourId, textColourOffId, textColourOnId };
        explicit TextButton (const String& name = {}, const String& tip = {}) : Button (name) { if (tip.isNotEmpty()) setTooltip (tip); }
        [[nodiscard]] int getBestWidthForHeight (int buttonHeight) const noexcept
        {
            return jmax (buttonHeight, Font (13.0f).getStringWidth (buttonText) + 18);
        }
        void paint (Graphics& g) override
        {
            const int bgId = toggleState ? buttonOnColourId : buttonColourId;
            const Colour bg = isColourSpecified (bgId) || getLookAndFeel().isColourSpecified (bgId)
                                  ? findColour (bgId)
                                  : (toggleState ? Colour (0xffff5c1fu) : Colour (0xff262a32u));
            getLookAndFeel().drawButtonBackground (g, *this, bg, isMouseOver(), isMouseButtonDown());
            const int txtId = toggleState ? textColourOnId : textColourOffId;
            Colour tc = isColourSpecified (txtId) || getLookAndFeel().isColourSpecified (txtId) ? findColour (txtId) : Colours::white;
            if (! isEnabled()) tc = tc.withMultipliedAlpha (0.45f);
            g.setColour (tc);
            g.setFont (getLookAndFeel().getTextButtonFont (*this, getHeight()));
            g.drawText (buttonText, getLocalBounds().reduced (4, 0), Justification::centred);
        }
    };

    class ToggleButton : public Button
    {
    public:
        enum ColourIds { textColourId = 0x1006501, tickColourId, tickDisabledColourId };
        explicit ToggleButton (const String& text = {}) : Button (text) { setClickingTogglesState (true); }
        void paint (Graphics& g) override
        {
            getLookAndFeel().drawToggleButton (g, *this, isMouseOver(), isMouseButtonDown());
        }
    };

    class HyperlinkButton : public Button
    {
    public:
        enum ColourIds { textColourId = 0x1001f00 };
        HyperlinkButton (const String& text = {}, const URL& u = {}) : Button (text), url (u)
        {
            onClick = [this] { if (! url.isEmpty()) url.launchInDefaultBrowser(); };
        }
        void setURL (const URL& u) { url = u; }
        [[nodiscard]] const URL& getURL() const noexcept { return url; }
        void setFont (const Font& f, bool, Justification j = Justification::centred) { font = f; just = j; repaint(); }
        void paint (Graphics& g) override
        {
            g.setColour (Colour (0xffff5c1fu));
            g.setFont (font);
            g.drawText (buttonText, getLocalBounds(), just);
        }
    private:
        URL url;
        Font font { 13.0f };
        Justification just = Justification::centred;
    };

    class Slider : public Component, public SettableTooltipClient
    {
    public:
        enum SliderStyle { LinearHorizontal = 0, LinearVertical, LinearBar, LinearBarVertical, Rotary, RotaryHorizontalDrag, RotaryVerticalDrag, RotaryHorizontalVerticalDrag, IncDecButtons, TwoValueHorizontal, TwoValueVertical, ThreeValueHorizontal, ThreeValueVertical };
        enum TextEntryBoxPosition { NoTextBox = 0, TextBoxLeft, TextBoxRight, TextBoxAbove, TextBoxBelow };
        enum ColourIds { backgroundColourId = 0x1001200, thumbColourId, trackColourId, rotarySliderFillColourId, rotarySliderOutlineColourId, textBoxTextColourId, textBoxBackgroundColourId, textBoxHighlightColourId, textBoxOutlineColourId };

        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void sliderValueChanged (Slider*) = 0;
            virtual void sliderDragStarted (Slider*) {}
            virtual void sliderDragEnded (Slider*) {}
        };

        Slider() { initValueBox(); }
        explicit Slider (SliderStyle s, TextEntryBoxPosition tb = TextBoxBelow) : style (s), textPos (tb) { initValueBox(); }
        explicit Slider (const String& name) : Component (name) { initValueBox(); }

        void setSliderStyle (SliderStyle s) noexcept { style = s; repaint(); }
        [[nodiscard]] SliderStyle getSliderStyle() const noexcept { return style; }
        void setTextBoxStyle (TextEntryBoxPosition pos, bool isReadOnly, int textEntryBoxWidth, int textEntryBoxHeight)
        {
            textPos = pos;
            if (textEntryBoxWidth > 0) textBoxW = textEntryBoxWidth;
            if (textEntryBoxHeight > 0) textBoxH = textEntryBoxHeight;
            valueBox.setVisible (textPos != NoTextBox);
            valueBox.setEditable (! isReadOnly, ! isReadOnly, true);
            valueBox.setInterceptsMouseClicks (! isReadOnly, ! isReadOnly);
            resized();
            updateText();
        }
        void setTextBoxIsEditable (bool b)
        {
            valueBox.setEditable (b, b, true);
            valueBox.setInterceptsMouseClicks (b, b);
        }
        void setTextValueSuffix (const String& s) { suffix = s; updateText(); }
        void setNumDecimalPlacesToDisplay (int n) noexcept { numDecimals = n; updateText(); }
        void setRange (double minV, double maxV, double interval = 0.0)
        {
            range = NormalisableRange<double> (minV, maxV, interval);
            value = jlimit (minV, maxV, value);
            updateText();
        }
        void setRange (Range<double> r, double interval = 0.0) { setRange (r.getStart(), r.getEnd(), interval); }
        void setNormalisableRange (NormalisableRange<double> r) { range = r; value = jlimit (r.start, r.end, value); updateText(); }
        void setSkewFactor (double f, bool symmetric = false) { range.skew = f; range.symmetricSkew = symmetric; }
        void setSkewFactorFromMidPoint (double mid) { range.setSkewForCentre (mid); }
        void setDoubleClickReturnValue (bool enabled, double val) { hasDefault = enabled; defaultVal = val; repaint(); }
        [[nodiscard]] bool isDoubleClickReturnEnabled() const noexcept { return hasDefault; }
        [[nodiscard]] double getDoubleClickReturnValue() const noexcept { return defaultVal; }
        [[nodiscard]] bool isBeingDragged() const noexcept { return isDragging; }
        [[nodiscard]] bool isTextBoxBeingEdited() const noexcept { return valueBox.isBeingEdited(); }
        void setValue (double v, NotificationType n = sendNotificationAsync)
        {
            const double clamped = range.snapToLegalValue (v);
            const bool changed = ! approximatelyEqual (clamped, value, 1e-12);
            value = clamped;
            updateText();
            if (! changed) return;
            if (n != dontSendNotification)
            {
                if (onValueChange) onValueChange();
                for (auto* l : listeners) l->sliderValueChanged (this);
            }
        }
        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] double getMinimum() const noexcept { return range.start; }
        [[nodiscard]] double getMaximum() const noexcept { return range.end; }
        [[nodiscard]] double getInterval() const noexcept { return range.interval; }
        [[nodiscard]] double valueToProportionOfLength (double v) const noexcept { return range.convertTo0to1 (v); }
        [[nodiscard]] double proportionOfLengthToValue (double p) const noexcept { return range.convertFrom0to1 (p); }
        [[nodiscard]] String getTextFromValue (double v) const
        {
            if (textFromValueFunction) return textFromValueFunction (v);
            int dec = numDecimals;
            if (dec < 0)
            {
                if (range.interval >= 1.0 && approximatelyEqual (range.interval, std::round (range.interval), 1.0e-6))
                    dec = 0;
                else if (range.interval >= 0.1 && approximatelyEqual (range.interval * 10.0, std::round (range.interval * 10.0), 1.0e-5))
                    dec = 1;
                else
                    dec = 2;
            }
            return (dec == 0 ? String (roundToInt (v)) : String (v, dec)) + suffix;
        }
        [[nodiscard]] double getValueFromText (const String& t) const { return valueFromTextFunction ? valueFromTextFunction (t) : t.getDoubleValue(); }
        void updateText()
        {
            valueBox.setText (getTextFromValue (value), dontSendNotification);
            repaint();
        }

        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }

        std::function<void()> onValueChange;
        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<String (double)> textFromValueFunction;
        std::function<double (const String&)> valueFromTextFunction;

        void resized() override
        {
            if (textPos == NoTextBox) return;
            auto r = getLocalBounds();
            const int bw = jmin (textBoxW, jmax (40, r.getWidth() / 2));
            const int bh = jmin (textBoxH, jmax (16, r.getHeight()));
            if (textPos == TextBoxBelow)      valueBox.setBounds (r.removeFromBottom (jmin (bh, jmax (16, r.getHeight() / 2))));
            else if (textPos == TextBoxAbove) valueBox.setBounds (r.removeFromTop (jmin (bh, jmax (16, r.getHeight() / 2))));
            else if (textPos == TextBoxLeft)  valueBox.setBounds (r.removeFromLeft (bw).withSizeKeepingCentre (bw, bh));
            else if (textPos == TextBoxRight) valueBox.setBounds (r.removeFromRight (bw).withSizeKeepingCentre (bw, bh));
            const float fontH = jlimit (10.5f, 12.5f, static_cast<float> (valueBox.getHeight()) * 0.54f);
            valueBox.setFont (Font (FontOptions (Font::getDefaultMonospacedFontName(), fontH, Font::plain)));
        }

        [[nodiscard]] Rectangle<int> getSliderTrackArea() const noexcept
        {
            auto area = getLocalBounds();
            const int bw = jmin (textBoxW, jmax (40, area.getWidth() / 2));
            const int bh = jmin (textBoxH, jmax (16, area.getHeight() / 2));
            if (textPos == TextBoxBelow)      area.removeFromBottom (bh);
            else if (textPos == TextBoxAbove) area.removeFromTop (bh);
            else if (textPos == TextBoxLeft)  area.removeFromLeft (bw);
            else if (textPos == TextBoxRight) area.removeFromRight (bw);
            return area;
        }
        [[nodiscard]] TextEntryBoxPosition getTextBoxPosition() const noexcept { return textPos; }

        void mouseEnter (const MouseEvent&) override { repaint(); }
        void mouseExit (const MouseEvent&) override  { repaint(); }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled() || e.mods.isPopupMenu()) return;
            isDragging = true;
            repaint();
            dragStartProp = valueToProportionOfLength (value);
            dragStartPos = e.position;
            if (onDragStart) onDragStart();
            for (auto* l : listeners) l->sliderDragStarted (this);
            const auto track = getSliderTrackArea();
            if (! e.mods.isShiftDown())
            {
                if (style == LinearHorizontal || style == LinearBar)
                {
                    const double w = jmax (1.0, static_cast<double> (track.getWidth()));
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, (static_cast<double> (e.position.x) - track.getX()) / w)), sendNotificationSync);
                    dragStartProp = valueToProportionOfLength (value);
                }
                else if (style == LinearVertical || style == LinearBarVertical)
                {
                    const double h = jmax (1.0, static_cast<double> (track.getHeight()));
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, 1.0 - (static_cast<double> (e.position.y) - track.getY()) / h)), sendNotificationSync);
                    dragStartProp = valueToProportionOfLength (value);
                }
            }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (! isEnabled() || ! isDragging) return;
            const bool isShift = e.mods.isShiftDown();
            const double fine = isShift ? 0.2 : 1.0;
            const auto track = getSliderTrackArea();
            if (style == LinearHorizontal || style == LinearBar)
            {
                const double w = jmax (1.0, static_cast<double> (track.getWidth()));
                if (isShift)
                {
                    const double dx = static_cast<double> (e.position.x - dragStartPos.x);
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, dragStartProp + (dx / w) * fine)), sendNotificationSync);
                }
                else
                {
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, (static_cast<double> (e.position.x) - track.getX()) / w)), sendNotificationSync);
                    dragStartProp = valueToProportionOfLength (value);
                    dragStartPos = e.position;
                }
            }
            else if (style == LinearVertical || style == LinearBarVertical)
            {
                const double h = jmax (1.0, static_cast<double> (track.getHeight()));
                if (isShift)
                {
                    const double dy = static_cast<double> (dragStartPos.y - e.position.y);
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, dragStartProp + (dy / h) * fine)), sendNotificationSync);
                }
                else
                {
                    setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, 1.0 - (static_cast<double> (e.position.y) - track.getY()) / h)), sendNotificationSync);
                    dragStartProp = valueToProportionOfLength (value);
                    dragStartPos = e.position;
                }
            }
            else
            {
                const double dy = static_cast<double> (dragStartPos.y - e.position.y);
                const double dx = static_cast<double> (e.position.x - dragStartPos.x);
                const double delta = (style == RotaryHorizontalDrag ? dx : (style == RotaryVerticalDrag ? dy : (dy + dx * 0.5))) * fine / 160.0;
                setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, dragStartProp + delta)), sendNotificationSync);
            }
        }

        void mouseUp (const MouseEvent&) override
        {
            if (! isEnabled() || ! isDragging) return;
            isDragging = false;
            repaint();
            if (onDragEnd) onDragEnd();
            for (auto* l : listeners) l->sliderDragEnded (this);
        }

        void mouseDoubleClick (const MouseEvent&) override
        {
            if (isEnabled() && hasDefault)
                setValue (defaultVal, sendNotificationSync);
        }

        void setScrollWheelEnabled (bool b) noexcept { wheelEnabled = b; }
        [[nodiscard]] bool isScrollWheelEnabled() const noexcept { return wheelEnabled; }

        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            if (! wheelEnabled || ! isEnabled())
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            if (w.isInertial)
                return;
            const bool useY = std::abs (w.deltaY) >= std::abs (w.deltaX);
            // macOS converts Shift + vertical wheel into deltaX with the same sign as deltaY.
            const double rawDelta = useY ? static_cast<double> (w.deltaY)
                                         : (e.mods.isShiftDown() ? static_cast<double> (w.deltaX)
                                                                 : static_cast<double> (-w.deltaX));
            const double delta = rawDelta * (w.isReversed ? -1.0 : 1.0);
            if (std::abs (delta) <= 1.0e-6) return;

            const double prev = value;
            double next = prev;

            if (e.mods.isShiftDown())
            {
                // Fine precision: 1 exact interval (e.g. 0.1 dB on volume, 1% on pan) per discrete
                // wheel notch, or ultra-fine accumulated stepping on smooth trackpads.
                if (range.interval > 0.0 && ! w.isSmooth)
                {
                    wheelAccum = 0.0;
                    next = range.snapToLegalValue (prev + (delta > 0.0 ? range.interval : -range.interval));
                }
                else
                {
                    if (wheelAccum * delta < 0.0)
                        wheelAccum = 0.0;
                    wheelAccum += delta * 0.012;
                    const double prop = jlimit (0.0, 1.0, valueToProportionOfLength (prev) + wheelAccum);
                    next = proportionOfLengthToValue (prop);
                    if (range.interval > 0.0)
                        next = range.snapToLegalValue (next);
                    if (std::abs (next - prev) > 1.0e-9 || prop <= 0.0 || prop >= 1.0)
                        wheelAccum = 0.0;
                }
            }
            else
            {
                if (wheelAccum * delta < 0.0)
                    wheelAccum = 0.0;
                const double stepScale = w.isSmooth ? 0.10 : 0.08;
                double stepProp = delta * stepScale;
                if (! w.isSmooth)
                    stepProp = jlimit (-0.045, 0.045, stepProp);
                wheelAccum += stepProp;
                const double prop = jlimit (0.0, 1.0, valueToProportionOfLength (prev) + wheelAccum);
                next = proportionOfLengthToValue (prop);
                if (range.interval > 0.0)
                {
                    next = range.snapToLegalValue (next);
                    if (! w.isSmooth && std::abs (next - prev) < range.interval * 0.5)
                        next = range.snapToLegalValue (prev + (delta > 0.0 ? range.interval : -range.interval));
                }
                if (std::abs (next - prev) > 1.0e-9 || prop <= 0.0 || prop >= 1.0)
                    wheelAccum = 0.0;
            }

            if (std::abs (next - prev) > 1.0e-9)
            {
                setValue (next, sendNotificationSync);
                if (onDragEnd) onDragEnd();
            }
        }

        void paint (Graphics& g) override
        {
            if (textPos != NoTextBox && ! valueBox.isBeingEdited() && ! valueBox.getBounds().isEmpty())
                getLookAndFeel().drawSliderTextBox (g, valueBox.getBounds(), *this);
            const auto area = getSliderTrackArea();
            const float prop = static_cast<float> (valueToProportionOfLength (value));
            if (style == Rotary || style == RotaryHorizontalDrag || style == RotaryVerticalDrag || style == RotaryHorizontalVerticalDrag)
            {
                getLookAndFeel().drawRotarySlider (g, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                                                   prop, 3.769911f, 8.796459f, *this);
                return;
            }
            const bool vertical = (style == LinearVertical || style == LinearBarVertical);
            const float minPos = vertical ? static_cast<float> (area.getBottom()) : static_cast<float> (area.getX());
            const float maxPos = vertical ? static_cast<float> (area.getY()) : static_cast<float> (area.getRight());
            const float pos = vertical ? (static_cast<float> (area.getBottom()) - prop * static_cast<float> (area.getHeight()))
                                       : (static_cast<float> (area.getX()) + prop * static_cast<float> (area.getWidth()));
            getLookAndFeel().drawLinearSlider (g, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                                               pos, minPos, maxPos, static_cast<int> (style), *this);
        }

    private:
        void initValueBox()
        {
            addChildComponent (valueBox);
            valueBox.setVisible (textPos != NoTextBox);
            valueBox.setJustificationType (Justification::centred);
            valueBox.setBorderSize (4);
            valueBox.setFont (Font (FontOptions (Font::getDefaultMonospacedFontName(), 12.0f, Font::plain)));
            valueBox.setInterceptsMouseClicks (false, false);
            valueBox.onTextChange = [this] { setValue (getValueFromText (valueBox.getText()), sendNotificationSync); };
            updateText();
        }
        Label valueBox;
        SliderStyle style = LinearHorizontal;
        TextEntryBoxPosition textPos = NoTextBox;
        NormalisableRange<double> range { 0.0, 10.0 };
        double value = 0.0, defaultVal = 0.0, dragStartProp = 0.0, wheelAccum = 0.0;
        Point<float> dragStartPos;
        int textBoxW = 64, textBoxH = 20, numDecimals = -1;
        bool hasDefault = false, wheelEnabled = true, isDragging = false;
        String suffix;
        std::vector<Listener*> listeners;
    };

    class SliderParameterAttachment : private AudioProcessorParameter::Listener, private Slider::Listener
    {
    public:
        SliderParameterAttachment (RangedAudioParameter& p, Slider& s, void* = nullptr) : param (p), slider (s)
        {
            const auto& r = param.getNormalisableRange();
            slider.setRange (r.start, r.end, r.interval);
            slider.setValue (param.convertFrom0to1 (param.getValue()), dontSendNotification);
            param.addListener (this);
            slider.addListener (this);
        }
        ~SliderParameterAttachment() override
        {
            param.removeListener (this);
            slider.removeListener (this);
        }
        void sendInitialUpdate() { slider.setValue (param.convertFrom0to1 (param.getValue()), dontSendNotification); }
    private:
        void parameterValueChanged (int, float newVal) override
        {
            if (ignore) return;
            ScopedValueSetter<bool> sv (ignore, true);
            slider.setValue (param.convertFrom0to1 (newVal), dontSendNotification);
        }
        void parameterGestureChanged (int, bool) override {}
        void sliderValueChanged (Slider*) override
        {
            if (ignore) return;
            ScopedValueSetter<bool> sv (ignore, true);
            param.setValueNotifyingHost (param.convertTo0to1 (static_cast<float> (slider.getValue())));
        }
        RangedAudioParameter& param;
        Slider& slider;
        bool ignore = false;
    };

    class ComboBox : public Component, public SettableTooltipClient
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000b00, textColourId, outlineColourId, buttonColourId, arrowColourId, focusedOutlineColourId };
        class Listener { public: virtual ~Listener() = default; virtual void comboBoxChanged (ComboBox*) = 0; };

        explicit ComboBox (const String& name = {}) : Component (name) { setWantsKeyboardFocus (true); }
        void addItem (const String& text, int id);
        void changeItemText (int itemId, const String& newText);
        void addItemList (const StringArray& list, int firstId) { for (int i = 0; i < list.size(); ++i) addItem (list[i], firstId + i); }
        void addSeparator();
        void addSectionHeading (const String& text);
        void clear (NotificationType = sendNotificationAsync);
        [[nodiscard]] int getNumItems() const noexcept;
        [[nodiscard]] String getItemText (int idx) const;
        [[nodiscard]] int getItemId (int idx) const noexcept;
        void setSelectedId (int id, NotificationType n = sendNotificationAsync)
        {
            if (selectedId == id) return;
            selectedId = id;
            repaint();
            if (n != dontSendNotification) { if (onChange) onChange(); for (auto* l : listeners) l->comboBoxChanged (this); }
        }
        void setSelectedItemIndex (int idx, NotificationType n = sendNotificationAsync)
        {
            setSelectedId (isPositiveAndBelow (idx, getNumItems()) ? getItemId (idx) : 0, n);
        }
        [[nodiscard]] int getSelectedId() const noexcept { return selectedId; }
        [[nodiscard]] int getSelectedItemIndex() const noexcept;
        [[nodiscard]] String getText() const;
        void setText (const String& newText, NotificationType n = sendNotificationAsync)
        {
            customText = newText;
            for (int i = 0; i < getNumItems(); ++i)
                if (getItemText (i) == newText) { setSelectedItemIndex (i, n); return; }
            repaint();
            if (n != dontSendNotification) { if (onChange) onChange(); for (auto* l : listeners) l->comboBoxChanged (this); }
        }
        void setEditableText (bool e) noexcept { editable = e; }
        [[nodiscard]] bool isTextEditable() const noexcept { return editable; }
        void setTextWhenNothingSelected (const String& s) { placeholder = s; repaint(); }
        void setTextWhenNoChoicesAvailable (const String& s) { noChoicesText = s; repaint(); }
        void setJustificationType (Justification j) { just = j; repaint(); }
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        [[nodiscard]] PopupMenu* getRootMenu();
        void showPopup();
        void showTextEditor();
        void hideTextEditor (bool discard);
        void resized() override;
        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            grabKeyboardFocus();
            const int arrowW = jmin (24, jmax (16, getHeight()));
            if (editable && ! e.mods.isPopupMenu() && e.x < getWidth() - arrowW)
                showTextEditor();
            else
                showPopup();
        }
        bool keyPressed (const KeyPress& k) override
        {
            if (! isEnabled()) return false;
            const int n = getNumItems();
            if (n > 0 && k.isKeyCode (KeyPress::downKey))
            {
                setSelectedItemIndex (jmin (n - 1, getSelectedItemIndex() + 1), sendNotificationSync);
                return true;
            }
            if (n > 0 && k.isKeyCode (KeyPress::upKey))
            {
                setSelectedItemIndex (jmax (0, getSelectedItemIndex() - 1), sendNotificationSync);
                return true;
            }
            if (k.isKeyCode (KeyPress::spaceKey) || k.isKeyCode (KeyPress::returnKey))
            {
                showPopup();
                return true;
            }
            return Component::keyPressed (k);
        }
        std::function<void()> onChange;

        void paint (Graphics& g) override
        {
            const int w = getWidth(), h = getHeight();
            const int arrowW = jmin (24, jmax (16, h));
            getLookAndFeel().drawComboBox (g, w, h, isMouseButtonDown(), w - arrowW, 0, arrowW, h, *this);
            Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                            ? findColour (textColourId) : Colour (0xffe6e9efu);
            if (! isEnabled()) tc = tc.withMultipliedAlpha (0.45f);
            g.setColour (tc);
            g.setFont (getLookAndFeel().getComboBoxFont (*this));
            const String shown = (getNumItems() == 0 && selectedId == 0 && customText.isEmpty() && noChoicesText.isNotEmpty())
                                     ? noChoicesText : getText();
            g.drawText (shown, getLocalBounds().withTrimmedLeft (8).withTrimmedRight (arrowW + 2), just);
        }
    private:
        int selectedId = 0;
        String placeholder, customText, noChoicesText;
        Justification just = Justification::centredLeft;
        bool editable = false;
        std::vector<Listener*> listeners;
        std::shared_ptr<PopupMenu> rootMenu;
        std::shared_ptr<TextEditor> inlineEditor;
    };

    class CaretComponent : public Component
    {
    public:
        enum ColourIds { caretColourId = 0x1000204 };
    };

    class TextEditor : public Component, public SettableTooltipClient
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000200, textColourId, highlightColourId, highlightedTextColourId, outlineColourId, focusedOutlineColourId, shadowColourId };
        struct StyleRun
        {
            int start = 0;
            int length = 0;
            Colour colour;
            Font font;
        };
        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void textEditorTextChanged (TextEditor&) {}
            virtual void textEditorReturnKeyPressed (TextEditor&) {}
            virtual void textEditorEscapeKeyPressed (TextEditor&) {}
            virtual void textEditorFocusLost (TextEditor&) {}
        };

        explicit TextEditor (const String& name = {}, torq_wchar passwordChar = 0) : Component (name), passChar (passwordChar)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (MouseCursor::IBeamCursor);
        }
        void setText (const String& t, bool notify = true)
        {
            text = t;
            styleRuns.clear();
            caretPos = text.length();
            selStart = selEnd = caretPos;
            scrollY = 0;
            scrollX = 0;
            ensureCaretVisible();
            repaint();
            if (notify) { if (onTextChange) onTextChange(); for (auto* l : listeners) l->textEditorTextChanged (*this); }
        }
        [[nodiscard]] const String& getText() const noexcept { return text; }
        [[nodiscard]] bool isEmpty() const noexcept { return text.isEmpty(); }
        [[nodiscard]] const std::vector<StyleRun>& getStyleRuns() const noexcept { return styleRuns; }
        void clear() { setText ({}, true); }
        void deleteSelectionIfAny()
        {
            const int lo = jmin (selStart, selEnd);
            const int hi = jmax (selStart, selEnd);
            if (hi > lo)
            {
                text = text.substring (0, lo) + text.substring (hi);
                if (! styleRuns.empty())
                    spliceStyleRuns (lo, hi - lo, 0, currentTextColour(), font);
                caretPos = selStart = selEnd = lo;
            }
        }
        void insertTextAtCaret (const String& t)
        {
            insertInternal (t, false, currentTextColour(), font);
        }
        void insertStyledText (const String& t, Colour colour, const Font& spanFont)
        {
            insertInternal (t, true, colour, spanFont);
        }
        bool undo()
        {
            if (readOnly || undoStack.empty()) return false;
            redoStack.push_back ({ text, caretPos, styleRuns });
            const auto snap = undoStack.back();
            undoStack.pop_back();
            text = snap.text;
            styleRuns = snap.styleRuns;
            caretPos = selStart = selEnd = jlimit (0, text.length(), snap.caret);
            ensureCaretVisible();
            repaint();
            if (onTextChange) onTextChange();
            for (auto* l : listeners) l->textEditorTextChanged (*this);
            return true;
        }
        bool redo()
        {
            if (readOnly || redoStack.empty()) return false;
            undoStack.push_back ({ text, caretPos, styleRuns });
            const auto snap = redoStack.back();
            redoStack.pop_back();
            text = snap.text;
            styleRuns = snap.styleRuns;
            caretPos = selStart = selEnd = jlimit (0, text.length(), snap.caret);
            ensureCaretVisible();
            repaint();
            if (onTextChange) onTextChange();
            for (auto* l : listeners) l->textEditorTextChanged (*this);
            return true;
        }
        void setCaretPosition (int p) noexcept { caretPos = jlimit (0, text.length(), p); selStart = selEnd = caretPos; ensureCaretVisible(); repaint(); }
        [[nodiscard]] int getCaretPosition() const noexcept { return caretPos; }
        void moveCaretToEnd() noexcept { setCaretPosition (text.length()); }
        void selectAll() { selStart = 0; selEnd = text.length(); caretPos = selEnd; repaint(); }
        [[nodiscard]] String getHighlightedText() const
        {
            const int lo = jmin (selStart, selEnd);
            const int hi = jmax (selStart, selEnd);
            return hi > lo ? text.substring (lo, hi) : String();
        }
        void setMultiLine (bool m, bool shouldWordWrap_ = true) noexcept { multiLine = m; wordWrap = shouldWordWrap_; repaint(); }
        void setReturnKeyStartsNewLine (bool b) noexcept { returnNewLine = b; }
        void setTabKeyUsedAsCharacter (bool b) noexcept { tabAsChar = b; }
        void setPasswordCharacter (torq_wchar c) noexcept { passChar = c; repaint(); }
        void setSelectAllWhenFocused (bool b) noexcept { selectAllOnFocus = b; }
        void setEscapeAndReturnKeysConsumed (bool b) noexcept { escapeAndReturnConsumed = b; }
        void setReadOnly (bool r) noexcept { readOnly = r; }
        [[nodiscard]] bool isReadOnly() const noexcept { return readOnly; }
        void setScrollbarsShown (bool b) { scrollbarsShown = b; repaint(); }
        void setCaretVisible (bool b) noexcept { caretVis = b; repaint(); }
        void setPopupMenuEnabled (bool) {}
        void setInputRestrictions (int maxLen, const String& allowed = {}) { maxChars = maxLen; allowedChars = allowed; }
        void setFont (const Font& f) { font = f; repaint(); }
        void applyFontToAllText (const Font& f, bool = true) { font = f; for (auto& r : styleRuns) r.font = f; repaint(); }
        void applyColourToAllText (Colour c, bool = true) { setColour (textColourId, c); for (auto& r : styleRuns) r.colour = c; repaint(); }
        void setTextToShowWhenEmpty (const String& s, Colour c) { placeholder = s; emptyTextColour = c; hasEmptyTextColour = true; repaint(); }
        void setJustification (Justification j) { just = j; }
        void setIndents (int, int) {}
        void setBorder (int) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }

        std::function<void()> onTextChange;
        std::function<void()> onReturnKey;
        std::function<void()> onEscapeKey;
        std::function<void()> onFocusLost;

        void resized() override
        {
            scrollX = 0;
            ensureCaretVisible();
        }
        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            grabKeyboardFocus();
            draggingScrollThumb = false;
            if (multiLine && scrollbarsShown)
            {
                const auto sb = getVerticalScrollBarBounds();
                if (! sb.isEmpty() && sb.contains (e.getPosition()))
                {
                    draggingScrollThumb = true;
                    updateScrollFromThumbY (e.position.y);
                    repaint();
                    return;
                }
            }
            const int idx = indexAtPoint (e.position);
            if (e.mods.isShiftDown()) { caretPos = selEnd = idx; }
            else { caretPos = selStart = selEnd = idx; }
            ensureCaretVisible();
            repaint();
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            if (draggingScrollThumb)
            {
                updateScrollFromThumbY (e.position.y);
                repaint();
                return;
            }
            caretPos = selEnd = indexAtPoint (e.position);
            ensureCaretVisible();
            repaint();
        }
        void mouseUp (const MouseEvent&) override
        {
            draggingScrollThumb = false;
        }
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            if (! multiLine) { Component::mouseWheelMove (e, w); return; }
            const auto lines = computeLineRanges (displayText());
            const int lineH = roundToInt (jmax (14.0f, font.getHeight() * 1.3f));
            const int maxScroll = jmax (0, static_cast<int> (lines.size()) * lineH - jmax (1, getHeight() - 8));
            if (maxScroll <= 0) { Component::mouseWheelMove (e, w); return; }
            wheelAccumY -= w.deltaY * 110.0f;
            const int dy = static_cast<int> (wheelAccumY);
            if (dy != 0)
            {
                wheelAccumY -= static_cast<float> (dy);
                const int next = jlimit (0, maxScroll, scrollY + dy);
                if (next != scrollY) { scrollY = next; repaint(); }
                else wheelAccumY = 0.0f;
            }
        }
        void mouseDoubleClick (const MouseEvent&) override
        {
            if (! isEnabled()) return;
            grabKeyboardFocus();
            selectAll();
        }
        void focusGained (int) override
        {
            if (selectAllOnFocus) selectAll();
            repaint();
        }
        void focusLost (int) override
        {
            selStart = selEnd = caretPos;
            repaint();
            if (onFocusLost) onFocusLost();
            for (auto* l : listeners) l->textEditorFocusLost (*this);
        }

        bool keyPressed (const KeyPress& k) override
        {
            const auto mods = k.getModifiers();
            if (mods.isCommandDown() || mods.isCtrlDown())
            {
                if (k.isKeyCode ('A')) { selectAll(); return true; }
                if (k.isKeyCode ('C')) { const auto s = getHighlightedText(); if (s.isNotEmpty()) SystemClipboard::copyTextToClipboard (s); return true; }
                if (! readOnly && k.isKeyCode ('X'))
                {
                    const auto s = getHighlightedText();
                    if (s.isNotEmpty()) { SystemClipboard::copyTextToClipboard (s); insertTextAtCaret ({}); }
                    return true;
                }
                if (! readOnly && k.isKeyCode ('V'))
                {
                    insertTextAtCaret (SystemClipboard::getTextFromClipboard());
                    return true;
                }
                if (! readOnly && k.isKeyCode ('Z'))
                {
                    return mods.isShiftDown() ? redo() : undo();
                }
                return false;
            }
            if (k.isKeyCode (KeyPress::leftKey))
            {
                int next = jmax (0, caretPos - 1);
                if (mods.isAltDown())
                {
                    next = caretPos;
                    while (next > 0 && isWordBreak (text[next - 1])) --next;
                    while (next > 0 && ! isWordBreak (text[next - 1])) --next;
                }
                if (mods.isShiftDown()) { caretPos = selEnd = next; repaint(); }
                else setCaretPosition (next);
                return true;
            }
            if (k.isKeyCode (KeyPress::rightKey))
            {
                int next = jmin (text.length(), caretPos + 1);
                if (mods.isAltDown())
                {
                    next = caretPos;
                    while (next < text.length() && isWordBreak (text[next])) ++next;
                    while (next < text.length() && ! isWordBreak (text[next])) ++next;
                }
                if (mods.isShiftDown()) { caretPos = selEnd = next; repaint(); }
                else setCaretPosition (next);
                return true;
            }
            if (multiLine && (k.isKeyCode (KeyPress::upKey) || k.isKeyCode (KeyPress::downKey)))
            {
                const auto lines = computeLineRanges (text);
                int curLine = 0, col = 0;
                for (int i = 0; i < static_cast<int> (lines.size()); ++i)
                {
                    if (caretPos >= lines[static_cast<size_t> (i)].first
                        && caretPos <= lines[static_cast<size_t> (i)].first + lines[static_cast<size_t> (i)].second)
                    {
                        curLine = i;
                        col = caretPos - lines[static_cast<size_t> (i)].first;
                        break;
                    }
                }
                const int targetLine = jlimit (0, jmax (0, static_cast<int> (lines.size()) - 1),
                                               curLine + (k.isKeyCode (KeyPress::downKey) ? 1 : -1));
                const auto [tStart, tLen] = lines[static_cast<size_t> (targetLine)];
                const int next = jlimit (0, text.length(), tStart + jmin (col, tLen));
                if (mods.isShiftDown()) { caretPos = selEnd = next; repaint(); }
                else setCaretPosition (next);
                ensureCaretVisible();
                return true;
            }
            if (k.isKeyCode (KeyPress::homeKey))
            {
                if (mods.isShiftDown()) { caretPos = selEnd = 0; repaint(); }
                else setCaretPosition (0);
                return true;
            }
            if (k.isKeyCode (KeyPress::endKey))
            {
                if (mods.isShiftDown()) { caretPos = selEnd = text.length(); repaint(); }
                else setCaretPosition (text.length());
                return true;
            }
            if (k.isKeyCode (KeyPress::escapeKey))
            {
                if (onEscapeKey) onEscapeKey();
                for (auto* l : listeners) l->textEditorEscapeKeyPressed (*this);
                return escapeAndReturnConsumed;
            }
            if (readOnly) return false;
            if (k.isKeyCode (KeyPress::tabKey) && tabAsChar)
            {
                insertTextAtCaret ("\t");
                return true;
            }
            if (k.isKeyCode (KeyPress::returnKey))
            {
                if (multiLine && returnNewLine) { insertTextAtCaret ("\n"); return true; }
                if (onReturnKey) onReturnKey();
                for (auto* l : listeners) l->textEditorReturnKeyPressed (*this);
                return escapeAndReturnConsumed;
            }
            if (k.isKeyCode (KeyPress::backspaceKey))
            {
                if (selStart != selEnd)
                {
                    insertTextAtCaret ({});
                }
                else if (caretPos > 0)
                {
                    pushUndoState();
                    const int pos = caretPos - 1;
                    text = text.substring (0, pos) + text.substring (caretPos);
                    if (! styleRuns.empty())
                        spliceStyleRuns (pos, 1, 0, currentTextColour(), font);
                    caretPos = selStart = selEnd = pos;
                    ensureCaretVisible();
                    repaint();
                    if (onTextChange) onTextChange();
                    for (auto* l : listeners) l->textEditorTextChanged (*this);
                }
                return true;
            }
            if (k.isKeyCode (KeyPress::deleteKey))
            {
                if (selStart != selEnd)
                {
                    insertTextAtCaret ({});
                }
                else if (caretPos < text.length())
                {
                    pushUndoState();
                    text = text.substring (0, caretPos) + text.substring (caretPos + 1);
                    if (! styleRuns.empty())
                        spliceStyleRuns (caretPos, 1, 0, currentTextColour(), font);
                    ensureCaretVisible();
                    repaint();
                    if (onTextChange) onTextChange();
                    for (auto* l : listeners) l->textEditorTextChanged (*this);
                }
                return true;
            }
            if (const auto ch = k.getTextCharacter(); ch >= 32)
            {
                if (allowedChars.isNotEmpty() && ! allowedChars.containsChar (ch))
                    return false;
                insertTextAtCaret (String::charToString (ch));
                return true;
            }
            return Component::keyPressed (k);
        }

        void paint (Graphics& g) override
        {
            getLookAndFeel().fillTextEditorBackground (g, getWidth(), getHeight(), *this);
            getLookAndFeel().drawTextEditorOutline (g, getWidth(), getHeight(), *this);

            const bool focused = hasKeyboardFocus (false);
            const auto sbRect = (multiLine && scrollbarsShown) ? getVerticalScrollBarBounds() : Rectangle<int>();
            const auto textArea = getLocalBounds().reduced (6, 4).withTrimmedRight (sbRect.isEmpty() ? 0 : sbRect.getWidth() + 2);
            const String shown = displayText();
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffe6e9efu);
            const Colour emptyCol = hasEmptyTextColour ? emptyTextColour : tc.withMultipliedAlpha (0.55f);
            const Colour hlCol = isColourSpecified (highlightColourId) || getLookAndFeel().isColourSpecified (highlightColourId)
                                     ? findColour (highlightColourId) : Colour (0x66ff5c1fu);
            const Colour caretCol = getLookAndFeel().isColourSpecified (CaretComponent::caretColourId)
                                        ? getLookAndFeel().findColour (CaretComponent::caretColourId) : Colour (0xffff5c1fu);
            g.setFont (font);

            if (multiLine)
            {
                g.saveState();
                g.reduceClipRegion (textArea);
                if (text.isEmpty())
                {
                    g.setColour (emptyCol);
                    g.drawFittedText (placeholder, textArea, Justification::topLeft,
                                      jmax (1, textArea.getHeight() / jmax (12, roundToInt (font.getHeight() * 1.3f))));
                }
                else
                {
                    const float lineH = jmax (14.0f, font.getHeight() * 1.3f);
                    const auto lines = computeLineRanges (shown);
                    const int maxScroll = jmax (0, static_cast<int> (lines.size()) * roundToInt (lineH) - jmax (1, textArea.getHeight()));
                    if (scrollY > maxScroll) scrollY = maxScroll;
                    const int lo = jlimit (0, shown.length(), jmin (selStart, selEnd));
                    const int hi = jlimit (0, shown.length(), jmax (selStart, selEnd));
                    for (int i = 0; i < static_cast<int> (lines.size()); ++i)
                    {
                        const float ly = static_cast<float> (textArea.getY()) + static_cast<float> (i) * lineH - static_cast<float> (scrollY);
                        if (ly + lineH < static_cast<float> (textArea.getY()) || ly > static_cast<float> (textArea.getBottom()))
                            continue;
                        const auto [start, len] = lines[static_cast<size_t> (i)];
                        if (focused && hi > lo && lo < start + len && hi > start)
                        {
                            const int s0 = jmax (0, lo - start);
                            const int s1 = jmin (len, hi - start);
                            const float x0 = static_cast<float> (textArea.getX()) + measureRangeWidth (shown, start, start + s0);
                            const float x1 = static_cast<float> (textArea.getX()) + measureRangeWidth (shown, start, start + s1);
                            g.setColour (hlCol);
                            g.fillRect (Rectangle<float> (x0, ly, jmax (3.0f, x1 - x0), lineH));
                        }
                        drawStyledRange (g, shown, start, start + len, static_cast<float> (textArea.getX()), ly, lineH, tc, static_cast<float> (textArea.getWidth()));
                        if (focused && caretVis && ! readOnly && caretPos >= start && caretPos <= start + len)
                        {
                            const float cx = static_cast<float> (textArea.getX()) + measureRangeWidth (shown, start, caretPos);
                            g.setColour (caretCol);
                            g.fillRect (Rectangle<float> (cx, ly + 1.0f, 1.5f, jmax (4.0f, lineH - 2.0f)));
                        }
                    }
                }
                g.restoreState();
                if (! sbRect.isEmpty())
                {
                    const auto lines = computeLineRanges (shown);
                    const float lineH = jmax (14.0f, font.getHeight() * 1.3f);
                    const float totalH = jmax (1.0f, static_cast<float> (lines.size()) * lineH);
                    const float visH = static_cast<float> (jmax (1, textArea.getHeight()));
                    if (totalH > visH)
                    {
                        const float trackH = static_cast<float> (sbRect.getHeight());
                        const float thumbH = jmax (18.0f, trackH * (visH / totalH));
                        const float frac = jlimit (0.0f, 1.0f, static_cast<float> (scrollY) / jmax (1.0f, totalH - visH));
                        const float thumbY = static_cast<float> (sbRect.getY()) + frac * (trackH - thumbH);
                        g.setColour (tc.withMultipliedAlpha (0.28f));
                        g.fillRoundedRectangle (Rectangle<float> (static_cast<float> (sbRect.getX() + 1), thumbY, static_cast<float> (jmax (4, sbRect.getWidth() - 2)), thumbH), 3.0f);
                    }
                }
                return;
            }

            g.saveState();
            g.reduceClipRegion (textArea);
            const float baseX = singleLineOriginX (shown, textArea);
            if (focused && selStart != selEnd && shown.isNotEmpty())
            {
                const int lo = jlimit (0, shown.length(), jmin (selStart, selEnd));
                const int hi = jlimit (0, shown.length(), jmax (selStart, selEnd));
                const float x0 = baseX + font.getStringWidthFloat (shown.substring (0, lo));
                const float x1 = baseX + font.getStringWidthFloat (shown.substring (0, hi));
                g.setColour (hlCol);
                g.fillRect (Rectangle<float> (x0, static_cast<float> (textArea.getY() + 1), jmax (2.0f, x1 - x0), static_cast<float> (textArea.getHeight() - 2)));
            }
            if (text.isEmpty())
            {
                g.setColour (emptyCol);
                g.drawText (placeholder, textArea, just, true);
            }
            else
            {
                g.setColour (tc);
                const float drawW = jmax (static_cast<float> (textArea.getWidth()), font.getStringWidthFloat (shown) + 8.0f);
                g.drawText (shown, Rectangle<float> (baseX, static_cast<float> (textArea.getY()), drawW, static_cast<float> (textArea.getHeight())), Justification::centredLeft, false);
            }

            if (focused && caretVis && ! readOnly)
            {
                const int cpos = jlimit (0, shown.length(), caretPos);
                const float cx = baseX + font.getStringWidthFloat (shown.substring (0, cpos));
                g.setColour (caretCol);
                g.fillRect (Rectangle<float> (cx, static_cast<float> (textArea.getY() + 2), 1.5f, static_cast<float> (jmax (4, textArea.getHeight() - 4))));
            }
            g.restoreState();
        }

    private:
        [[nodiscard]] float singleLineOriginX (const String& shown, Rectangle<int> textArea) const
        {
            const float strW = font.getStringWidthFloat (shown);
            const float areaW = static_cast<float> (textArea.getWidth());
            if (strW <= areaW && scrollX == 0)
            {
                if (just.testFlags (Justification::horizontallyCentred))
                    return static_cast<float> (textArea.getX()) + (areaW - strW) * 0.5f;
                if (just.testFlags (Justification::right))
                    return static_cast<float> (textArea.getRight()) - strW;
            }
            return static_cast<float> (textArea.getX()) - static_cast<float> (scrollX);
        }
        [[nodiscard]] Rectangle<int> getVerticalScrollBarBounds() const
        {
            if (! multiLine || ! scrollbarsShown) return {};
            const auto lines = computeLineRanges (displayText());
            const int lineH = roundToInt (jmax (14.0f, font.getHeight() * 1.3f));
            const int visH = jmax (1, getHeight() - 8);
            if (static_cast<int> (lines.size()) * lineH <= visH) return {};
            return { getWidth() - 10, 4, 8, visH };
        }
        void updateScrollFromThumbY (float y)
        {
            const auto lines = computeLineRanges (displayText());
            const int lineH = roundToInt (jmax (14.0f, font.getHeight() * 1.3f));
            const int visH = jmax (1, getHeight() - 8);
            const int maxScroll = jmax (0, static_cast<int> (lines.size()) * lineH - visH);
            const float frac = jlimit (0.0f, 1.0f, (y - 4.0f) / static_cast<float> (visH));
            scrollY = roundToInt (frac * static_cast<float> (maxScroll));
        }
        [[nodiscard]] int indexAtPoint (Point<float> p) const
        {
            const String shown = displayText();
            if (multiLine)
            {
                const float clickX = p.x - 6.0f;
                const float lineH = jmax (14.0f, font.getHeight() * 1.3f);
                const int targetLine = jmax (0, static_cast<int> ((p.y - 4.0f + static_cast<float> (scrollY)) / lineH));
                const auto lines = computeLineRanges (shown);
                if (! lines.empty())
                {
                    const int clampedLine = jlimit (0, static_cast<int> (lines.size()) - 1, targetLine);
                    const auto [start, len] = lines[static_cast<size_t> (clampedLine)];
                    int best = len;
                    float bestDist = 1.0e9f;
                    for (int i = 0; i <= len; ++i)
                    {
                        const float d = std::abs (measureRangeWidth (shown, start, start + i) - clickX);
                        if (d < bestDist) { bestDist = d; best = i; }
                    }
                    return jlimit (0, text.length(), start + best);
                }
            }
            const auto textArea = getLocalBounds().reduced (6, 4);
            const float clickX = p.x - singleLineOriginX (shown, textArea);
            int best = shown.length();
            float bestDist = 1.0e9f;
            for (int i = 0; i <= shown.length(); ++i)
            {
                const float d = std::abs (font.getStringWidthFloat (shown.substring (0, i)) - clickX);
                if (d < bestDist) { bestDist = d; best = i; }
            }
            return jlimit (0, text.length(), best);
        }
        [[nodiscard]] std::vector<std::pair<int, int>> computeLineRanges (const String& s) const
        {
            std::vector<std::pair<int, int>> out;
            const int len = s.length();
            const float maxW = (multiLine && wordWrap && getWidth() > 28)
                                   ? static_cast<float> (jmax (24, getWidth() - (scrollbarsShown ? 22 : 12)))
                                   : 1.0e9f;
            int start = 0;
            auto emitWrapped = [&] (int paraStart, int paraEnd)
            {
                if (paraEnd <= paraStart) { out.emplace_back (paraStart, 0); return; }
                if (maxW > 1.0e8f || measureRangeWidth (s, paraStart, paraEnd) <= maxW)
                {
                    out.emplace_back (paraStart, paraEnd - paraStart);
                    return;
                }
                int pos = paraStart;
                while (pos < paraEnd)
                {
                    int end = pos;
                    int lastSpace = -1;
                    while (end < paraEnd)
                    {
                        if (s[end] == ' ' || s[end] == '\t') lastSpace = end;
                        if (end > pos && measureRangeWidth (s, pos, end + 1) > maxW)
                            break;
                        ++end;
                    }
                    if (end == paraEnd)
                    {
                        out.emplace_back (pos, end - pos);
                        break;
                    }
                    if (lastSpace > pos)
                    {
                        out.emplace_back (pos, lastSpace - pos);
                        pos = lastSpace + 1;
                    }
                    else
                    {
                        if (end == pos) ++end;
                        out.emplace_back (pos, end - pos);
                        pos = end;
                    }
                }
            };
            for (int i = 0; i < len; ++i)
            {
                if (s[i] == '\n')
                {
                    emitWrapped (start, i);
                    start = i + 1;
                }
            }
            emitWrapped (start, len);
            return out;
        }
        void ensureCaretVisible()
        {
            if (multiLine)
            {
                const auto lines = computeLineRanges (displayText());
                const int lineH = roundToInt (jmax (14.0f, font.getHeight() * 1.3f));
                const int visH = jmax (1, getHeight() - 8);
                const int maxScroll = jmax (0, static_cast<int> (lines.size()) * lineH - visH);
                for (int i = 0; i < static_cast<int> (lines.size()); ++i)
                {
                    if (caretPos >= lines[static_cast<size_t> (i)].first && caretPos <= lines[static_cast<size_t> (i)].first + lines[static_cast<size_t> (i)].second)
                    {
                        const int ly = i * lineH;
                        if (ly < scrollY) scrollY = ly;
                        else if (ly + lineH > scrollY + visH) scrollY = ly + lineH - visH;
                        break;
                    }
                }
                scrollY = jlimit (0, maxScroll, scrollY);
            }
            else
            {
                if (getWidth() <= 16) { scrollX = 0; return; }
                const int visW = jmax (1, getWidth() - 12);
                const String shown = displayText();
                const int cpos = jlimit (0, shown.length(), caretPos);
                const int cx = roundToInt (font.getStringWidthFloat (shown.substring (0, cpos)));
                const int totalW = roundToInt (font.getStringWidthFloat (shown));
                if (totalW <= visW) scrollX = 0;
                else
                {
                    if (cx < scrollX) scrollX = cx;
                    else if (cx > scrollX + visW - 4) scrollX = cx - visW + 4;
                    scrollX = jlimit (0, jmax (0, totalW - visW + 6), scrollX);
                }
            }
        }
        [[nodiscard]] String displayText() const
        {
            if (passChar == 0 || text.isEmpty()) return text;
            String masked;
            for (int i = 0; i < text.length(); ++i) masked += String::charToString (passChar);
            return masked;
        }
        struct UndoSnapshot { String text; int caret = 0; std::vector<StyleRun> styleRuns; };
        void pushUndoState()
        {
            if (undoStack.size() >= 64)
                undoStack.erase (undoStack.begin());
            undoStack.push_back ({ text, caretPos, styleRuns });
            redoStack.clear();
        }
        [[nodiscard]] Colour currentTextColour() const
        {
            return isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                       ? findColour (textColourId) : Colour (0xffe6e9efu);
        }
        [[nodiscard]] static bool sameStyle (const StyleRun& a, Colour col, const Font& f) noexcept
        {
            return a.colour == col
                && a.font.isBold() == f.isBold()
                && a.font.isItalic() == f.isItalic()
                && a.font.isUnderlined() == f.isUnderlined()
                && std::abs (a.font.getHeight() - f.getHeight()) < 0.05f
                && a.font.getTypefaceName() == f.getTypefaceName();
        }
        void insertInternal (const String& t, bool styled, Colour colour, const Font& spanFont)
        {
            String filtered = allowedChars.isEmpty() ? t : t.retainCharacters (allowedChars);
            const int lo = jmin (selStart, selEnd);
            const int hi = jmax (selStart, selEnd);
            const int currentLen = text.length() - (hi - lo);
            if (maxChars > 0)
            {
                const int room = jmax (0, maxChars - currentLen);
                if (filtered.length() > room)
                    filtered = filtered.substring (0, room);
            }
            if (filtered.isEmpty() && hi == lo) return;
            pushUndoState();
            const int pos = (hi > lo) ? lo : caretPos;
            const int removeLen = (hi > lo) ? (hi - lo) : 0;
            if (styled && styleRuns.empty() && ! text.isEmpty())
                styleRuns.push_back ({ 0, text.length(), currentTextColour(), font });
            const String next = text.substring (0, pos) + filtered + text.substring ((hi > lo) ? hi : caretPos);
            text = next;
            if (styled || ! styleRuns.empty())
                spliceStyleRuns (pos, removeLen, filtered.length(), colour, spanFont);
            caretPos = pos + filtered.length();
            selStart = selEnd = caretPos;
            ensureCaretVisible();
            repaint();
            if (onTextChange) onTextChange();
            for (auto* l : listeners) l->textEditorTextChanged (*this);
        }
        void spliceStyleRuns (int pos, int removeLen, int insertLen, Colour insertColour, const Font& insertFont)
        {
            std::vector<StyleRun> next;
            next.reserve (styleRuns.size() + 3);
            const auto pushRun = [&next] (int len, Colour col, const Font& f)
            {
                if (len <= 0) return;
                if (! next.empty() && sameStyle (next.back(), col, f))
                    next.back().length += len;
                else
                {
                    const int s = next.empty() ? 0 : (next.back().start + next.back().length);
                    next.push_back ({ s, len, col, f });
                }
            };
            bool inserted = false;
            const int removeEnd = pos + removeLen;
            for (const auto& r : styleRuns)
            {
                const int rStart = r.start;
                const int rEnd = r.start + r.length;
                if (rEnd <= pos)
                {
                    pushRun (r.length, r.colour, r.font);
                }
                else if (rStart >= removeEnd)
                {
                    if (! inserted) { pushRun (insertLen, insertColour, insertFont); inserted = true; }
                    pushRun (r.length, r.colour, r.font);
                }
                else
                {
                    if (rStart < pos)
                        pushRun (pos - rStart, r.colour, r.font);
                    if (! inserted) { pushRun (insertLen, insertColour, insertFont); inserted = true; }
                    if (rEnd > removeEnd)
                        pushRun (rEnd - removeEnd, r.colour, r.font);
                }
            }
            if (! inserted)
                pushRun (insertLen, insertColour, insertFont);
            styleRuns = std::move (next);
        }
        [[nodiscard]] float measureRangeWidth (const String& s, int from, int to) const
        {
            if (to <= from) return 0.0f;
            if (styleRuns.empty())
                return font.getStringWidthFloat (s.substring (from, to));
            float total = 0.0f;
            int cursor = from;
            for (const auto& r : styleRuns)
            {
                const int rEnd = r.start + r.length;
                if (rEnd <= cursor) continue;
                if (r.start >= to) break;
                const int segStart = jmax (cursor, r.start);
                const int segEnd = jmin (to, rEnd);
                if (segEnd > segStart)
                {
                    total += r.font.getStringWidthFloat (s.substring (segStart, segEnd));
                    cursor = segEnd;
                }
            }
            if (cursor < to)
                total += font.getStringWidthFloat (s.substring (cursor, to));
            return total;
        }
        void drawStyledRange (Graphics& g, const String& s, int from, int to, float x, float y, float lineH, Colour defaultColour, float minWidth) const
        {
            if (to <= from) return;
            if (styleRuns.empty())
            {
                const String lineStr = s.substring (from, to);
                g.setFont (font);
                g.setColour (defaultColour);
                const float drawW = jmax (minWidth, font.getStringWidthFloat (lineStr) + 4.0f);
                g.drawText (lineStr, Rectangle<float> (x, y, drawW, lineH), Justification::centredLeft, false);
                return;
            }
            float curX = x;
            int cursor = from;
            for (const auto& r : styleRuns)
            {
                const int rEnd = r.start + r.length;
                if (rEnd <= cursor) continue;
                if (r.start >= to) break;
                const int segStart = jmax (cursor, r.start);
                const int segEnd = jmin (to, rEnd);
                if (segEnd > segStart)
                {
                    const String piece = s.substring (segStart, segEnd);
                    g.setFont (r.font);
                    g.setColour (r.colour);
                    const float w = r.font.getStringWidthFloat (piece);
                    g.drawText (piece, Rectangle<float> (curX, y, w + 4.0f, lineH), Justification::centredLeft, false);
                    curX += w;
                    cursor = segEnd;
                }
            }
            if (cursor < to)
            {
                const String piece = s.substring (cursor, to);
                g.setFont (font);
                g.setColour (defaultColour);
                const float w = font.getStringWidthFloat (piece);
                g.drawText (piece, Rectangle<float> (curX, y, w + 4.0f, lineH), Justification::centredLeft, false);
            }
        }
        [[nodiscard]] static bool isWordBreak (torq_wchar c) noexcept
        {
            return c == ' ' || c == '\t' || c == '\n' || c == '/' || c == '\\' || c == '.' || c == ',' || c == '-' || c == '_';
        }
        String text, placeholder, allowedChars;
        Colour emptyTextColour { 0xff9aa3b2u };
        torq_wchar passChar = 0;
        int caretPos = 0, selStart = 0, selEnd = 0, maxChars = 0, scrollX = 0, scrollY = 0;
        float wheelAccumY = 0.0f;
        bool multiLine = false, wordWrap = true, returnNewLine = false, tabAsChar = false, readOnly = false;
        bool escapeAndReturnConsumed = true, selectAllOnFocus = false, caretVis = true, scrollbarsShown = true;
        bool hasEmptyTextColour = false, draggingScrollThumb = false;
        Font font { 13.0f };
        Justification just = Justification::centredLeft;
        std::vector<Listener*> listeners;
        std::vector<StyleRun> styleRuns;
        std::vector<UndoSnapshot> undoStack, redoStack;
    };

    inline void Label::showEditor()
    {
        if (activeEditor != nullptr) return;
        activeEditor = std::make_shared<TextEditor> (getName());
        activeEditor->setFont (font);
        activeEditor->setJustification (justification);
        activeEditor->setText (text, false);
        activeEditor->selectAll();
        activeEditor->setBounds (getLocalBounds());
        SafePointer<Label> safe (this);
        activeEditor->onReturnKey = [safe] { if (safe != nullptr) safe->hideEditor (false); };
        activeEditor->onEscapeKey = [safe] { if (safe != nullptr) safe->hideEditor (true); };
        activeEditor->onFocusLost = [safe] { if (safe != nullptr) safe->hideEditor (safe->cancelOnFocusLoss); };
        addAndMakeVisible (activeEditor.get());
        activeEditor->grabKeyboardFocus();
        if (onEditorShow) onEditorShow();
        for (auto* l : listeners) l->editorShown (this, *activeEditor);
    }

    inline void Label::hideEditor (bool discardCurrentEditorContents)
    {
        if (activeEditor == nullptr) return;
        auto ed = std::move (activeEditor);
        removeChildComponent (ed.get());
        if (! discardCurrentEditorContents)
            setText (ed->getText(), sendNotificationSync);
        if (onEditorHide) onEditorHide();
        for (auto* l : listeners) l->editorHidden (this, *ed);
        repaint();
    }

    class ScrollBar : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000300, thumbColourId, trackColourId };
        class Listener { public: virtual ~Listener() = default; virtual void scrollBarMoved (ScrollBar*, double newStart) = 0; };

        explicit ScrollBar (bool isVert = true) : vertical (isVert) {}
        void setRangeLimits (double lo, double hi, NotificationType = sendNotificationAsync) { minV = lo; maxV = jmax (lo, hi); curStart = jlimit (minV, jmax (minV, maxV - curSize), curStart); repaint(); }
        void setCurrentRange (double start, double size, NotificationType n = sendNotificationAsync)
        {
            curSize = jmax (0.0, size);
            const double clamped = jlimit (minV, jmax (minV, maxV - curSize), start);
            const bool changed = ! approximatelyEqual (clamped, curStart, 1.0e-9);
            curStart = clamped;
            repaint();
            if (n != dontSendNotification && changed)
                for (auto* l : listeners) l->scrollBarMoved (this, curStart);
        }
        void setCurrentRangeStart (double start, NotificationType n = sendNotificationAsync) { setCurrentRange (start, curSize, n); }
        [[nodiscard]] double getCurrentRangeStart() const noexcept { return curStart; }
        [[nodiscard]] double getCurrentRangeSize() const noexcept  { return curSize; }
        [[nodiscard]] double getMinimumRangeLimit() const noexcept { return minV; }
        [[nodiscard]] double getMaximumRangeLimit() const noexcept { return maxV; }
        [[nodiscard]] bool isVertical() const noexcept { return vertical; }
        void setAutoHide (bool b) noexcept { autoHide = b; }
        void addListener (Listener* l) { if (l && std::find (listeners.begin(), listeners.end(), l) == listeners.end()) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }

        [[nodiscard]] Rectangle<int> getThumbBounds() const noexcept
        {
            const auto bounds = getLocalBounds();
            const double span = jmax (1.0e-9, maxV - minV);
            const double sizeFrac  = jlimit (0.05, 1.0, curSize / span);
            const double maxStart  = jmax (0.0, (maxV - minV) - curSize);
            const double posFrac   = maxStart > 1.0e-9 ? jlimit (0.0, 1.0, (curStart - minV) / maxStart) : 0.0;
            if (vertical)
            {
                const int th = jlimit (12, jmax (12, bounds.getHeight()), roundToInt (static_cast<double> (bounds.getHeight()) * sizeFrac));
                const int ty = roundToInt (static_cast<double> (jmax (0, bounds.getHeight() - th)) * posFrac);
                return { bounds.getX(), bounds.getY() + ty, bounds.getWidth(), th };
            }
            const int tw = jlimit (12, jmax (12, bounds.getWidth()), roundToInt (static_cast<double> (bounds.getWidth()) * sizeFrac));
            const int tx = roundToInt (static_cast<double> (jmax (0, bounds.getWidth() - tw)) * posFrac);
            return { bounds.getX() + tx, bounds.getY(), tw, bounds.getHeight() };
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            const auto thumb = getThumbBounds();
            const double maxStart = jmax (0.0, (maxV - minV) - curSize);
            if (maxStart <= 1.0e-9) return;
            if (thumb.contains (e.getPosition()))
            {
                draggingThumb = true;
                dragStartMouse = vertical ? e.position.y : e.position.x;
                dragStartVal = curStart;
            }
            else
            {
                const double pos = vertical ? static_cast<double> (e.position.y - thumb.getHeight() * 0.5)
                                            : static_cast<double> (e.position.x - thumb.getWidth() * 0.5);
                const double track = static_cast<double> (jmax (1, (vertical ? getHeight() - thumb.getHeight() : getWidth() - thumb.getWidth())));
                setCurrentRangeStart (minV + jlimit (0.0, 1.0, pos / track) * maxStart, sendNotificationSync);
                draggingThumb = true;
                dragStartMouse = vertical ? e.position.y : e.position.x;
                dragStartVal = curStart;
            }
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (! draggingThumb || ! isEnabled()) return;
            const auto thumb = getThumbBounds();
            const double maxStart = jmax (0.0, (maxV - minV) - curSize);
            const double track = static_cast<double> (jmax (1, (vertical ? getHeight() - thumb.getHeight() : getWidth() - thumb.getWidth())));
            const double deltaPx = static_cast<double> ((vertical ? e.position.y : e.position.x) - dragStartMouse);
            setCurrentRangeStart (dragStartVal + (deltaPx / track) * maxStart, sendNotificationSync);
        }
        void mouseUp (const MouseEvent&) override { draggingThumb = false; }
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            const double maxStart = jmax (0.0, (maxV - minV) - curSize);
            const double delta = vertical ? -static_cast<double> (w.deltaY) : -static_cast<double> (std::abs (w.deltaX) > 1.0e-6f ? w.deltaX : w.deltaY);
            if (maxStart <= 1.0e-6 || std::abs (delta) <= 1.0e-6)
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            setCurrentRangeStart (curStart + delta * curSize * 0.35, sendNotificationSync);
        }

        void paint (Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            if (bounds.isEmpty()) return;
            const auto tb = getThumbBounds();
            const int thumbStart = vertical ? tb.getY() : tb.getX();
            const int thumbSize  = vertical ? tb.getHeight() : tb.getWidth();
            getLookAndFeel().drawScrollbar (g, *this, bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(),
                                            vertical, thumbStart, thumbSize, isMouseOver(), draggingThumb);
        }
    private:
        bool vertical = true, autoHide = true, draggingThumb = false;
        double minV = 0.0, maxV = 1.0, curStart = 0.0, curSize = 1.0;
        float dragStartMouse = 0.0f;
        double dragStartVal = 0.0;
        std::vector<Listener*> listeners;
    };

    inline void LookAndFeel::drawButtonBackground (Graphics& g, Button& button, const Colour& backgroundColour, bool highlighted, bool down)
    {
        const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
        auto fill = backgroundColour;
        if (down)             fill = fill.brighter (0.18f);
        else if (highlighted) fill = fill.brighter (0.10f);
        if (! button.isEnabled()) fill = fill.withMultipliedAlpha (0.5f);
        g.setColour (fill);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (button.getToggleState() ? fill.brighter (0.35f) : Colour (0xff434a54u));
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
    }

    inline void LookAndFeel::drawToggleButton (Graphics& g, ToggleButton& button, bool highlighted, bool down)
    {
        const auto b = button.getLocalBounds().toFloat();
        const float box = jmin (16.0f, jmax (10.0f, b.getHeight() - 6.0f));
        const Rectangle<float> bx (b.getX() + 2.0f, b.getCentreY() - box * 0.5f, box, box);
        const bool on = button.getToggleState();
        const Colour tickCol = button.isEnabled()
                                   ? (button.isColourSpecified (ToggleButton::tickColourId) || isColourSpecified (ToggleButton::tickColourId)
                                          ? button.findColour (ToggleButton::tickColourId) : Colour (0xffff5c1fu))
                                   : (button.isColourSpecified (ToggleButton::tickDisabledColourId) || isColourSpecified (ToggleButton::tickDisabledColourId)
                                          ? button.findColour (ToggleButton::tickDisabledColourId) : Colour (0xff555d68u));
        Colour boxFill = on ? tickCol : (highlighted || down ? Colour (0xff2c323bu) : Colour (0xff1c2026u));
        if (! button.isEnabled()) boxFill = boxFill.withMultipliedAlpha (0.5f);
        g.setColour (boxFill);
        g.fillRoundedRectangle (bx, 3.0f);
        g.setColour (on ? tickCol.brighter (0.2f) : (highlighted ? tickCol.withAlpha (0.7f) : Colour (0xff4a525eu)));
        g.drawRoundedRectangle (bx.reduced (0.5f), 3.0f, 1.0f);

        if (on)
        {
            Path tick;
            tick.startNewSubPath (bx.getX() + box * 0.22f, bx.getCentreY() + box * 0.02f);
            tick.lineTo (bx.getX() + box * 0.43f, bx.getY() + box * 0.72f);
            tick.lineTo (bx.getRight() - box * 0.20f, bx.getY() + box * 0.27f);
            g.setColour (Colours::white.withAlpha (button.isEnabled() ? 1.0f : 0.5f));
            g.strokePath (tick, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
        }

        Colour tc = button.isColourSpecified (ToggleButton::textColourId) || isColourSpecified (ToggleButton::textColourId)
                        ? button.findColour (ToggleButton::textColourId) : Colour (0xffe6e9efu);
        if (! button.isEnabled()) tc = tc.withMultipliedAlpha (0.45f);
        g.setColour (tc);
        g.setFont (Font (13.0f));
        g.drawText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft (roundToInt (box) + 8), Justification::centredLeft);
    }

    inline void LookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int width, int height,
                                               float sliderPos, float, float, int style, Slider& slider)
    {
        const auto area = Rectangle<int> (x, y, width, height).toFloat();
        if (area.isEmpty()) return;
        const bool enabled = slider.isEnabled();
        const Colour bgCol = slider.isColourSpecified (Slider::backgroundColourId) || isColourSpecified (Slider::backgroundColourId)
                                 ? slider.findColour (Slider::backgroundColourId) : Colour (0xff16191du);
        const Colour trackCol = slider.isColourSpecified (Slider::trackColourId) || isColourSpecified (Slider::trackColourId)
                                    ? slider.findColour (Slider::trackColourId) : Colour (0xff4a9fe0u);
        const Colour thumbCol = slider.isColourSpecified (Slider::thumbColourId) || isColourSpecified (Slider::thumbColourId)
                                    ? slider.findColour (Slider::thumbColourId) : Colour (0xffe6e9efu);
        const float alpha = enabled ? 1.0f : 0.45f;

        if (style == Slider::LinearBar || style == Slider::LinearBarVertical)
        {
            const auto r = area.reduced (1.0f);
            g.setColour (bgCol.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (trackCol.withMultipliedAlpha (alpha));
            if (style == Slider::LinearBarVertical)
            {
                const float h = jlimit (0.0f, r.getHeight(), r.getBottom() - sliderPos);
                g.fillRoundedRectangle ({ r.getX(), r.getBottom() - h, r.getWidth(), h }, 3.0f);
            }
            else
            {
                const float w = jlimit (0.0f, r.getWidth(), sliderPos - r.getX());
                g.fillRoundedRectangle ({ r.getX(), r.getY(), w, r.getHeight() }, 3.0f);
            }
            g.setColour (Colour (0xff434a54u).withMultipliedAlpha (alpha));
            g.drawRoundedRectangle (r, 3.0f, 1.0f);
            if (slider.getTextBoxPosition() == Slider::NoTextBox && r.getWidth() >= 20.0f && r.getHeight() >= 12.0f)
            {
                const Colour tc = slider.isColourSpecified (Slider::textBoxTextColourId) || isColourSpecified (Slider::textBoxTextColourId)
                                      ? slider.findColour (Slider::textBoxTextColourId) : Colour (0xffe6e9efu);
                g.setColour (tc.withMultipliedAlpha (alpha));
                g.setFont (Font (jlimit (9.5f, 12.0f, r.getHeight() * 0.65f)));
                g.drawText (slider.getTextFromValue (slider.getValue()), r.reduced (3.0f, 0.0f), Justification::centred, true);
            }
            return;
        }

        if (style == Slider::LinearVertical)
        {
            const float trackW = jlimit (3.0f, 6.0f, area.getWidth() * 0.25f);
            const float cx = area.getCentreX();
            const float topY = area.getY() + 6.0f;
            const float botY = area.getBottom() - 6.0f;
            const float py = jlimit (topY, botY, sliderPos);
            g.setColour (bgCol.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle ({ cx - trackW * 0.5f, topY, trackW, jmax (1.0f, botY - topY) }, trackW * 0.5f);
            g.setColour (trackCol.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle ({ cx - trackW * 0.5f, py, trackW, jmax (0.0f, botY - py) }, trackW * 0.5f);
            const float thumbR = jlimit (5.0f, 8.0f, area.getWidth() * 0.35f);
            g.setColour (thumbCol.withMultipliedAlpha (alpha));
            g.fillEllipse (cx - thumbR, py - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }
        else
        {
            const float trackH = jlimit (3.0f, 6.0f, area.getHeight() * 0.28f);
            const float cy = area.getCentreY();
            const float leftX = area.getX() + 6.0f;
            const float rightX = area.getRight() - 6.0f;
            const float px = jlimit (leftX, rightX, sliderPos);
            g.setColour (bgCol.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle ({ leftX, cy - trackH * 0.5f, jmax (1.0f, rightX - leftX), trackH }, trackH * 0.5f);
            g.setColour (trackCol.withMultipliedAlpha (alpha));
            g.fillRoundedRectangle ({ leftX, cy - trackH * 0.5f, jmax (0.0f, px - leftX), trackH }, trackH * 0.5f);
            const float thumbR = jlimit (5.0f, 7.5f, area.getHeight() * 0.36f);
            g.setColour (thumbCol.withMultipliedAlpha (alpha));
            g.fillEllipse (px - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }
    }

    inline void LookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int width, int height,
                                               float sliderPosProportional, float rotaryStartAngle, float rotaryEndAngle, Slider& slider)
    {
        const auto bounds = Rectangle<int> (x, y, width, height).toFloat().reduced (3.0f);
        const float diam = jmin (bounds.getWidth(), bounds.getHeight());
        if (diam < 6.0f) return;
        const float radius = diam * 0.5f;
        const float cx = bounds.getCentreX();
        const float cy = bounds.getCentreY();
        const float lineW = jlimit (2.0f, 4.0f, radius * 0.16f);
        const float arcR = radius - lineW * 0.5f;
        const float angle = rotaryStartAngle + jlimit (0.0f, 1.0f, sliderPosProportional) * (rotaryEndAngle - rotaryStartAngle);
        const float alpha = slider.isEnabled() ? 1.0f : 0.45f;

        const Colour outlineCol = slider.isColourSpecified (Slider::rotarySliderOutlineColourId) || isColourSpecified (Slider::rotarySliderOutlineColourId)
                                      ? slider.findColour (Slider::rotarySliderOutlineColourId) : Colour (0xff353c46u);
        const Colour fillCol = slider.isColourSpecified (Slider::rotarySliderFillColourId) || isColourSpecified (Slider::rotarySliderFillColourId)
                                   ? slider.findColour (Slider::rotarySliderFillColourId) : Colour (0xff4a9fe0u);
        const Colour thumbCol = slider.isColourSpecified (Slider::thumbColourId) || isColourSpecified (Slider::thumbColourId)
                                    ? slider.findColour (Slider::thumbColourId) : Colour (0xffe6e9efu);

        // Subtle dial face
        const float knobR = jmax (2.0f, arcR - lineW * 0.9f);
        g.setColour (outlineCol.darker (0.45f).withMultipliedAlpha (alpha));
        g.fillEllipse (cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f);
        g.setColour (outlineCol.withMultipliedAlpha (alpha));
        g.drawEllipse (cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f, 1.0f);

        // Background track arc
        Path trackArc;
        trackArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour (outlineCol.withMultipliedAlpha (alpha));
        g.strokePath (trackArc, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));

        // Active value arc
        if (sliderPosProportional > 0.002f)
        {
            Path valArc;
            valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
            g.setColour (fillCol.withMultipliedAlpha (alpha));
            g.strokePath (valArc, PathStrokeType (lineW, PathStrokeType::curved, PathStrokeType::rounded));
        }

        // Pointer tick from center toward edge
        const float innerR = knobR * 0.25f;
        const float outerR = knobR * 0.85f;
        const float dx = std::sin (angle), dy = -std::cos (angle);
        g.setColour (thumbCol.withMultipliedAlpha (alpha));
        g.drawLine (cx + dx * innerR, cy + dy * innerR, cx + dx * outerR, cy + dy * outerR, jmax (1.6f, lineW * 0.7f));
    }

    inline void LookAndFeel::drawComboBox (Graphics& g, int width, int height, bool, int, int, int, int, ComboBox& box)
    {
        const auto r = Rectangle<int> (width, height).toFloat().reduced (0.5f);
        const Colour bg = box.isColourSpecified (ComboBox::backgroundColourId) || isColourSpecified (ComboBox::backgroundColourId)
                              ? box.findColour (ComboBox::backgroundColourId) : Colour (0xff262a32u);
        g.setColour (box.isMouseOver (true) ? bg.brighter (0.08f) : bg);
        g.fillRoundedRectangle (r, 4.0f);
        const Colour ol = box.isColourSpecified (ComboBox::outlineColourId) || isColourSpecified (ComboBox::outlineColourId)
                              ? box.findColour (ComboBox::outlineColourId) : Colour (0xff434a54u);
        g.setColour (ol);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);

        const auto arrow = Rectangle<float> (static_cast<float> (width) - 20.0f, 0.0f, 12.0f, static_cast<float> (height)).withSizeKeepingCentre (8.0f, 5.0f);
        Path chevron;
        chevron.startNewSubPath (arrow.getX(), arrow.getY());
        chevron.lineTo (arrow.getCentreX(), arrow.getBottom());
        chevron.lineTo (arrow.getRight(), arrow.getY());
        const Colour ac = box.isColourSpecified (ComboBox::arrowColourId) || isColourSpecified (ComboBox::arrowColourId)
                              ? box.findColour (ComboBox::arrowColourId) : Colour (0xff9aa3b2u);
        g.setColour (ac.withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.4f));
        g.strokePath (chevron, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
    }

    inline void LookAndFeel::drawScrollbar (Graphics& g, ScrollBar& bar, int x, int y, int width, int height,
                                            bool isVertical, int thumbStartPosition, int thumbSize, bool isMouseOver, bool isMouseDown)
    {
        if (bar.isColourSpecified (ScrollBar::trackColourId) || isColourSpecified (ScrollBar::trackColourId))
        {
            const Colour track = bar.findColour (ScrollBar::trackColourId);
            if (! track.isTransparent()) { g.setColour (track); g.fillRect (x, y, width, height); }
        }
        if (thumbSize <= 0) return;
        const Rectangle<float> tb = isVertical
            ? Rectangle<int> (x, thumbStartPosition, width, thumbSize).toFloat().reduced (1.5f, 1.0f)
            : Rectangle<int> (thumbStartPosition, y, thumbSize, height).toFloat().reduced (1.0f, 1.5f);
        const Colour thumb = bar.isColourSpecified (ScrollBar::thumbColourId) || isColourSpecified (ScrollBar::thumbColourId)
                                 ? bar.findColour (ScrollBar::thumbColourId) : Colour (0xff666e7au);
        g.setColour (isMouseDown ? thumb.brighter (0.28f) : isMouseOver ? thumb.brighter (0.14f) : thumb);
        g.fillRoundedRectangle (tb, jmin (tb.getWidth(), tb.getHeight()) * 0.5f);
    }

    inline void LookAndFeel::fillTextEditorBackground (Graphics& g, int width, int height, TextEditor& editor)
    {
        const Colour bg = editor.isColourSpecified (TextEditor::backgroundColourId) || isColourSpecified (TextEditor::backgroundColourId)
                              ? editor.findColour (TextEditor::backgroundColourId) : Colour (0xff14171cu);
        g.setColour (bg);
        g.fillRoundedRectangle (Rectangle<int> (width, height).toFloat(), 3.0f);
    }

    inline void LookAndFeel::drawTextEditorOutline (Graphics& g, int width, int height, TextEditor& editor)
    {
        if (! editor.isEnabled()) return;
        const bool focused = editor.hasKeyboardFocus (true) && ! editor.isReadOnly();
        const int colId = focused ? TextEditor::focusedOutlineColourId : TextEditor::outlineColourId;
        const Colour ol = editor.isColourSpecified (colId) || isColourSpecified (colId)
                              ? editor.findColour (colId) : (focused ? Colour (0xffff5c1fu) : Colour (0xff3a404cu));
        g.setColour (ol);
        g.drawRoundedRectangle (Rectangle<int> (width, height).toFloat().reduced (0.5f), 3.0f, focused ? 1.5f : 1.0f);
    }

    class Viewport : public Component, private ScrollBar::Listener
    {
    public:
        explicit Viewport (const String& name = {}) : Component (name)
        {
            vBar.addListener (this);
            hBar.addListener (this);
            addChildComponent (vBar);
            addChildComponent (hBar);
        }
        void setViewedComponent (Component* c, bool deleteWhenRemoved = true)
        {
            if (viewed && viewed != c)
            {
                removeChildComponent (viewed);
                if (ownsViewed) delete viewed;
            }
            viewed = c; ownsViewed = deleteWhenRemoved;
            if (viewed) addAndMakeVisible (viewed, 0);
            updateScrollBars();
        }
        [[nodiscard]] Component* getViewedComponent() const noexcept { return viewed; }
        void setScrollBarsShown (bool showV, bool showH, bool = false, bool = false) { showVert = showV; showHoriz = showH; updateScrollBars(); }
        void setScrollBarThickness (int t) noexcept { sbThick = jmax (6, t); updateScrollBars(); }
        void setSingleStepSizes (int sx, int sy) noexcept { stepX = jmax (1, sx); stepY = jmax (1, sy); }
        [[nodiscard]] int getScrollBarThickness() const noexcept { return sbThick; }
        void setViewPosition (int x, int y)
        {
            const int maxX = viewed ? jmax (0, viewed->getWidth() - getMaximumVisibleWidth()) : 0;
            const int maxY = viewed ? jmax (0, viewed->getHeight() - getMaximumVisibleHeight()) : 0;
            viewX = jlimit (0, maxX, x);
            viewY = jlimit (0, maxY, y);
            if (viewed) viewed->setTopLeftPosition (-viewX, -viewY);
            syncScrollBars();
            repaint();
        }
        void setViewPosition (Point<int> p) { setViewPosition (p.x, p.y); }
        [[nodiscard]] Point<int> getViewPosition() const noexcept { return { viewX, viewY }; }
        [[nodiscard]] int getViewPositionX() const noexcept { return viewX; }
        [[nodiscard]] int getViewPositionY() const noexcept { return viewY; }
        [[nodiscard]] int getMaximumVisibleWidth() const noexcept  { return jmax (0, getWidth() - (isVerticalScrollBarShown() ? sbThick : 0)); }
        [[nodiscard]] int getMaximumVisibleHeight() const noexcept { return jmax (0, getHeight() - (isHorizontalScrollBarShown() ? sbThick : 0)); }
        [[nodiscard]] ScrollBar& getVerticalScrollBar() noexcept   { return vBar; }
        [[nodiscard]] ScrollBar& getHorizontalScrollBar() noexcept { return hBar; }
        [[nodiscard]] bool isVerticalScrollBarShown() const noexcept { return showVert && viewed != nullptr && viewed->getHeight() > getHeight(); }
        [[nodiscard]] bool isHorizontalScrollBarShown() const noexcept { return showHoriz && viewed != nullptr && viewed->getWidth() > getWidth(); }
        void resized() override { updateScrollBars(); }
        void childBoundsChanged (Component* c) override { if (c == viewed) updateScrollBars(); }
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            if (! viewed) { Component::mouseWheelMove (e, w); return; }
            const int maxX = jmax (0, viewed->getWidth() - getMaximumVisibleWidth());
            const int maxY = jmax (0, viewed->getHeight() - getMaximumVisibleHeight());
            if (maxX <= 0 && maxY <= 0) { Component::mouseWheelMove (e, w); return; }

            float rawX = w.deltaX;
            float rawY = w.deltaY;
            if ((maxY <= 0 && maxX > 0 && std::abs (rawX) <= 1.0e-6f && std::abs (rawY) > 1.0e-6f)
                || (e.mods.isShiftDown() && maxX > 0 && std::abs (rawX) <= 1.0e-6f && std::abs (rawY) > 1.0e-6f))
            {
                rawX = rawY;
                rawY = 0.0f;
            }

            const bool canUseX = (maxX > 0 && std::abs (rawX) > 1.0e-6f);
            const bool canUseY = (maxY > 0 && std::abs (rawY) > 1.0e-6f);
            if (! canUseX && ! canUseY) { Component::mouseWheelMove (e, w); return; }

            if (canUseX) wheelAccumX -= rawX * static_cast<float> (stepX) * 7.5f;
            if (canUseY) wheelAccumY -= rawY * static_cast<float> (stepY) * 6.5f;
            const int dx = static_cast<int> (wheelAccumX);
            const int dy = static_cast<int> (wheelAccumY);
            if (dx != 0) wheelAccumX -= static_cast<float> (dx);
            if (dy != 0) wheelAccumY -= static_cast<float> (dy);
            if (dx != 0 || dy != 0)
            {
                const int prevX = viewX, prevY = viewY;
                setViewPosition (viewX + dx, viewY + dy);
                if (viewX == prevX) wheelAccumX = 0.0f;
                if (viewY == prevY) wheelAccumY = 0.0f;
            }
        }
        ~Viewport() override
        {
            vBar.removeListener (this);
            hBar.removeListener (this);
            if (viewed && ownsViewed) { removeChildComponent (viewed); delete viewed; }
        }
    private:
        void scrollBarMoved (ScrollBar* bar, double newStart) override
        {
            if (bar == &vBar) setViewPosition (viewX, roundToInt (newStart));
            else if (bar == &hBar) setViewPosition (roundToInt (newStart), viewY);
        }
        void updateScrollBars()
        {
            const bool needV = isVerticalScrollBarShown();
            const bool needH = isHorizontalScrollBarShown();
            vBar.setVisible (needV);
            hBar.setVisible (needH);
            if (needV) vBar.setBounds (getWidth() - sbThick, 0, sbThick, getHeight() - (needH ? sbThick : 0));
            if (needH) hBar.setBounds (0, getHeight() - sbThick, getWidth() - (needV ? sbThick : 0), sbThick);
            const int maxX = viewed ? jmax (0, viewed->getWidth() - getMaximumVisibleWidth()) : 0;
            const int maxY = viewed ? jmax (0, viewed->getHeight() - getMaximumVisibleHeight()) : 0;
            viewX = jlimit (0, maxX, viewX);
            viewY = jlimit (0, maxY, viewY);
            if (viewed) viewed->setTopLeftPosition (-viewX, -viewY);
            syncScrollBars();
        }
        void syncScrollBars()
        {
            if (viewed)
            {
                vBar.setRangeLimits (0.0, static_cast<double> (jmax (1, viewed->getHeight())), dontSendNotification);
                vBar.setCurrentRange (static_cast<double> (viewY), static_cast<double> (jmax (1, getMaximumVisibleHeight())), dontSendNotification);
                hBar.setRangeLimits (0.0, static_cast<double> (jmax (1, viewed->getWidth())), dontSendNotification);
                hBar.setCurrentRange (static_cast<double> (viewX), static_cast<double> (jmax (1, getMaximumVisibleWidth())), dontSendNotification);
            }
        }
        Component* viewed = nullptr;
        bool ownsViewed = false, showVert = true, showHoriz = true;
        int viewX = 0, viewY = 0, sbThick = 10, stepX = 12, stepY = 22;
        float wheelAccumX = 0.0f, wheelAccumY = 0.0f;
        ScrollBar vBar { true }, hBar { false };
    };

    //==========================================================================
    // ListBox, TableHeaderComponent, TableListBox, TreeView, TabbedComponent, GroupComponent
    class ListBoxModel
    {
    public:
        virtual ~ListBoxModel() = default;
        virtual int getNumRows() = 0;
        virtual void paintListBoxItem (int rowNumber, Graphics& g, int width, int height, bool rowIsSelected) = 0;
        virtual Component* refreshComponentForRow (int, bool, Component* existing) { return existing; }
        virtual void listBoxItemClicked (int, const MouseEvent&) {}
        virtual void listBoxItemDoubleClicked (int, const MouseEvent&) {}
        virtual void selectedRowsChanged (int) {}
        static bool& defaultKeyNotOverridden() noexcept { thread_local bool flag = false; return flag; }
        virtual void deleteKeyPressed (int) { ListBoxModel::defaultKeyNotOverridden() = true; }
        virtual void returnKeyPressed (int) { ListBoxModel::defaultKeyNotOverridden() = true; }
        virtual var getDragSourceDescription (const SparseSet<int>&) { return {}; }
    };

    class ListBox : public Component, protected ScrollBar::Listener
    {
    public:
        enum ColourIds { backgroundColourId = 0x1002800, outlineColourId, textColourId };
        explicit ListBox (const String& name = {}, ListBoxModel* m = nullptr) : Component (name), model (m)
        {
            setWantsKeyboardFocus (true);
            vScroll.addListener (this);
            addChildComponent (vScroll);
        }
        ~ListBox() override { vScroll.removeListener (this); }

        void setModel (ListBoxModel* m) { model = m; updateContent(); }
        [[nodiscard]] ListBoxModel* getModel() const noexcept { return model; }
        void setRowHeight (int h) noexcept { rowHeight = jmax (1, h); updateScrollBar(); repaint(); }
        [[nodiscard]] int getRowHeight() const noexcept { return rowHeight; }
        void setMultipleSelectionEnabled (bool b) noexcept { multiSelect = b; }
        void setRowSelectedOnMouseDown (bool b) noexcept { selectOnDown = b; }
        [[nodiscard]] int getVisibleRowWidth() const noexcept { return jmax (0, getWidth() - (vScroll.isVisible() ? scrollBarW : 0)); }
        void setOutlineThickness (int) {}
        void updateContent() { updateScrollBar(); repaint(); }
        void selectRow (int row, bool dontScroll = false, bool deselectOthers = true)
        {
            if (deselectOthers) selected.clear();
            if (row >= 0 && (! model || row < model->getNumRows()))
            {
                selected.addRange ({ row, row + 1 });
                lastSelected = row;
                if (! dontScroll) scrollToEnsureRowIsOnscreen (row);
            }
            if (model) model->selectedRowsChanged (lastSelected);
            repaint();
        }
        void deselectAllRows() { selected.clear(); lastSelected = -1; if (model) model->selectedRowsChanged (-1); repaint(); }
        void setSelectedRows (const SparseSet<int>& s, NotificationType n = sendNotification)
        {
            selected = s;
            lastSelected = getSelectedRow();
            if (n != dontSendNotification && model) model->selectedRowsChanged (lastSelected);
            repaint();
        }
        [[nodiscard]] int getSelectedRow (int index = 0) const noexcept { return index < selected.size() ? selected[index] : -1; }
        [[nodiscard]] int getNumSelectedRows() const noexcept { return selected.size(); }
        [[nodiscard]] SparseSet<int> getSelectedRows() const { return selected; }
        [[nodiscard]] bool isRowSelected (int r) const noexcept { return selected.contains (r); }
        void scrollToEnsureRowIsOnscreen (int row)
        {
            if (row < 0) return;
            const int visH = jmax (1, getHeight() - getContentTopOffset() - getContentBottomOffset());
            const int rowTop = row * rowHeight;
            const int rowBot = rowTop + rowHeight;
            if (rowTop < scrollY) setScrollY (rowTop);
            else if (rowBot > scrollY + visH) setScrollY (rowBot - visH);
        }
        [[nodiscard]] Rectangle<int> getRowPosition (int row, bool relativeToComponentTopLeft) const noexcept
        {
            const int y = getContentTopOffset() + row * rowHeight - (relativeToComponentTopLeft ? scrollY : 0);
            return { 0, y, getVisibleRowWidth(), rowHeight };
        }
        [[nodiscard]] int getRowContainingPosition (int, int y) const noexcept
        {
            const int top = getContentTopOffset();
            if (y < top) return -1;
            const int r = (y - top + scrollY) / jmax (1, rowHeight);
            if (model && ! isPositiveAndBelow (r, model->getNumRows())) return -1;
            return r;
        }
        [[nodiscard]] Viewport* getViewport() noexcept { return &vp; }
        [[nodiscard]] ScrollBar& getVerticalScrollBar() noexcept { return vScroll; }

        void resized() override { updateScrollBar(); }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled() || ! model) return;
            grabKeyboardFocus();
            const int row = getRowContainingPosition (e.x, e.y);
            pressedRow = row;
            dragStarted = false;
            if (row < 0)
            {
                if (! e.mods.isPopupMenu()) deselectAllRows();
                return;
            }
            if (selectOnDown || e.mods.isPopupMenu())
            {
                applyRowSelectionOnClick (row, e);
                handleRowClicked (row, e);
            }
        }

        void mouseDrag (const MouseEvent& e) override;

        void mouseUp (const MouseEvent& e) override
        {
            const int row = pressedRow;
            const bool didDrag = dragStarted;
            pressedRow = -1;
            dragStarted = false;
            if (! isEnabled() || ! model || selectOnDown || didDrag || e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown())
                return;
            const int upRow = getRowContainingPosition (e.x, e.y);
            if (row >= 0 && upRow == row)
            {
                applyRowSelectionOnClick (row, e);
                handleRowClicked (row, e);
            }
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (! isEnabled() || ! model) return;
            const int row = getRowContainingPosition (e.x, e.y);
            if (row >= 0) handleRowDoubleClicked (row, e);
        }

        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            const int n = model ? model->getNumRows() : 0;
            const int totalH = n * rowHeight;
            const int visH = jmax (1, getHeight() - getContentTopOffset() - getContentBottomOffset());
            if (totalH <= visH || std::abs (w.deltaY) <= 1.0e-6f)
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            wheelAccumY -= w.deltaY * static_cast<float> (rowHeight) * 6.0f;
            const int dy = static_cast<int> (wheelAccumY);
            if (dy != 0)
            {
                wheelAccumY -= static_cast<float> (dy);
                const int prev = scrollY;
                setScrollY (scrollY + dy);
                if (scrollY == prev) wheelAccumY = 0.0f;
            }
        }

        bool keyPressed (const KeyPress& k) override
        {
            if (! model) return false;
            const int n = model->getNumRows();
            if (n <= 0) return false;
            const int cur = lastSelected >= 0 ? lastSelected : getSelectedRow();
            const int pageRows = jmax (1, (getHeight() - getContentTopOffset() - getContentBottomOffset()) / jmax (1, rowHeight) - 1);
            if (k.isKeyCode (KeyPress::downKey))
            {
                selectRow (jmin (n - 1, cur < 0 ? 0 : cur + 1), false, ! (multiSelect && k.getModifiers().isShiftDown()));
                return true;
            }
            if (k.isKeyCode (KeyPress::upKey))
            {
                selectRow (jmax (0, cur < 0 ? 0 : cur - 1), false, ! (multiSelect && k.getModifiers().isShiftDown()));
                return true;
            }
            if (k.isKeyCode (KeyPress::pageDownKey))
            {
                selectRow (jmin (n - 1, cur < 0 ? pageRows : cur + pageRows), false, true);
                return true;
            }
            if (k.isKeyCode (KeyPress::pageUpKey))
            {
                selectRow (jmax (0, cur < 0 ? 0 : cur - pageRows), false, true);
                return true;
            }
            if (k.isKeyCode (KeyPress::homeKey)) { selectRow (0, false, true); return true; }
            if (k.isKeyCode (KeyPress::endKey))  { selectRow (n - 1, false, true); return true; }
            if (k.isKeyCode (KeyPress::returnKey) && cur >= 0)
            {
                ListBoxModel::defaultKeyNotOverridden() = false;
                model->returnKeyPressed (cur);
                return ! ListBoxModel::defaultKeyNotOverridden();
            }
            if ((k.isKeyCode (KeyPress::deleteKey) || k.isKeyCode (KeyPress::backspaceKey)) && cur >= 0)
            {
                ListBoxModel::defaultKeyNotOverridden() = false;
                model->deleteKeyPressed (cur);
                return ! ListBoxModel::defaultKeyNotOverridden();
            }
            if (multiSelect && k.isKeyCode ('A') && (k.getModifiers().isCommandDown() || k.getModifiers().isCtrlDown()))
            {
                SparseSet<int> all;
                all.addRange ({ 0, n });
                setSelectedRows (all, sendNotification);
                return true;
            }
            return Component::keyPressed (k);
        }

        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff181b20u);
            g.fillAll (bg);
            if (! model) return;
            const int top = getContentTopOffset();
            const int visH = getHeight() - top - getContentBottomOffset();
            if (visH <= 0) return;
            const int n = model->getNumRows();
            const int rowW = getVisibleRowWidth();
            const int first = jmax (0, scrollY / jmax (1, rowHeight));
            Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion ({ 0, top, rowW, visH });
            for (int i = first; i < n; ++i)
            {
                const int y = top + i * rowHeight - scrollY;
                if (y >= top + visH) break;
                Graphics::ScopedSaveState ss (g);
                g.setOrigin (0, y);
                model->paintListBoxItem (i, g, rowW, rowHeight, isRowSelected (i));
            }
        }

    protected:
        [[nodiscard]] virtual int getContentTopOffset() const noexcept { return 0; }
        [[nodiscard]] virtual int getContentBottomOffset() const noexcept { return 0; }
        [[nodiscard]] MouseEvent makeRowLocalEvent (int row, const MouseEvent& e) const noexcept
        {
            const int rowY = getContentTopOffset() + row * rowHeight - scrollY;
            MouseEvent rel = e;
            rel.position.y -= static_cast<float> (rowY);
            rel.mouseDownPos.y -= static_cast<float> (rowY);
            rel.mouseDownPosition.y -= static_cast<float> (rowY);
            rel.y -= rowY;
            return rel;
        }
        virtual void handleRowClicked (int row, const MouseEvent& e) { if (model) model->listBoxItemClicked (row, makeRowLocalEvent (row, e)); }
        virtual void handleRowDoubleClicked (int row, const MouseEvent& e) { if (model) model->listBoxItemDoubleClicked (row, makeRowLocalEvent (row, e)); }

        void applyRowSelectionOnClick (int row, const MouseEvent& e)
        {
            if (! model) return;
            if (e.mods.isPopupMenu())
            {
                if (! isRowSelected (row)) selectRow (row, true, true);
            }
            else if (multiSelect && e.mods.isShiftDown() && lastSelected >= 0)
            {
                const int lo = jmin (lastSelected, row);
                const int hi = jmax (lastSelected, row);
                selected.addRange ({ lo, hi + 1 });
                lastSelected = row;
                model->selectedRowsChanged (row);
                repaint();
            }
            else if (multiSelect && (e.mods.isCommandDown() || e.mods.isCtrlDown()))
            {
                if (isRowSelected (row)) selected.removeRange ({ row, row + 1 });
                else selected.addRange ({ row, row + 1 });
                lastSelected = isRowSelected (row) ? row : getSelectedRow();
                model->selectedRowsChanged (lastSelected);
                repaint();
            }
            else
            {
                selectRow (row, true, true);
            }
        }

        void setScrollY (int y)
        {
            const int n = model ? model->getNumRows() : 0;
            const int totalH = n * rowHeight;
            const int visH = jmax (1, getHeight() - getContentTopOffset() - getContentBottomOffset());
            const int clamped = jlimit (0, jmax (0, totalH - visH), y);
            if (clamped == scrollY) return;
            scrollY = clamped;
            vScroll.setCurrentRange (static_cast<double> (scrollY), static_cast<double> (visH), dontSendNotification);
            repaint();
        }
        void updateScrollBar()
        {
            const int top = getContentTopOffset();
            const int visH = jmax (1, getHeight() - top - getContentBottomOffset());
            const int n = model ? model->getNumRows() : 0;
            const int totalH = n * rowHeight;
            scrollY = jlimit (0, jmax (0, totalH - visH), scrollY);
            const bool show = totalH > visH;
            vScroll.setVisible (show);
            if (show)
            {
                vScroll.setBounds (getWidth() - scrollBarW, top, scrollBarW, visH);
                vScroll.setRangeLimits (0.0, static_cast<double> (totalH), dontSendNotification);
                vScroll.setCurrentRange (static_cast<double> (scrollY), static_cast<double> (visH), dontSendNotification);
            }
        }
        void scrollBarMoved (ScrollBar* bar, double newStart) override
        {
            if (bar == &vScroll) setScrollY (roundToInt (newStart));
        }

        ListBoxModel* model = nullptr;
        int rowHeight = 22, scrollY = 0, lastSelected = -1, scrollBarW = 10, pressedRow = -1;
        float wheelAccumY = 0.0f;
        bool multiSelect = false, selectOnDown = true, dragStarted = false;
        SparseSet<int> selected;
        ScrollBar vScroll { true };
        Viewport vp;
    };

    class TableHeaderComponent : public Component
    {
    public:
        enum ColourIds { textColourId = 0x1003800, backgroundColourId, outlineColourId, highlightColourId };
        enum ColumnPropertyFlags
        {
            visible = 1, resizable = 2, draggable = 4, appearsOnColumnMenu = 8, sortable = 16,
            notResizable = 0, notSortable = 0, defaultFlags = visible | resizable | draggable | appearsOnColumnMenu | sortable
        };
        struct Column { String name; int id = 0; int width = 100; int minW = 30; int maxW = -1; int flags = defaultFlags; };

        void addColumn (const String& name, int colId, int width, int minW = 30, int maxW = -1, int flags = defaultFlags, int = -1)
        {
            cols.push_back ({ name, colId, width, minW, maxW, flags });
            repaint();
        }
        void removeAllColumns() { cols.clear(); repaint(); }
        void setColumnWidth (int colId, int w) { for (auto& c : cols) if (c.id == colId) c.width = w; repaint(); }
        [[nodiscard]] int getColumnWidth (int colId) const noexcept { for (const auto& c : cols) if (c.id == colId) return c.width; return 0; }
        [[nodiscard]] int getNumColumns (bool = false) const noexcept { return static_cast<int> (cols.size()); }
        [[nodiscard]] int getColumnIdOfIndex (int idx, bool = false) const noexcept { return isPositiveAndBelow (idx, getNumColumns()) ? cols[static_cast<size_t> (idx)].id : 0; }
        [[nodiscard]] int getTotalWidth() const noexcept
        {
            int total = 0;
            for (const auto& c : cols) total += c.width;
            return total;
        }
        void setScrollOffset (int x) noexcept { scrollOffsetX = jmax (0, x); repaint(); }
        [[nodiscard]] int getScrollOffset() const noexcept { return scrollOffsetX; }
        [[nodiscard]] int getColumnIdAtX (int px) const noexcept
        {
            int x = -scrollOffsetX;
            for (const auto& c : cols)
            {
                if (px >= x && px < x + c.width) return c.id;
                x += c.width;
            }
            return 0;
        }
        void setSortColumnId (int colId, bool forwards) { sortColId = colId; sortFwd = forwards; repaint(); if (onSortChanged) onSortChanged (colId, forwards); }
        [[nodiscard]] int getSortColumnId() const noexcept { return sortColId; }
        [[nodiscard]] bool isSortedForwards() const noexcept { return sortFwd; }
        void setStretchToFitActive (bool) {}
        void setPopupMenuActive (bool) {}
        void resizeAllColumnsToFit (int totalW)
        {
            if (cols.empty()) return;
            const int w = jmax (20, totalW / static_cast<int> (cols.size()));
            for (auto& c : cols) c.width = w;
            repaint();
        }

        void mouseMove (const MouseEvent& e) override
        {
            setMouseCursor (resizeEdgeIndexAt (e.x) >= 0 ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) return;
            const int edgeIdx = resizeEdgeIndexAt (e.x);
            if (edgeIdx >= 0)
            {
                resizingColIdx = edgeIdx;
                resizeStartX = e.x;
                resizeStartW = cols[static_cast<size_t> (edgeIdx)].width;
                return;
            }
            int x = -scrollOffsetX;
            for (const auto& c : cols)
            {
                if (e.x >= x && e.x < x + c.width)
                {
                    if ((c.flags & sortable) != 0)
                        setSortColumnId (c.id, c.id == sortColId ? ! sortFwd : true);
                    return;
                }
                x += c.width;
            }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (! isPositiveAndBelow (resizingColIdx, static_cast<int> (cols.size()))) return;
            auto& c = cols[static_cast<size_t> (resizingColIdx)];
            const int maxLimit = c.maxW > 0 ? c.maxW : 2000;
            const int nextW = jlimit (jmax (16, c.minW), maxLimit, resizeStartW + (e.x - resizeStartX));
            if (nextW != c.width)
            {
                c.width = nextW;
                repaint();
                if (onColumnResized) onColumnResized();
            }
        }

        void mouseUp (const MouseEvent&) override { resizingColIdx = -1; }

        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff20242cu);
            g.fillAll (bg);
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffcdd3deu);
            const Colour ln = isColourSpecified (outlineColourId) || getLookAndFeel().isColourSpecified (outlineColourId)
                                  ? findColour (outlineColourId) : Colour (0xff323742u);
            g.setFont (Font (12.0f));
            int x = -scrollOffsetX;
            for (const auto& c : cols)
            {
                g.setColour (tc);
                const String title = (c.id == sortColId) ? (c.name + (sortFwd ? " ^" : " v")) : c.name;
                g.drawText (title, x + 6, 0, jmax (0, c.width - 10), getHeight(), Justification::centredLeft, true);
                x += c.width;
                g.setColour (ln);
                g.drawVerticalLine (x - 1, 2.0f, static_cast<float> (jmax (2, getHeight() - 2)));
            }
            g.setColour (ln);
            g.drawHorizontalLine (getHeight() - 1, 0.0f, static_cast<float> (getWidth()));
        }

        std::function<void (int, bool)> onSortChanged;
        std::function<void()> onColumnResized;
    private:
        [[nodiscard]] int resizeEdgeIndexAt (int px) const noexcept
        {
            int x = -scrollOffsetX;
            for (size_t i = 0; i < cols.size(); ++i)
            {
                x += cols[i].width;
                if ((cols[i].flags & resizable) != 0 && std::abs (px - x) <= 4)
                    return static_cast<int> (i);
            }
            return -1;
        }
        std::vector<Column> cols;
        int sortColId = 0, scrollOffsetX = 0;
        bool sortFwd = true;
        int resizingColIdx = -1, resizeStartX = 0, resizeStartW = 0;
    };

    class TableListBoxModel
    {
    public:
        virtual ~TableListBoxModel() = default;
        virtual int getNumRows() = 0;
        virtual void paintRowBackground (Graphics&, int, int, int, bool) = 0;
        virtual void paintCell (Graphics&, int, int, int, int, bool) = 0;
        virtual Component* refreshComponentForCell (int, int, bool, Component* existing) { return existing; }
        virtual void cellClicked (int, int, const MouseEvent&) {}
        virtual void cellDoubleClicked (int, int, const MouseEvent&) {}
        virtual void sortOrderChanged (int, bool) {}
        virtual void selectedRowsChanged (int) {}
        virtual void deleteKeyPressed (int) { ListBoxModel::defaultKeyNotOverridden() = true; }
        virtual void returnKeyPressed (int) { ListBoxModel::defaultKeyNotOverridden() = true; }
        virtual var getDragSourceDescription (const SparseSet<int>&) { return {}; }
    };

    class TableListBox : public ListBox, private ListBoxModel
    {
    public:
        explicit TableListBox (const String& name = {}, TableListBoxModel* m = nullptr)
            : ListBox (name, this), tableModel (m)
        {
            addAndMakeVisible (header);
            hScroll.addListener (this);
            addChildComponent (hScroll);
            header.onSortChanged = [this] (int col, bool fwd) { if (tableModel) tableModel->sortOrderChanged (col, fwd); };
            header.onColumnResized = [this] { updateHorizontalScrollBar(); repaint(); };
        }
        ~TableListBox() override { hScroll.removeListener (this); }
        void setModel (TableListBoxModel* m) { tableModel = m; updateContent(); }
        [[nodiscard]] TableListBoxModel* getModel() const noexcept { return tableModel; }
        [[nodiscard]] TableHeaderComponent& getHeader() noexcept { return header; }
        void setHeaderHeight (int h) noexcept { headerHeight = jmax (0, h); resized(); }
        [[nodiscard]] int getHeaderHeight() const noexcept { return headerHeight; }
        void autoSizeAllColumns() { header.resizeAllColumnsToFit (getVisibleRowWidth()); updateHorizontalScrollBar(); }
        void resized() override
        {
            header.setVisible (headerHeight > 0);
            if (headerHeight > 0)
                header.setBounds (0, 0, getWidth(), headerHeight);
            updateHorizontalScrollBar();
            ListBox::resized();
            updateHorizontalScrollBar();
        }
        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            const int maxX = jmax (0, header.getTotalWidth() - getVisibleRowWidth());
            float rawX = w.deltaX;
            float rawY = w.deltaY;
            if (e.mods.isShiftDown() && maxX > 0 && std::abs (rawX) <= 1.0e-6f && std::abs (rawY) > 1.0e-6f)
            {
                rawX = rawY;
                rawY = 0.0f;
            }
            bool handledX = false;
            if (maxX > 0 && std::abs (rawX) > 1.0e-6f)
            {
                handledX = true;
                wheelAccumX -= rawX * 96.0f;
                const int dx = static_cast<int> (wheelAccumX);
                if (dx != 0)
                {
                    wheelAccumX -= static_cast<float> (dx);
                    const int prev = scrollX;
                    setScrollX (scrollX + dx);
                    if (scrollX == prev) wheelAccumX = 0.0f;
                }
            }
            if (std::abs (rawY) > 1.0e-6f)
            {
                MouseWheelDetails vy = w;
                vy.deltaY = rawY;
                ListBox::mouseWheelMove (e, vy);
            }
            else if (! handledX)
            {
                Component::mouseWheelMove (e, w);
            }
        }
        [[nodiscard]] Rectangle<int> getCellPosition (int colId, int rowNumber, bool relativeToComponentTopLeft) const noexcept
        {
            int x = relativeToComponentTopLeft ? -scrollX : 0;
            const int y = headerHeight + rowNumber * rowHeight - (relativeToComponentTopLeft ? scrollY : 0);
            for (int ci = 0; ci < header.getNumColumns(); ++ci)
            {
                const int id = header.getColumnIdOfIndex (ci);
                const int w = header.getColumnWidth (id);
                if (id == colId) return { x, y, w, rowHeight };
                x += w;
            }
            return { 0, y, 0, rowHeight };
        }
    private:
        [[nodiscard]] int getContentTopOffset() const noexcept override { return headerHeight; }
        [[nodiscard]] int getContentBottomOffset() const noexcept override { return hScroll.isVisible() ? scrollBarW : 0; }
        void setScrollX (int x)
        {
            const int visW = jmax (1, getVisibleRowWidth());
            const int maxX = jmax (0, header.getTotalWidth() - visW);
            const int clamped = jlimit (0, maxX, x);
            if (clamped == scrollX) return;
            scrollX = clamped;
            header.setScrollOffset (scrollX);
            hScroll.setCurrentRange (static_cast<double> (scrollX), static_cast<double> (visW), dontSendNotification);
            repaint();
        }
        void updateHorizontalScrollBar()
        {
            const int visW = jmax (1, getVisibleRowWidth());
            const int totalW = header.getTotalWidth();
            const bool showH = totalW > visW + 2;
            hScroll.setVisible (showH);
            scrollX = showH ? jlimit (0, jmax (0, totalW - visW), scrollX) : 0;
            header.setScrollOffset (scrollX);
            if (showH)
            {
                hScroll.setBounds (0, getHeight() - scrollBarW, visW, scrollBarW);
                hScroll.setRangeLimits (0.0, static_cast<double> (totalW), dontSendNotification);
                hScroll.setCurrentRange (static_cast<double> (scrollX), static_cast<double> (visW), dontSendNotification);
            }
        }
        void scrollBarMoved (ScrollBar* bar, double newStart) override
        {
            if (bar == &hScroll) setScrollX (roundToInt (newStart));
            else ListBox::scrollBarMoved (bar, newStart);
        }
        void handleRowClicked (int row, const MouseEvent& e) override
        {
            if (! tableModel) return;
            const int colId = header.getColumnIdAtX (e.x);
            if (colId != 0) tableModel->cellClicked (row, colId, e);
        }
        void handleRowDoubleClicked (int row, const MouseEvent& e) override
        {
            if (! tableModel) return;
            const int colId = header.getColumnIdAtX (e.x);
            if (colId != 0) tableModel->cellDoubleClicked (row, colId, e);
        }
        int getNumRows() override { return tableModel ? tableModel->getNumRows() : 0; }
        void paintListBoxItem (int row, Graphics& g, int w, int h, bool sel) override
        {
            if (! tableModel) return;
            tableModel->paintRowBackground (g, row, w, h, sel);
            int x = -scrollX;
            for (int ci = 0; ci < header.getNumColumns(); ++ci)
            {
                const int colId = header.getColumnIdOfIndex (ci);
                const int cw = header.getColumnWidth (colId);
                Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion ({ x, 0, cw, h });
                g.setOrigin (x, 0);
                tableModel->paintCell (g, row, colId, cw, h, sel);
                x += cw;
            }
        }
        void selectedRowsChanged (int last) override { if (tableModel) tableModel->selectedRowsChanged (last); }
        void deleteKeyPressed (int last) override { if (tableModel) tableModel->deleteKeyPressed (last); }
        void returnKeyPressed (int last) override { if (tableModel) tableModel->returnKeyPressed (last); }
        var getDragSourceDescription (const SparseSet<int>& rows) override { return tableModel ? tableModel->getDragSourceDescription (rows) : var(); }

        TableListBoxModel* tableModel = nullptr;
        TableHeaderComponent header;
        ScrollBar hScroll { false };
        int headerHeight = 24, scrollX = 0;
        float wheelAccumX = 0.0f;
    };

    class DragAndDropTarget
    {
    public:
        struct SourceDetails
        {
            var description;
            Component::SafePointer<Component> sourceComponent;
            Point<int> localPosition;
        };
        virtual ~DragAndDropTarget() = default;
        virtual bool isInterestedInDragSource (const SourceDetails&) = 0;
        virtual void itemDragEnter (const SourceDetails&) {}
        virtual void itemDragMove (const SourceDetails&) {}
        virtual void itemDragExit (const SourceDetails&) {}
        virtual void itemDropped (const SourceDetails&) = 0;
    };

    class DragAndDropContainer
    {
    public:
        virtual ~DragAndDropContainer() { if (activeContainer() == this) activeContainer() = nullptr; }
        void startDragging (const var& desc, Component* sourceComp, const ScaledImage& = {}, bool = false, const Point<int>* = nullptr, const MouseInputSource* = nullptr)
        {
            dragActive = true;
            activeDetails = { desc, sourceComp, {} };
            hoveredTarget = nullptr;
            activeContainer() = this;
            dragOperationStarted (activeDetails);
        }
        [[nodiscard]] bool isDragAndDropActive() const noexcept { return dragActive; }
        virtual void dragOperationStarted (const DragAndDropTarget::SourceDetails&) {}
        virtual void dragOperationEnded (const DragAndDropTarget::SourceDetails&) {}
        virtual bool shouldDropFilesWhenDraggedExternally (const DragAndDropTarget::SourceDetails&, StringArray&, bool&) { return false; }
        static bool performExternalDragDropOfFiles (const StringArray& files, bool canMoveFiles, Component* sourceComp = nullptr, std::function<void()> callback = {});
        static DragAndDropContainer* findParentDragContainerFor (Component* c)
        {
            for (Component* p = c; p != nullptr; p = p->getParentComponent())
                if (auto* d = dynamic_cast<DragAndDropContainer*> (p)) return d;
            return nullptr;
        }
        static DragAndDropContainer*& activeContainer() noexcept { static DragAndDropContainer* c = nullptr; return c; }
        void updateDragOver (Component* root, Point<float> rootPos)
        {
            if (! dragActive || ! root) return;
            Component* targetComp = nullptr;
            DragAndDropTarget* target = nullptr;
            Point<int> targetLocalPos;

            auto probeWindow = [&] (Component* win, Point<float> winPos) -> bool
            {
                if (! win || ! win->isVisible()) return false;
                Component* hit = win->getComponentAt (roundToInt (winPos.x), roundToInt (winPos.y));
                for (Component* c = hit; c != nullptr; c = c->getParentComponent())
                {
                    if (auto* t = dynamic_cast<DragAndDropTarget*> (c))
                    {
                        auto d = activeDetails;
                        const auto lp = c->getLocalPoint (win, winPos).roundToInt();
                        d.localPosition = lp;
                        if (t->isInterestedInDragSource (d))
                        {
                            targetComp = c;
                            target = t;
                            targetLocalPos = lp;
                            return true;
                        }
                    }
                }
                return false;
            };

            const Point<float> screenPt = root->localPointToGlobal ({ 0, 0 }).toFloat() + rootPos;
            auto& desk = Desktop::getInstance();
            bool probedRoot = false;
            bool insideAnyWindow = false;
            // Check topmost visible desktop windows first (supports floating panel <-> main window drops).
            for (int i = desk.getNumComponents() - 1; i >= 0; --i)
            {
                auto* win = desk.getComponent (i);
                if (! win || ! win->isVisible() || win->getBounds().isEmpty()) continue;
                const auto localInWin = screenPt - win->localPointToGlobal ({ 0, 0 }).toFloat();
                if (! win->getLocalBounds().toFloat().contains (localInWin)) continue;
                insideAnyWindow = true;
                if (win == root) probedRoot = true;
                if (probeWindow (win, localInWin))
                    break;
            }
            if (! insideAnyWindow && ! target)
            {
                StringArray extFiles;
                bool canMove = false;
                if (shouldDropFilesWhenDraggedExternally (activeDetails, extFiles, canMove) && ! extFiles.isEmpty())
                {
                    auto details = activeDetails;
                    if (hoveredTarget) hoveredTarget->itemDragExit (details);
                    dragActive = false;
                    hoveredTarget = nullptr;
                    hoveredTargetComp = nullptr;
                    if (activeContainer() == this) activeContainer() = nullptr;
                    if (auto* top = root->getTopLevelComponent(); top && top->getPeer())
                        top->getPeer()->setMouseCursor (MouseCursor::NormalCursor);
                    performExternalDragDropOfFiles (extFiles, canMove, details.sourceComponent.getComponent(),
                                                    [this, details] { dragOperationEnded (details); });
                    return;
                }
            }
            if (! target && ! probedRoot)
                probeWindow (root, rootPos);

            if (hoveredTarget != target)
            {
                if (hoveredTarget) hoveredTarget->itemDragExit (activeDetails);
                hoveredTarget = target;
                hoveredTargetComp = targetComp;
                if (hoveredTarget && targetComp)
                {
                    auto d = activeDetails;
                    d.localPosition = targetLocalPos;
                    hoveredTarget->itemDragEnter (d);
                }
            }
            if (hoveredTarget && hoveredTargetComp.getComponent())
            {
                auto d = activeDetails;
                d.localPosition = targetLocalPos;
                hoveredTarget->itemDragMove (d);
            }
            if (auto* top = root->getTopLevelComponent(); top && top->getPeer())
                top->getPeer()->setMouseCursor (hoveredTarget ? MouseCursor::CopyingCursor : MouseCursor::DraggingHandCursor);
        }
        void finishDrag (Component* root, Point<float> rootPos)
        {
            if (! dragActive) return;
            updateDragOver (root, rootPos);
            auto details = activeDetails;
            auto* tgt = hoveredTarget;
            auto* tgtComp = hoveredTargetComp.getComponent();
            dragActive = false;
            hoveredTarget = nullptr;
            hoveredTargetComp = nullptr;
            if (activeContainer() == this) activeContainer() = nullptr;
            if (root)
                if (auto* top = root->getTopLevelComponent(); top && top->getPeer())
                    top->getPeer()->setMouseCursor (MouseCursor::NormalCursor);
            if (tgt && tgtComp)
            {
                const Point<float> screenPt = root ? (root->localPointToGlobal ({ 0, 0 }).toFloat() + rootPos) : rootPos;
                details.localPosition = (screenPt - tgtComp->localPointToGlobal ({ 0, 0 }).toFloat()).roundToInt();
                tgt->itemDropped (details);
            }
            else if (root)
            {
                StringArray extFiles;
                bool canMove = false;
                if (shouldDropFilesWhenDraggedExternally (details, extFiles, canMove) && ! extFiles.isEmpty())
                    performExternalDragDropOfFiles (extFiles, canMove, details.sourceComponent.getComponent());
            }
            dragOperationEnded (details);
        }
    private:
        bool dragActive = false;
        DragAndDropTarget::SourceDetails activeDetails;
        DragAndDropTarget* hoveredTarget = nullptr;
        Component::SafePointer<Component> hoveredTargetComp;
    };

    inline void ListBox::mouseDrag (const MouseEvent& e)
    {
        if (! isEnabled() || ! model || dragStarted || pressedRow < 0 || e.mods.isPopupMenu())
            return;
        if (e.getDistanceFromDragStart() < 4)
            return;
        SparseSet<int> dragRows = isRowSelected (pressedRow) ? selected : SparseSet<int>();
        if (dragRows.isEmpty())
            dragRows.addRange ({ pressedRow, pressedRow + 1 });
        const var desc = model->getDragSourceDescription (dragRows);
        if (desc.isVoid())
            return;
        if (auto* container = DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragStarted = true;
            container->startDragging (desc, this, {}, true, nullptr, &e.source);
        }
    }

    class FileDragAndDropTarget
    {
    public:
        virtual ~FileDragAndDropTarget() = default;
        virtual bool isInterestedInFileDrag (const StringArray&) = 0;
        virtual void fileDragEnter (const StringArray&, int, int) {}
        virtual void fileDragMove (const StringArray&, int, int) {}
        virtual void fileDragExit (const StringArray&) {}
        virtual void filesDropped (const StringArray&, int, int) = 0;
    };

    class TreeView;

    class TreeViewItem
    {
    public:
        virtual ~TreeViewItem() = default;
        virtual bool mightContainSubItems() = 0;
        virtual String getUniqueName() const { return {}; }
        virtual void itemOpennessChanged (bool) {}
        virtual void paintItem (Graphics&, int, int) {}
        virtual int getItemHeight() const { return 22; }
        virtual int getItemWidth() const { return -1; }
        virtual void itemClicked (const MouseEvent&) {}
        virtual void itemDoubleClicked (const MouseEvent&) {}
        virtual void itemSelectionChanged (bool) {}
        virtual var getDragSourceDescription() { return {}; }
        virtual String getTooltip() { return {}; }

        void addSubItem (TreeViewItem* item, int idx = -1)
        {
            if (! item) return;
            item->parentItem = this;
            item->setOwnerView (ownerView);
            if (idx < 0) subItems.add (item);
            else subItems.insert (idx, item);
            treeHasChanged();
        }
        void clearSubItems() { subItems.clear(); treeHasChanged(); }
        [[nodiscard]] int getNumSubItems() const noexcept { return subItems.size(); }
        [[nodiscard]] TreeViewItem* getSubItem (int i) const noexcept { return subItems[i]; }
        [[nodiscard]] TreeViewItem* getParentItem() const noexcept { return parentItem; }
        [[nodiscard]] TreeView* getOwnerView() const noexcept { return ownerView; }
        void setOpen (bool shouldBeOpen)
        {
            if (open != shouldBeOpen)
            {
                open = shouldBeOpen;
                itemOpennessChanged (open);
                treeHasChanged();
            }
        }
        [[nodiscard]] bool isOpen() const noexcept { return open; }
        void setSelected (bool sel, bool deselectOthers, NotificationType n = sendNotification);
        [[nodiscard]] bool isSelected() const noexcept { return selected; }
        virtual bool isInterestedInDragSource (const DragAndDropTarget::SourceDetails&) { return false; }
        virtual void itemDropped (const DragAndDropTarget::SourceDetails&, int) {}
        virtual bool isInterestedInFileDrag (const StringArray&) { return false; }
        virtual void filesDropped (const StringArray&, int) {}
        void repaintItem();
        void treeHasChanged();
        [[nodiscard]] std::unique_ptr<XmlElement> getOpennessState (bool = true) const
        {
            auto xml = std::make_unique<XmlElement> ("CLOSED");
            xml->setTagName (open ? "OPEN" : "CLOSED");
            xml->setAttribute ("id", getUniqueName());
            for (auto* c : subItems) xml->addChildElement (c->getOpennessState().release());
            return xml;
        }
        void restoreOpennessState (const XmlElement& xml)
        {
            setOpen (xml.hasTagName ("OPEN"));
            for (auto* childXml : xml.getChildIterator())
            {
                const String id = childXml->getStringAttribute ("id");
                for (auto* c : subItems)
                    if (c->getUniqueName() == id) { c->restoreOpennessState (*childXml); break; }
            }
        }
        void setOwnerView (TreeView* tv) { ownerView = tv; for (auto* c : subItems) c->setOwnerView (tv); }

    private:
        friend class TreeView;
        void setSelectedQuiet (bool sel, NotificationType n)
        {
            if (selected == sel) return;
            selected = sel;
            if (n != dontSendNotification) itemSelectionChanged (sel);
        }
        OwnedArray<TreeViewItem> subItems;
        TreeViewItem* parentItem = nullptr;
        TreeView* ownerView = nullptr;
        bool open = false, selected = false;
    };

    class TreeView : public Component, public DragAndDropTarget, public FileDragAndDropTarget, public SettableTooltipClient, private ScrollBar::Listener
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000500, linesColourId, dragAndDropIndicatorColourId, selectedItemBackgroundColourId, oddItemsColourId, evenItemsColourId };
        explicit TreeView (const String& name = {}) : Component (name)
        {
            setWantsKeyboardFocus (true);
            vScroll.addListener (this);
            addChildComponent (vScroll);
        }
        ~TreeView() override { vScroll.removeListener (this); }

        String getTooltip() override
        {
            if (hoveredRowItem)
            {
                const auto t = hoveredRowItem->getTooltip();
                if (t.isNotEmpty()) return t;
            }
            return SettableTooltipClient::getTooltip();
        }
        void mouseMove (const MouseEvent& e) override
        {
            hoveredRowItem = itemAtY (e.y);
        }
        void mouseExit (const MouseEvent&) override
        {
            hoveredRowItem = nullptr;
        }
        bool isInterestedInDragSource (const SourceDetails& d) override
        {
            if (auto* it = itemAtY (d.localPosition.y))
                if (it->isInterestedInDragSource (d)) return true;
            return root && root->isInterestedInDragSource (d);
        }
        void itemDragMove (const SourceDetails& d) override
        {
            dropHoverItem = itemAtY (d.localPosition.y);
            repaint();
        }
        void itemDragExit (const SourceDetails&) override
        {
            if (dropHoverItem != nullptr) { dropHoverItem = nullptr; repaint(); }
        }
        void itemDropped (const SourceDetails& d) override
        {
            dropHoverItem = nullptr;
            if (auto* it = itemAtY (d.localPosition.y))
            {
                if (it->isInterestedInDragSource (d)) { it->itemDropped (d, 0); repaint(); return; }
                for (auto* p = it->getParentItem(); p != nullptr; p = p->getParentItem())
                    if (p->isInterestedInDragSource (d)) { p->itemDropped (d, 0); repaint(); return; }
            }
            if (root && root->isInterestedInDragSource (d))
                root->itemDropped (d, 0);
            repaint();
        }
        bool isInterestedInFileDrag (const StringArray& files) override
        {
            std::vector<Row> rows;
            collectVisible (rows);
            for (const auto& r : rows)
                if (r.item && r.item->isInterestedInFileDrag (files)) return true;
            return root && root->isInterestedInFileDrag (files);
        }
        void fileDragMove (const StringArray&, int, int y) override
        {
            dropHoverItem = itemAtY (y);
            repaint();
        }
        void fileDragExit (const StringArray&) override
        {
            if (dropHoverItem != nullptr) { dropHoverItem = nullptr; repaint(); }
        }
        void filesDropped (const StringArray& files, int, int y) override
        {
            dropHoverItem = nullptr;
            if (auto* it = itemAtY (y))
            {
                if (it->isInterestedInFileDrag (files)) { it->filesDropped (files, 0); repaint(); return; }
                for (auto* p = it->getParentItem(); p != nullptr; p = p->getParentItem())
                    if (p->isInterestedInFileDrag (files)) { p->filesDropped (files, 0); repaint(); return; }
            }
            if (root && root->isInterestedInFileDrag (files))
                root->filesDropped (files, 0);
            repaint();
        }
        bool keyPressed (const KeyPress& k) override
        {
            std::vector<Row> rows;
            collectVisible (rows);
            if (rows.empty()) return Component::keyPressed (k);
            int curIdx = -1;
            for (int i = 0; i < static_cast<int> (rows.size()); ++i)
                if (rows[static_cast<size_t> (i)].item->isSelected()) { curIdx = i; break; }
            if (k.isKeyCode (KeyPress::downKey))
            {
                const int next = jmin (static_cast<int> (rows.size()) - 1, curIdx + 1);
                rows[static_cast<size_t> (next)].item->setSelected (true, true, sendNotification);
                scrollToKeepItemVisible (rows[static_cast<size_t> (next)].item);
                return true;
            }
            if (k.isKeyCode (KeyPress::upKey))
            {
                const int next = jmax (0, curIdx <= 0 ? 0 : curIdx - 1);
                rows[static_cast<size_t> (next)].item->setSelected (true, true, sendNotification);
                scrollToKeepItemVisible (rows[static_cast<size_t> (next)].item);
                return true;
            }
            if (curIdx >= 0 && k.isKeyCode (KeyPress::rightKey))
            {
                auto* it = rows[static_cast<size_t> (curIdx)].item;
                if (it->mightContainSubItems() && ! it->isOpen()) { it->setOpen (true); return true; }
            }
            if (curIdx >= 0 && k.isKeyCode (KeyPress::leftKey))
            {
                auto* it = rows[static_cast<size_t> (curIdx)].item;
                if (it->isOpen()) { it->setOpen (false); return true; }
                if (auto* p = it->getParentItem(); p != nullptr && (rootVisible || p != root))
                {
                    p->setSelected (true, true, sendNotification);
                    scrollToKeepItemVisible (p);
                    return true;
                }
            }
            return Component::keyPressed (k);
        }

        void setRootItem (TreeViewItem* r)
        {
            root = r;
            if (root)
            {
                root->setOwnerView (this);
                if (! rootVisible) root->setOpen (true);
            }
            updateScrollBar();
            repaint();
        }
        [[nodiscard]] TreeViewItem* getRootItem() const noexcept { return root; }
        void setRootItemVisible (bool v) noexcept
        {
            rootVisible = v;
            if (root && ! rootVisible) root->setOpen (true);
            updateScrollBar();
            repaint();
        }
        void setDefaultOpenness (bool o) noexcept { defaultOpen = o; }
        void setIndentSize (int s) noexcept { indent = jmax (8, s); repaint(); }
        void setMultiSelectEnabled (bool b) noexcept { multiSelect = b; }
        void clearSelectedItems (NotificationType n = sendNotification)
        {
            std::vector<TreeViewItem*> sel;
            collectSelected (root, sel);
            for (auto* it : sel) it->setSelectedQuiet (false, n);
            repaint();
        }
        [[nodiscard]] int getNumSelectedItems() const noexcept
        {
            std::vector<TreeViewItem*> sel;
            collectSelected (root, sel);
            return static_cast<int> (sel.size());
        }
        [[nodiscard]] TreeViewItem* getSelectedItem (int idx) const noexcept
        {
            std::vector<TreeViewItem*> sel;
            collectSelected (root, sel);
            return isPositiveAndBelow (idx, static_cast<int> (sel.size())) ? sel[static_cast<size_t> (idx)] : nullptr;
        }
        [[nodiscard]] Viewport* getViewport() noexcept { return &vp; }
        void scrollToKeepItemVisible (TreeViewItem* target)
        {
            if (! target) return;
            std::vector<Row> rows;
            collectVisible (rows);
            for (const auto& r : rows)
                if (r.item == target)
                {
                    if (r.y < scrollY) setScrollY (r.y);
                    else if (r.y + r.h > scrollY + getHeight()) setScrollY (r.y + r.h - getHeight());
                    break;
                }
        }
        [[nodiscard]] std::unique_ptr<XmlElement> getOpennessState (bool alsoIncludeScrollPosition = true) const
        {
            return root ? root->getOpennessState (alsoIncludeScrollPosition) : std::make_unique<XmlElement> ("CLOSED");
        }
        void restoreOpennessState (const XmlElement& xml, bool = true)
        {
            if (root) root->restoreOpennessState (xml);
            updateScrollBar();
            repaint();
        }
        void refreshTree() { updateScrollBar(); repaint(); }

        void resized() override { updateScrollBar(); }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled() || ! root) return;
            grabKeyboardFocus();
            pressedItem = nullptr;
            dragStarted = false;
            std::vector<Row> rows;
            collectVisible (rows);
            const int contentY = e.y + scrollY;
            for (const auto& r : rows)
            {
                if (contentY >= r.y && contentY < r.y + r.h)
                {
                    const int arrowX = r.depth * indent;
                    if (r.item->mightContainSubItems() && ! e.mods.isPopupMenu() && e.x >= arrowX && e.x < arrowX + 16)
                    {
                        r.item->setOpen (! r.item->isOpen());
                        return;
                    }
                    pressedItem = r.item;
                    if (! e.mods.isPopupMenu() || ! r.item->isSelected())
                        r.item->setSelected (true, ! (multiSelect && (e.mods.isCommandDown() || e.mods.isShiftDown())), sendNotification);
                    r.item->itemClicked (e);
                    repaint();
                    return;
                }
            }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (! isEnabled() || ! pressedItem || dragStarted || e.mods.isPopupMenu())
                return;
            if (e.getDistanceFromDragStart() < 4)
                return;
            const var desc = pressedItem->getDragSourceDescription();
            if (desc.isVoid())
                return;
            if (auto* container = DragAndDropContainer::findParentDragContainerFor (this))
            {
                dragStarted = true;
                container->startDragging (desc, this, {}, true, nullptr, &e.source);
            }
        }

        void mouseUp (const MouseEvent&) override
        {
            pressedItem = nullptr;
            dragStarted = false;
        }

        void mouseDoubleClick (const MouseEvent& e) override
        {
            if (! isEnabled() || ! root) return;
            std::vector<Row> rows;
            collectVisible (rows);
            const int contentY = e.y + scrollY;
            for (const auto& r : rows)
            {
                if (contentY >= r.y && contentY < r.y + r.h)
                {
                    if (r.item->mightContainSubItems())
                        r.item->setOpen (! r.item->isOpen());
                    r.item->itemDoubleClicked (e);
                    repaint();
                    return;
                }
            }
        }

        void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) override
        {
            std::vector<Row> rows;
            collectVisible (rows);
            const int totalH = rows.empty() ? 0 : (rows.back().y + rows.back().h);
            if (totalH <= jmax (1, getHeight()) || std::abs (w.deltaY) <= 1.0e-6f)
            {
                Component::mouseWheelMove (e, w);
                return;
            }
            wheelAccumY -= w.deltaY * 110.0f;
            const int dy = static_cast<int> (wheelAccumY);
            if (dy != 0)
            {
                wheelAccumY -= static_cast<float> (dy);
                const int prev = scrollY;
                setScrollY (scrollY + dy);
                if (scrollY == prev) wheelAccumY = 0.0f;
            }
        }

        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff181b20u);
            g.fillAll (bg);
            if (! root) return;
            std::vector<Row> rows;
            collectVisible (rows);
            const int viewW = jmax (1, getWidth() - (vScroll.isVisible() ? scrollBarW : 0));
            for (const auto& r : rows)
            {
                const int drawY = r.y - scrollY;
                if (drawY + r.h <= 0) continue;
                if (drawY >= getHeight()) break;
                const int arrowX = r.depth * indent;
                const int itemX = arrowX + 16;
                if (r.item->mightContainSubItems())
                {
                    Path tri;
                    const float cx = static_cast<float> (arrowX + 8);
                    const float cy = static_cast<float> (drawY + r.h / 2);
                    if (r.item->isOpen())
                    {
                        tri.startNewSubPath (cx - 4.0f, cy - 2.0f);
                        tri.lineTo (cx + 4.0f, cy - 2.0f);
                        tri.lineTo (cx, cy + 3.0f);
                    }
                    else
                    {
                        tri.startNewSubPath (cx - 2.0f, cy - 4.0f);
                        tri.lineTo (cx + 3.0f, cy);
                        tri.lineTo (cx - 2.0f, cy + 4.0f);
                    }
                    tri.closeSubPath();
                    g.setColour (Colour (0xff9aa3b2u));
                    g.fillPath (tri);
                }
                if (r.item == dropHoverItem)
                {
                    g.setColour (Colour (0x33ff5c1fu));
                    g.fillRect (0, drawY, viewW, r.h);
                }
                Graphics::ScopedSaveState ss (g);
                g.reduceClipRegion ({ itemX, drawY, jmax (0, viewW - itemX), r.h });
                g.setOrigin (itemX, drawY);
                r.item->paintItem (g, jmax (0, viewW - itemX), r.h);
            }
        }

    private:
        struct Row { TreeViewItem* item = nullptr; int depth = 0, y = 0, h = 22; };
        [[nodiscard]] TreeViewItem* itemAtY (int y) const
        {
            std::vector<Row> rows;
            collectVisible (rows);
            const int contentY = y + scrollY;
            for (const auto& r : rows)
                if (contentY >= r.y && contentY < r.y + r.h)
                    return r.item;
            return nullptr;
        }
        void collectVisibleRec (TreeViewItem* item, int depth, int& y, std::vector<Row>& out) const
        {
            if (! item) return;
            const int h = jmax (12, item->getItemHeight());
            out.push_back ({ item, depth, y, h });
            y += h;
            if (item->isOpen())
                for (int i = 0; i < item->getNumSubItems(); ++i)
                    collectVisibleRec (item->getSubItem (i), depth + 1, y, out);
        }
        void collectVisible (std::vector<Row>& out) const
        {
            if (! root) return;
            int y = 0;
            if (rootVisible)
                collectVisibleRec (root, 0, y, out);
            else
                for (int i = 0; i < root->getNumSubItems(); ++i)
                    collectVisibleRec (root->getSubItem (i), 0, y, out);
        }
        void setScrollY (int y)
        {
            std::vector<Row> rows;
            collectVisible (rows);
            const int totalH = rows.empty() ? 0 : (rows.back().y + rows.back().h);
            const int clamped = jlimit (0, jmax (0, totalH - jmax (1, getHeight())), y);
            if (clamped == scrollY) return;
            scrollY = clamped;
            vScroll.setCurrentRange (static_cast<double> (scrollY), static_cast<double> (jmax (1, getHeight())), dontSendNotification);
            repaint();
        }
        void updateScrollBar()
        {
            std::vector<Row> rows;
            collectVisible (rows);
            const int totalH = rows.empty() ? 0 : (rows.back().y + rows.back().h);
            const int visH = jmax (1, getHeight());
            scrollY = jlimit (0, jmax (0, totalH - visH), scrollY);
            const bool show = totalH > visH;
            vScroll.setVisible (show);
            if (show)
            {
                vScroll.setBounds (getWidth() - scrollBarW, 0, scrollBarW, visH);
                vScroll.setRangeLimits (0.0, static_cast<double> (totalH), dontSendNotification);
                vScroll.setCurrentRange (static_cast<double> (scrollY), static_cast<double> (visH), dontSendNotification);
            }
        }
        void scrollBarMoved (ScrollBar*, double newStart) override { setScrollY (roundToInt (newStart)); }
        static void collectSelected (TreeViewItem* item, std::vector<TreeViewItem*>& out) noexcept
        {
            if (! item) return;
            if (item->isSelected()) out.push_back (item);
            for (int i = 0; i < item->getNumSubItems(); ++i)
                collectSelected (item->getSubItem (i), out);
        }
        TreeViewItem* root = nullptr;
        TreeViewItem* pressedItem = nullptr;
        TreeViewItem* hoveredRowItem = nullptr;
        TreeViewItem* dropHoverItem = nullptr;
        bool rootVisible = true, defaultOpen = true, multiSelect = false, dragStarted = false;
        int indent = 16, scrollY = 0, scrollBarW = 10;
        float wheelAccumY = 0.0f;
        ScrollBar vScroll { true };
        Viewport vp;
    };

    inline void TreeViewItem::setSelected (bool sel, bool deselectOthers, NotificationType n)
    {
        if (deselectOthers && sel && ownerView)
            ownerView->clearSelectedItems (dontSendNotification);
        setSelectedQuiet (sel, n);
        repaintItem();
    }
    inline void TreeViewItem::repaintItem() { if (ownerView) ownerView->repaint(); }
    inline void TreeViewItem::treeHasChanged() { if (ownerView) ownerView->refreshTree(); }

    class TabbedButtonBar : public Component
    {
    public:
        enum ColourIds { tabOutlineColourId = 0x1005812, tabTextColourId, frontOutlineColourId, frontTextColourId };
        enum Orientation { TabsAtTop = 0, TabsAtBottom, TabsAtLeft, TabsAtRight };
        explicit TabbedButtonBar (Orientation o = TabsAtTop) : orient (o) {}
        [[nodiscard]] Orientation getOrientation() const noexcept { return orient; }
    private:
        Orientation orient = TabsAtTop;
    };

    class TabbedComponent : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1005800, outlineColourId };
        explicit TabbedComponent (TabbedButtonBar::Orientation o = TabbedButtonBar::TabsAtTop) : bar (o) {}
        void addTab (const String& name, Colour bg, Component* content, bool deleteWhenRemoved, int = -1)
        {
            tabs.push_back ({ name, bg, content, deleteWhenRemoved });
            if (content) addChildComponent (content);
            if (currentIdx < 0) setCurrentTabIndex (0);
            repaint();
        }
        void setCurrentTabIndex (int idx, bool = true)
        {
            if (! isPositiveAndBelow (idx, static_cast<int> (tabs.size()))) return;
            currentIdx = idx;
            for (size_t i = 0; i < tabs.size(); ++i)
                if (tabs[i].content) tabs[i].content->setVisible (static_cast<int> (i) == currentIdx);
            resized();
            repaint();
            currentTabChanged (currentIdx, tabs[static_cast<size_t> (currentIdx)].name);
        }
        [[nodiscard]] int getCurrentTabIndex() const noexcept { return currentIdx; }
        [[nodiscard]] int getNumTabs() const noexcept { return static_cast<int> (tabs.size()); }
        [[nodiscard]] Component* getCurrentContentComponent() const noexcept { return isPositiveAndBelow (currentIdx, getNumTabs()) ? tabs[static_cast<size_t> (currentIdx)].content : nullptr; }
        void setTabBarDepth (int d) noexcept { barDepth = jmax (16, d); resized(); repaint(); }
        void setOutline (int) {}
        void setIndent (int) {}
        [[nodiscard]] TabbedButtonBar& getTabbedButtonBar() noexcept { return bar; }
        virtual void currentTabChanged (int, const String&) {}
        void resized() override
        {
            auto r = getLocalBounds();
            switch (bar.getOrientation())
            {
                case TabbedButtonBar::TabsAtBottom: r.removeFromBottom (barDepth); break;
                case TabbedButtonBar::TabsAtLeft:   r.removeFromLeft (barDepth); break;
                case TabbedButtonBar::TabsAtRight:  r.removeFromRight (barDepth); break;
                default:                            r.removeFromTop (barDepth); break;
            }
            for (auto& t : tabs) if (t.content) t.content->setBounds (r);
        }
        void mouseDown (const MouseEvent& e) override
        {
            if (tabs.empty()) return;
            const auto o = bar.getOrientation();
            const bool vert = (o == TabbedButtonBar::TabsAtLeft || o == TabbedButtonBar::TabsAtRight);
            if (o == TabbedButtonBar::TabsAtTop && e.y >= barDepth) return;
            if (o == TabbedButtonBar::TabsAtBottom && e.y < getHeight() - barDepth) return;
            if (o == TabbedButtonBar::TabsAtLeft && e.x >= barDepth) return;
            if (o == TabbedButtonBar::TabsAtRight && e.x < getWidth() - barDepth) return;
            const int span = vert ? jmax (28, jmin (40, getHeight() / static_cast<int> (tabs.size())))
                                  : jmax (60, getWidth() / static_cast<int> (tabs.size()));
            const int idx = (vert ? e.y : e.x) / span;
            if (isPositiveAndBelow (idx, static_cast<int> (tabs.size())))
                setCurrentTabIndex (idx);
        }
        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff181b20u);
            g.fillAll (bg);
            if (tabs.empty()) return;
            const auto o = bar.getOrientation();
            const bool vert = (o == TabbedButtonBar::TabsAtLeft || o == TabbedButtonBar::TabsAtRight);
            const int span = vert ? jmax (28, jmin (40, getHeight() / static_cast<int> (tabs.size())))
                                  : jmax (60, getWidth() / static_cast<int> (tabs.size()));
            g.setFont (Font (12.5f));
            for (int i = 0; i < static_cast<int> (tabs.size()); ++i)
            {
                Rectangle<int> tr;
                if (o == TabbedButtonBar::TabsAtBottom)      tr = { i * span, getHeight() - barDepth, span - 1, barDepth };
                else if (o == TabbedButtonBar::TabsAtLeft)   tr = { 0, i * span, barDepth, span - 1 };
                else if (o == TabbedButtonBar::TabsAtRight)  tr = { getWidth() - barDepth, i * span, barDepth, span - 1 };
                else                                         tr = { i * span, 0, span - 1, barDepth };

                const bool active = (i == currentIdx);
                g.setColour (active ? Colour (0xff262b34u) : Colour (0xff1a1d24u));
                g.fillRect (tr);
                if (active)
                {
                    g.setColour (Colour (0xffff5c1fu));
                    if (o == TabbedButtonBar::TabsAtBottom)      g.fillRect (tr.withTop (tr.getBottom() - 2));
                    else if (o == TabbedButtonBar::TabsAtLeft)   g.fillRect (tr.withWidth (2));
                    else if (o == TabbedButtonBar::TabsAtRight)  g.fillRect (tr.withLeft (tr.getRight() - 2));
                    else                                         g.fillRect (tr.withHeight (2));
                }
                g.setColour (active ? Colours::white : Colour (0xff9aa3b2u));
                g.drawText (tabs[static_cast<size_t> (i)].name, tr.reduced (6, 0), vert ? Justification::centredLeft : Justification::centred, true);
            }
        }
        ~TabbedComponent() override { for (auto& t : tabs) if (t.owns) delete t.content; }
    private:
        struct Tab { String name; Colour bg; Component* content = nullptr; bool owns = false; };
        TabbedButtonBar bar;
        std::vector<Tab> tabs;
        int currentIdx = -1, barDepth = 28;
    };

    class GroupComponent : public Component
    {
    public:
        enum ColourIds { outlineColourId = 0x1005400, textColourId };
        explicit GroupComponent (const String& name = {}, const String& label = {}) : Component (name), text (label) {}
        void setText (const String& t) { text = t; repaint(); }
        [[nodiscard]] const String& getText() const noexcept { return text; }
        void setTextLabelPosition (Justification) {}
        void paint (Graphics& g) override
        {
            const Colour ol = isColourSpecified (outlineColourId) || getLookAndFeel().isColourSpecified (outlineColourId)
                                  ? findColour (outlineColourId) : Colour (0xff3a404cu);
            g.setColour (ol);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f, 8.0f), 4.0f, 1.0f);
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffe6e9efu);
            g.setColour (tc);
            g.drawText (text, 10, 0, getWidth() - 20, 16, Justification::centredLeft);
        }
    private:
        String text;
    };

    //==========================================================================
    // PopupMenu, MenuBarModel, ProgressBar, FileChooser, AlertWindow, CallOutBox, Windows
    class PopupMenu
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000700, textColourId, headerTextColourId, highlightedBackgroundColourId, highlightedTextColourId };
        struct Options
        {
            Rectangle<int> targetArea;
            Component* targetComp = nullptr;
            bool useMousePos = false;
            [[nodiscard]] Options withTargetComponent (Component* c) const { auto o = *this; o.targetComp = c; return o; }
            [[nodiscard]] Options withTargetComponent (Component& c) const { return withTargetComponent (&c); }
            [[nodiscard]] Options withTargetScreenArea (Rectangle<int> r) const { auto o = *this; o.targetArea = r; o.useMousePos = false; return o; }
            [[nodiscard]] Options withMousePosition() const { auto o = *this; o.useMousePos = true; return o; }
            [[nodiscard]] Options withMinimumWidth (int) const { return *this; }
            [[nodiscard]] Options withMaximumNumColumns (int) const { return *this; }
            [[nodiscard]] Options withParentComponent (Component*) const { return *this; }
            [[nodiscard]] Options withInitiallySelectedItem (int) const { return *this; }
        };

        struct Item
        {
            String text;
            int itemID = 0;
            bool isEnabled = true;
            bool isTicked = false;
            bool isSeparator = false;
            bool isSectionHeader = false;
            std::shared_ptr<PopupMenu> subMenu;
            std::function<void()> action;
            String shortcutKeyDescription;
            Colour colour;
            CommandID commandId = 0;
            ApplicationCommandManager* commandManager = nullptr;

            Item() = default;
            explicit Item (const String& t) : text (t) {}
            [[nodiscard]] Item& setID (int id) { itemID = id; return *this; }
            [[nodiscard]] Item& setEnabled (bool e) { isEnabled = e; return *this; }
            Item& setTicked (bool t) { isTicked = t; return *this; }
            Item& setColour (Colour c) { colour = c; return *this; }
            Item& setAction (std::function<void()> fn) { action = std::move (fn); return *this; }
        };

        void addItem (int id, const String& text, bool isActive = true, bool isTicked = false)
        {
            Item it (text); it.itemID = id; it.isEnabled = isActive; it.isTicked = isTicked;
            items.push_back (std::move (it));
        }
        void addItem (const String& text, bool isActive, bool isTicked, std::function<void()> action)
        {
            Item it (text); it.itemID = nextAutoId++; it.isEnabled = isActive; it.isTicked = isTicked; it.action = std::move (action);
            items.push_back (std::move (it));
        }
        void addItem (const String& text, std::function<void()> action) { addItem (text, true, false, std::move (action)); }
        void addItem (const Item& it) { items.push_back (it); }
        void addCommandItem (ApplicationCommandManager* mgr, CommandID id, const String& displayName = {})
        {
            Item it;
            it.itemID = id;
            it.commandId = id;
            it.commandManager = mgr;
            if (mgr)
            {
                ApplicationCommandInfo liveInfo (id);
                if (mgr->getTargetForCommand (id, liveInfo) != nullptr)
                {
                    it.text = displayName.isNotEmpty() ? displayName : liveInfo.shortName;
                    it.isEnabled = (liveInfo.flags & ApplicationCommandInfo::isDisabled) == 0;
                    it.isTicked  = (liveInfo.flags & ApplicationCommandInfo::isTicked) != 0;
                }
                else if (auto* info = mgr->getCommandForID (id))
                {
                    it.text = displayName.isNotEmpty() ? displayName : info->shortName;
                    it.isEnabled = (info->flags & ApplicationCommandInfo::isDisabled) == 0;
                    it.isTicked  = (info->flags & ApplicationCommandInfo::isTicked) != 0;
                }
            }
            if (it.text.isEmpty()) it.text = displayName;
            items.push_back (std::move (it));
        }
        void addSubMenu (const String& subName, const PopupMenu& sub, bool isActive = true)
        {
            Item it (subName); it.isEnabled = isActive; it.subMenu = std::make_shared<PopupMenu> (sub);
            items.push_back (std::move (it));
        }
        void addSubMenu (const String& subName, const PopupMenu& sub, bool isActive, const Image*, bool isTicked, int itemId = 0)
        {
            Item it (subName); it.itemID = itemId; it.isEnabled = isActive; it.isTicked = isTicked;
            it.subMenu = std::make_shared<PopupMenu> (sub);
            items.push_back (std::move (it));
        }
        void addSeparator() { Item it; it.isSeparator = true; items.push_back (it); }
        void addSectionHeader (const String& title) { Item it (title); it.isSectionHeader = true; it.isEnabled = false; items.push_back (std::move (it)); }
        void addColouredItem (int id, const String& text, Colour c, bool isActive = true, bool isTicked = false)
        {
            Item it (text); it.itemID = id; it.colour = c; it.isEnabled = isActive; it.isTicked = isTicked;
            items.push_back (std::move (it));
        }
        void clear() { items.clear(); }
        [[nodiscard]] int getNumItems() const noexcept { return static_cast<int> (items.size()); }
        [[nodiscard]] bool containsCommandItem (CommandID id) const
        {
            for (const auto& it : items)
            {
                if (it.commandId == id) return true;
                if (it.subMenu && it.subMenu->containsCommandItem (id)) return true;
            }
            return false;
        }
        [[nodiscard]] const std::vector<Item>& getItems() const noexcept { return items; }

        class MenuItemIterator
        {
        public:
            explicit MenuItemIterator (const PopupMenu& m, bool searchRecursive = false) : recursive (searchRecursive) { collect (m); }
            bool next() { if (++idx < static_cast<int> (flat.size())) return true; return false; }
            Item& getItem() { return *flat[static_cast<size_t> (idx)]; }
            const Item& getItem() const { return *flat[static_cast<size_t> (idx)]; }
        private:
            bool recursive = false;
            int idx = -1;
            std::vector<Item*> flat;
            void collect (const PopupMenu& m)
            {
                for (auto& it : const_cast<PopupMenu&> (m).items)
                {
                    flat.push_back (&it);
                    if (recursive && it.subMenu) collect (*it.subMenu);
                }
            }
        };

        void showMenuAsync (const Options& opts, std::function<void (int)> cb = {}) const;
        void showMenuAsync (const Options& opts, ModalCallbackFunction::Callback* cb) const
        {
            showMenuAsync (opts, [cb] (int r) { if (cb) { cb->modalStateFinished (r); delete cb; } });
        }
       #if TORQ_IOS
        static void dismissAllActiveMenus();
       #else
        static void dismissAllActiveMenus() {}
       #endif

    private:
        std::vector<Item> items;
        int nextAutoId = 100000;
    };

    inline PopupMenu* ComboBox::getRootMenu()
    {
        if (! rootMenu) rootMenu = std::make_shared<PopupMenu>();
        return rootMenu.get();
    }
    inline void ComboBox::addItem (const String& text, int id) { getRootMenu()->addItem (id, text); }
    inline void ComboBox::addSeparator() { getRootMenu()->addSeparator(); }
    inline void ComboBox::addSectionHeading (const String& text) { getRootMenu()->addSectionHeader (text); }
    inline void ComboBox::clear (NotificationType)
    {
        if (rootMenu) rootMenu->clear();
        selectedId = 0;
        customText.clear();
        repaint();
    }
    inline void ComboBox::changeItemText (int itemId, const String& newText)
    {
        if (! rootMenu) return;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
        {
            if (it.getItem().itemID == itemId && ! it.getItem().isSeparator && ! it.getItem().isSectionHeader)
            {
                it.getItem().text = newText;
                repaint();
                return;
            }
        }
    }
    inline int ComboBox::getNumItems() const noexcept
    {
        if (! rootMenu) return 0;
        int n = 0;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
            if (it.getItem().itemID != 0 && ! it.getItem().isSeparator && ! it.getItem().isSectionHeader && ! it.getItem().subMenu)
                ++n;
        return n;
    }
    inline String ComboBox::getItemText (int idx) const
    {
        if (! rootMenu || idx < 0) return {};
        int n = 0;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
            if (it.getItem().itemID != 0 && ! it.getItem().isSeparator && ! it.getItem().isSectionHeader && ! it.getItem().subMenu)
                if (n++ == idx) return it.getItem().text;
        return {};
    }
    inline int ComboBox::getItemId (int idx) const noexcept
    {
        if (! rootMenu || idx < 0) return 0;
        int n = 0;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
            if (it.getItem().itemID != 0 && ! it.getItem().isSeparator && ! it.getItem().isSectionHeader && ! it.getItem().subMenu)
                if (n++ == idx) return it.getItem().itemID;
        return 0;
    }
    inline int ComboBox::getSelectedItemIndex() const noexcept
    {
        if (! rootMenu || selectedId == 0) return -1;
        int n = 0;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
            if (it.getItem().itemID != 0 && ! it.getItem().isSeparator && ! it.getItem().isSectionHeader && ! it.getItem().subMenu)
            {
                if (it.getItem().itemID == selectedId) return n;
                ++n;
            }
        return -1;
    }
    inline String ComboBox::getText() const
    {
        const int idx = getSelectedItemIndex();
        return idx >= 0 ? getItemText (idx) : (customText.isNotEmpty() ? customText : placeholder);
    }

    inline void ComboBox::showPopup()
    {
        if (! rootMenu) return;
        PopupMenu::MenuItemIterator it (*rootMenu, true);
        while (it.next())
            if (! it.getItem().isSeparator && ! it.getItem().isSectionHeader && ! it.getItem().subMenu)
                it.getItem().isTicked = (selectedId != 0 && it.getItem().itemID == selectedId);
        SafePointer<ComboBox> safe (this);
        rootMenu->showMenuAsync (PopupMenu::Options().withTargetComponent (this), [safe] (int chosenId)
        {
            if (safe != nullptr && chosenId != 0)
            {
                safe->customText.clear();
                safe->setSelectedId (chosenId, sendNotificationSync);
            }
        });
    }

    inline void ComboBox::resized()
    {
        if (inlineEditor)
        {
            const int arrowW = jmin (24, jmax (16, getHeight()));
            inlineEditor->setBounds (getLocalBounds().withTrimmedRight (arrowW));
        }
    }

    inline void ComboBox::showTextEditor()
    {
        if (inlineEditor != nullptr) return;
        inlineEditor = std::make_shared<TextEditor> (getName());
        inlineEditor->setFont (getLookAndFeel().getComboBoxFont (*this));
        inlineEditor->setJustification (just);
        inlineEditor->setText (getText(), false);
        inlineEditor->selectAll();
        const int arrowW = jmin (24, jmax (16, getHeight()));
        inlineEditor->setBounds (getLocalBounds().withTrimmedRight (arrowW));
        SafePointer<ComboBox> safe (this);
        inlineEditor->onReturnKey = [safe] { if (safe != nullptr) safe->hideTextEditor (false); };
        inlineEditor->onEscapeKey = [safe] { if (safe != nullptr) safe->hideTextEditor (true); };
        inlineEditor->onFocusLost = [safe] { if (safe != nullptr) safe->hideTextEditor (false); };
        addAndMakeVisible (inlineEditor.get());
        inlineEditor->grabKeyboardFocus();
    }

    inline void ComboBox::hideTextEditor (bool discard)
    {
        if (! inlineEditor) return;
        auto ed = std::move (inlineEditor);
        const String entered = ed->getText();
        removeChildComponent (ed.get());
        if (! discard)
        {
            selectedId = 0;
            setText (entered, sendNotificationSync);
        }
        repaint();
    }

    class MenuBarModel
    {
    public:
        virtual ~MenuBarModel()
        {
            if (watchedMgr != nullptr)
                watchedMgr->removeChangeListener (&cmdListener);
        }
        virtual StringArray getMenuBarNames() = 0;
        virtual PopupMenu getMenuForIndex (int topLevelMenuIndex, const String& menuName) = 0;
        virtual void menuItemSelected (int menuItemID, int topLevelMenuIndex) = 0;
        void setApplicationCommandManagerToWatch (ApplicationCommandManager* m)
        {
            if (watchedMgr == m) return;
            if (watchedMgr != nullptr)
                watchedMgr->removeChangeListener (&cmdListener);
            watchedMgr = m;
            if (watchedMgr != nullptr)
                watchedMgr->addChangeListener (&cmdListener);
        }
        [[nodiscard]] ApplicationCommandManager* getWatchedCommandManager() const noexcept { return watchedMgr; }
        void menuItemsChanged();
        static void setMacMainMenu (MenuBarModel* model, const PopupMenu* extraAppleMenuItems = nullptr, const String& recentItemsName = {});
    private:
        struct CmdListener final : public ChangeListener
        {
            MenuBarModel& owner;
            explicit CmdListener (MenuBarModel& o) : owner (o) {}
            void changeListenerCallback (ChangeBroadcaster*) override { owner.menuItemsChanged(); }
        };
        ApplicationCommandManager* watchedMgr = nullptr;
        CmdListener cmdListener { *this };
    };

    class MenuBarComponent : public Component
    {
    public:
        explicit MenuBarComponent (MenuBarModel* m = nullptr) : model (m) {}
        void setModel (MenuBarModel* m) { model = m; repaint(); }
        [[nodiscard]] MenuBarModel* getModel() const noexcept { return model; }

        struct MenuBarLayout
        {
            float fontSize = 13.0f;
            std::vector<Rectangle<int>> rects;
        };

        [[nodiscard]] MenuBarLayout computeMenuLayout (const StringArray& names) const
        {
            MenuBarLayout out;
            if (names.isEmpty()) return out;

            auto build = [&] (float fontSize, int padX, int minW, int startX)
            {
                std::vector<Rectangle<int>> r;
                r.reserve (static_cast<size_t> (names.size()));
                const Font f (fontSize);
                int curX = startX;
                const int h = jmax (1, getHeight() - 4);
                for (int i = 0; i < names.size(); ++i)
                {
                    const int w = jmax (minW, f.getStringWidth (names[i]) + padX);
                    r.emplace_back (curX, 2, w, h);
                    curX += w;
                }
                return std::pair { r, curX };
            };

            const int avail = getWidth();
            auto [normalRects, normalRight] = build (13.0f, 18, 36, 6);
            if (avail <= 0 || normalRight <= avail - 2)
            {
                out.fontSize = 13.0f;
                out.rects = std::move (normalRects);
                return out;
            }

            // Compact phone width: fit all top-level menus cleanly without clipping the rightmost items.
            for (const float fs : { 12.0f, 11.0f, 10.2f })
            {
                const Font f (fs);
                int textSum = 0;
                std::vector<int> textW;
                textW.reserve (static_cast<size_t> (names.size()));
                for (int i = 0; i < names.size(); ++i)
                {
                    const int tw = f.getStringWidth (names[i]);
                    textW.push_back (tw);
                    textSum += tw;
                }
                const int slack = (avail - 8) - textSum;
                if (slack >= names.size() * 4 || fs <= 10.3f)
                {
                    const int extraPer = jmax (2, slack / jmax (1, names.size()));
                    int curX = 4;
                    const int h = jmax (1, getHeight() - 4);
                    out.fontSize = fs;
                    out.rects.reserve (static_cast<size_t> (names.size()));
                    for (int i = 0; i < names.size(); ++i)
                    {
                        const int w = jmax (22, textW[static_cast<size_t> (i)] + extraPer);
                        out.rects.emplace_back (curX, 2, w, h);
                        curX += w;
                    }
                    // If slightly over due to rounding/minW, scale proportionally to fit exactly inside avail.
                    if (curX > avail - 2 && curX > 4)
                    {
                        const float scale = static_cast<float> (avail - 6) / static_cast<float> (curX - 4);
                        int sx = 3;
                        for (auto& rc : out.rects)
                        {
                            const int sw = jmax (18, static_cast<int> (std::floor (static_cast<float> (rc.getWidth()) * scale)));
                            rc = Rectangle<int> (sx, 2, sw, h);
                            sx += sw;
                        }
                    }
                    return out;
                }
            }
            out.fontSize = 13.0f;
            out.rects = std::move (normalRects);
            return out;
        }

        [[nodiscard]] int getMenuIndexAt (int x) const
        {
            if (! model) return -1;
            const auto names = model->getMenuBarNames();
            const auto layout = computeMenuLayout (names);
            for (size_t i = 0; i < layout.rects.size(); ++i)
                if (x >= layout.rects[i].getX() && x < layout.rects[i].getRight())
                    return static_cast<int> (i);
            return -1;
        }

        void mouseMove (const MouseEvent& e) override
        {
            const int h = getMenuIndexAt (e.x);
            if (h != hoveredIdx) { hoveredIdx = h; repaint(); }
        }
        void mouseExit (const MouseEvent&) override
        {
            if (hoveredIdx != -1) { hoveredIdx = -1; repaint(); }
        }
        void mouseDown (const MouseEvent& e) override
        {
            if (! model) return;
            const int idx = getMenuIndexAt (e.x);
            if (idx < 0) return;
            const auto names = model->getMenuBarNames();
            if (! isPositiveAndBelow (idx, names.size())) return;
            activeIdx = idx;
            repaint();
            const auto layout = computeMenuLayout (names);
            const auto cell = (static_cast<size_t> (idx) < layout.rects.size())
                                  ? layout.rects[static_cast<size_t> (idx)]
                                  : Rectangle<int> (6, 0, 40, getHeight());
            const auto screenArea = localAreaToGlobal ({ cell.getX(), 0, cell.getWidth(), getHeight() });
            auto pm = model->getMenuForIndex (idx, names[idx]);
            SafePointer<MenuBarComponent> safe (this);
            auto* mdl = model;
            pm.showMenuAsync (PopupMenu::Options().withTargetScreenArea (screenArea), [safe, mdl, idx, pm] (int chosenId)
            {
                if (safe != nullptr) { safe->activeIdx = -1; safe->repaint(); }
                if (chosenId == 0 || ! mdl) return;
                PopupMenu::MenuItemIterator it (pm, true);
                while (it.next())
                {
                    const auto& item = it.getItem();
                    if (item.itemID == chosenId && ! item.subMenu)
                    {
                        if (item.action) item.action();
                        else if (item.commandManager && item.commandId != 0) item.commandManager->invokeDirectly (item.commandId, true);
                        else mdl->menuItemSelected (chosenId, idx);
                        return;
                    }
                }
                mdl->menuItemSelected (chosenId, idx);
            });
        }

        void paint (Graphics& g) override
        {
            const Colour bg = getLookAndFeel().isColourSpecified (PopupMenu::backgroundColourId)
                                  ? getLookAndFeel().findColour (PopupMenu::backgroundColourId) : Colour (0xff16191du);
            const Colour hi = getLookAndFeel().isColourSpecified (PopupMenu::highlightedBackgroundColourId)
                                  ? getLookAndFeel().findColour (PopupMenu::highlightedBackgroundColourId) : Colour (0xff262b32u);
            const Colour tc = getLookAndFeel().isColourSpecified (PopupMenu::textColourId)
                                  ? getLookAndFeel().findColour (PopupMenu::textColourId) : Colour (0xffd8dde3u);
            g.fillAll (bg);
            if (! model) return;
            const auto names = model->getMenuBarNames();
            const auto layout = computeMenuLayout (names);
            g.setFont (Font (layout.fontSize));
            for (int i = 0; i < names.size() && static_cast<size_t> (i) < layout.rects.size(); ++i)
            {
                const auto& cell = layout.rects[static_cast<size_t> (i)];
                if (i == activeIdx || i == hoveredIdx)
                {
                    g.setColour (hi);
                    g.fillRoundedRectangle (cell.toFloat(), 3.0f);
                }
                g.setColour (tc);
                g.drawFittedText (names[i], cell.reduced (1, 0), Justification::centred, 1, 0.85f);
            }
        }

    private:
        MenuBarModel* model = nullptr;
        int hoveredIdx = -1, activeIdx = -1;
    };

    class ProgressBar : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1001900, foregroundColourId };
        explicit ProgressBar (double& p) : progress (p) {}
        void setPercentageDisplay (bool b) noexcept { showPercent = b; repaint(); }
        void setTextToDisplay (const String& t) { text = t; repaint(); }
        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff1c1f25u);
            const Colour fg = isColourSpecified (foregroundColourId) || getLookAndFeel().isColourSpecified (foregroundColourId)
                                  ? findColour (foregroundColourId) : Colour (0xffff5c1fu);
            g.setColour (bg);
            g.fillRoundedRectangle (r, 3.0f);
            const float f = static_cast<float> (jlimit (0.0, 1.0, progress));
            if (f > 0.0f)
            {
                g.setColour (fg);
                g.fillRoundedRectangle ({ r.getX(), r.getY(), r.getWidth() * f, r.getHeight() }, 3.0f);
            }
            const String label = text.isNotEmpty() ? text : (showPercent && progress >= 0.0 ? (String (roundToInt (f * 100.0f)) + "%") : String());
            if (label.isNotEmpty() && r.getHeight() >= 12.0f)
            {
                g.setColour (Colours::white);
                g.setFont (Font (jlimit (10.0f, 12.5f, r.getHeight() * 0.65f)));
                g.drawText (label, r.reduced (4.0f, 0.0f), Justification::centred, true);
            }
        }
    private:
        double& progress;
        String text;
        bool showPercent = true;
    };

    class FilePreviewComponent : public Component
    {
    public:
        virtual void selectedFileChanged (const File& newSelectedFile) = 0;
    };

    struct FileBrowserComponent
    {
        static constexpr int openMode               = 1 << 0;
        static constexpr int saveMode               = 1 << 1;
        static constexpr int canSelectFiles         = 1 << 2;
        static constexpr int canSelectDirectories   = 1 << 3;
        static constexpr int canSelectMultipleItems = 1 << 4;
        static constexpr int warnAboutOverwriting   = 1 << 5;
        static constexpr int useTreeView            = 1 << 6;
    };

    class FileChooser
    {
    public:
        FileChooser (const String& title, const File& initial = {}, const String& patterns = {}, bool = true, bool = false, Component* = nullptr)
            : dialogTitle (title), initialFile (initial), filePatterns (patterns) {}
        ~FileChooser() { if (alive) alive->store (false); }

        void launchAsync (int flags, std::function<void (const FileChooser&)> callback, FilePreviewComponent* = nullptr);
        [[nodiscard]] File getResult() const { return results.empty() ? File() : results.front(); }
        [[nodiscard]] Array<File> getResults() const { Array<File> a; for (const auto& f : results) a.add (f); return a; }

    private:
        String dialogTitle;
        File initialFile;
        String filePatterns;
        std::vector<File> results;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };

   #if TORQ_IOS
    void triggerIosHaptic (int style) noexcept;
    void showIosSaveCompleteAndShare (const String& title, const String& message, const File& path);
   #else
    inline void triggerIosHaptic (int) noexcept {}
    inline void showIosSaveCompleteAndShare (const String&, const String&, const File&) {}
   #endif

    enum class MessageBoxIconType { NoIcon = 0, QuestionIcon, WarningIcon, InfoIcon };

    class MessageBoxOptions
    {
    public:
        MessageBoxIconType icon = MessageBoxIconType::NoIcon;
        String title, message, button1, button2, button3;
        Component* parent = nullptr;

        [[nodiscard]] MessageBoxOptions withIconType (MessageBoxIconType t) const { auto o = *this; o.icon = t; return o; }
        [[nodiscard]] MessageBoxOptions withTitle (const String& s) const { auto o = *this; o.title = s; return o; }
        [[nodiscard]] MessageBoxOptions withMessage (const String& s) const { auto o = *this; o.message = s; return o; }
        [[nodiscard]] MessageBoxOptions withButton (const String& s) const
        {
            auto o = *this;
            if (o.button1.isEmpty()) o.button1 = s;
            else if (o.button2.isEmpty()) o.button2 = s;
            else o.button3 = s;
            return o;
        }
        [[nodiscard]] MessageBoxOptions withAssociatedComponent (Component* c) const { auto o = *this; o.parent = c; return o; }
    };

    class AlertWindow : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1001800, textColourId, outlineColourId };
        AlertWindow (const String& title, const String& msg, MessageBoxIconType = MessageBoxIconType::NoIcon, Component* associatedComponent = nullptr)
            : Component (title), windowTitle (title), message (msg)
        {
            modalCentreTarget = associatedComponent;
            setWantsKeyboardFocus (true);
        }

        void setMessage (const String& msg) { message = msg; autoResize(); repaint(); }
        void addButton (const String& name, int returnVal, const KeyPress& key1 = {}, const KeyPress& key2 = {})
        {
            auto b = std::make_unique<TextButton> (name);
            b->onClick = [this, returnVal] { exitModalState (returnVal); };
            addAndMakeVisible (b.get());
            buttons.push_back ({ name, returnVal, key1, key2, std::move (b) });
            autoResize();
        }
        [[nodiscard]] TextButton* getButton (const String& name) const noexcept
        {
            for (const auto& b : buttons) if (b.name == name) return b.widget.get();
            return nullptr;
        }
        void addTextEditor (const String& name, const String& initialContents, const String& label = {}, bool isPassword = false)
        {
            auto ed = std::make_unique<TextEditor> (name, isPassword ? static_cast<torq_wchar> ('*') : 0);
            ed->setText (initialContents, false);
            ed->setEscapeAndReturnKeysConsumed (false);
            addAndMakeVisible (ed.get());
            auto* raw = ed.get();
            editors[name.toStdString()] = std::move (ed);
            rows.push_back ({ RowKind::editor, label, raw, 28 });
            autoResize();
        }
        [[nodiscard]] TextEditor* getTextEditor (const String& name) const
        {
            auto it = editors.find (name.toStdString());
            return it != editors.end() ? it->second.get() : nullptr;
        }
        [[nodiscard]] String getTextEditorContents (const String& name) const
        {
            if (auto* e = getTextEditor (name)) return e->getText();
            return {};
        }
        void addComboBox (const String& name, const StringArray& items, const String& label = {})
        {
            auto cb = std::make_unique<ComboBox> (name);
            cb->addItemList (items, 1);
            if (! items.isEmpty()) cb->setSelectedItemIndex (0, dontSendNotification);
            addAndMakeVisible (cb.get());
            auto* raw = cb.get();
            combos[name.toStdString()] = std::move (cb);
            rows.push_back ({ RowKind::combo, label, raw, 28 });
            autoResize();
        }
        [[nodiscard]] ComboBox* getComboBoxComponent (const String& name) const
        {
            auto it = combos.find (name.toStdString());
            return it != combos.end() ? it->second.get() : nullptr;
        }
        void addTextBlock (const String& t) { if (t.isNotEmpty()) { if (message.isNotEmpty()) message += "\n"; message += t; autoResize(); repaint(); } }
        void addCustomComponent (Component* c)
        {
            if (! c) return;
            addAndMakeVisible (c);
            rows.push_back ({ RowKind::custom, {}, c, jmax (24, c->getHeight()) });
            autoResize();
        }

        void visibilityChanged() override
        {
            if (isVisible())
            {
                for (const auto& r : rows)
                    if (r.kind == RowKind::editor && r.comp != nullptr)
                    {
                        if (auto* ed = dynamic_cast<TextEditor*> (r.comp))
                        {
                            ed->grabKeyboardFocus();
                            ed->selectAll();
                            break;
                        }
                    }
            }
        }

        bool keyPressed (const KeyPress& k) override
        {
            for (const auto& b : buttons)
                if ((b.k1.isValid() && k == b.k1) || (b.k2.isValid() && k == b.k2))
                {
                    exitModalState (b.ret);
                    return true;
                }
            return Component::keyPressed (k);
        }

        void autoResize()
        {
            int contentW = 420;
            for (const auto& row : rows)
                if (row.kind == RowKind::custom && row.comp != nullptr && row.comp->getWidth() > 0)
                    contentW = jmax (contentW, row.comp->getWidth() + 32);

            const int msgH = messageHeightForWidth (contentW - 32);
            int h = 16 + 24 + (msgH > 0 ? msgH + 10 : 6);
            for (const auto& row : rows)
            {
                const int rh = (row.kind == RowKind::custom && row.comp != nullptr && row.comp->getHeight() > 0)
                                   ? row.comp->getHeight() : row.defaultHeight;
                h += (row.label.isNotEmpty() ? 18 : 0) + rh + 8;
            }
            if (! buttons.empty()) h += 42;
            h = jmax (160, h + 12);

            const int targetW = jmax (contentW, getWidth());
            const int targetH = jmax (h, getHeight());
            if (targetW != getWidth() || targetH != getHeight())
                setSize (targetW, targetH);
            else
                resized();
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (16);
            area.removeFromTop (24);
            const int msgH = messageHeightForWidth (area.getWidth());
            if (msgH > 0) area.removeFromTop (msgH + 10);
            else          area.removeFromTop (6);

            if (! buttons.empty())
            {
                auto row = area.removeFromBottom (30);
                const int n = static_cast<int> (buttons.size());
                const int bw = jmin (120, jmax (64, (row.getWidth() - 8 * (n - 1)) / jmax (1, n)));
                for (int i = n - 1; i >= 0; --i)
                {
                    buttons[static_cast<size_t> (i)].widget->setBounds (row.removeFromRight (bw));
                    row.removeFromRight (8);
                }
                area.removeFromBottom (10);
            }

            labelRects.clear();
            for (const auto& r : rows)
            {
                if (r.label.isNotEmpty())
                    labelRects.push_back ({ r.label, area.removeFromTop (18) });
                const int rh = (r.kind == RowKind::custom && r.comp != nullptr && r.comp->getHeight() > 0)
                                   ? r.comp->getHeight() : r.defaultHeight;
                auto slot = area.removeFromTop (rh);
                if (r.comp != nullptr)
                {
                    if (r.kind == RowKind::custom && r.comp->getWidth() > 0 && r.comp->getWidth() < slot.getWidth())
                        r.comp->setBounds (slot.withSizeKeepingCentre (r.comp->getWidth(), rh));
                    else
                        r.comp->setBounds (slot);
                }
                area.removeFromTop (8);
            }
        }

        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff1c1f25u);
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffe6e9efu);
            const Colour ol = isColourSpecified (outlineColourId) || getLookAndFeel().isColourSpecified (outlineColourId)
                                  ? findColour (outlineColourId) : Colour (0xff3a404cu);
            g.fillAll (bg);
            g.setColour (ol);
            g.drawRect (getLocalBounds(), 1);

            auto area = getLocalBounds().reduced (16);
            g.setColour (tc);
            g.setFont (Font (15.0f).boldened());
            g.drawText (windowTitle, area.removeFromTop (24), Justification::centredLeft);

            const int msgH = messageHeightForWidth (area.getWidth());
            if (msgH > 0)
            {
                g.setFont (Font (13.0f));
                g.setColour (tc.withMultipliedAlpha (0.82f));
                g.drawFittedText (message, area.removeFromTop (msgH), Justification::topLeft, 12);
            }

            g.setFont (Font (12.0f));
            g.setColour (tc.withMultipliedAlpha (0.75f));
            for (const auto& [lbl, rect] : labelRects)
                g.drawText (lbl, rect, Justification::bottomLeft);
        }

        static void showMessageBoxAsync (MessageBoxIconType icon, const String& title, const String& msg, const String& btn = "OK", Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr);
        static void showOkCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& okText = {}, const String& cancelText = {}, Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr);
        static void showYesNoCancelBox (MessageBoxIconType icon, const String& title, const String& msg, const String& yesText = {}, const String& noText = {}, const String& cancelText = {}, Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr);
        static void showAsync (const MessageBoxOptions& opts, std::function<void (int)> cb);
        static void showAsync (const MessageBoxOptions& opts, ModalCallbackFunction::Callback* cb)
        {
            showAsync (opts, [cb] (int r) { if (cb) { cb->modalStateFinished (r); delete cb; } });
        }

    private:
        [[nodiscard]] int messageHeightForWidth (int w) const
        {
            if (message.isEmpty() || w <= 0) return 0;
            const Font f (13.0f);
            StringArray paras;
            paras.addLines (message);
            int lines = 0;
            for (const auto& p : paras)
            {
                if (p.isEmpty()) { ++lines; continue; }
                const float tw = f.getStringWidthFloat (p);
                lines += jmax (1, static_cast<int> (std::ceil (tw / static_cast<float> (jmax (60, w)))));
            }
            return jlimit (18, 220, lines * 17 + 4);
        }

        enum class RowKind { editor, combo, custom };
        struct RowEntry { RowKind kind; String label; Component* comp = nullptr; int defaultHeight = 28; };
        struct ButtonEntry { String name; int ret = 0; KeyPress k1, k2; std::unique_ptr<TextButton> widget; };
        String windowTitle, message;
        std::vector<ButtonEntry> buttons;
        std::vector<RowEntry> rows;
        std::vector<std::pair<String, Rectangle<int>>> labelRects;
        std::map<std::string, std::unique_ptr<TextEditor>> editors;
        std::map<std::string, std::unique_ptr<ComboBox>> combos;
    };

    class CallOutBox : public Component
    {
    public:
        CallOutBox (std::unique_ptr<Component> content, Rectangle<int> areaToPointTo, Component* parentComp)
            : hosted (std::move (content))
        {
            setWantsKeyboardFocus (true);
            const int cw = hosted ? jmax (140, hosted->getWidth()) : 200;
            const int ch = hosted ? jmax (80, hosted->getHeight()) : 120;
            const int pad = 8;
            const int totalW = cw + pad * 2;
            const int totalH = ch + pad * 2;

            if (hosted)
            {
                addAndMakeVisible (hosted.get());
                hosted->setBounds (pad, pad, cw, ch);
            }

            if (parentComp != nullptr)
            {
                parentComp->addAndMakeVisible (this);
                Rectangle<int> target (areaToPointTo.getRight() + 4, areaToPointTo.getY(), totalW, totalH);
                setBounds (target.constrainedWithin (parentComp->getLocalBounds()));
            }
            else
            {
                const auto* disp = Desktop::getInstance().getDisplays().getDisplayForRect (areaToPointTo);
                const auto area = disp ? disp->userArea : Rectangle<int> (0, 25, 1440, 875);
                Rectangle<int> target (areaToPointTo.getRight() + 6, areaToPointTo.getCentreY() - totalH / 2, totalW, totalH);
                if (target.getRight() > area.getRight())
                    target.setPosition (areaToPointTo.getX() - totalW - 6, target.getY());
                setBounds (target.constrainedWithin (area));
                addToDesktop (ComponentPeer::windowHasDropShadow | ComponentPeer::windowIsTemporary);
                setAlwaysOnTop (true);
                setVisible (true);
                toFront (true);
            }
        }

        static CallOutBox& launchAsynchronously (std::unique_ptr<Component> content, Rectangle<int> areaToPointTo, Component* parentComp)
        {
            auto* box = new CallOutBox (std::move (content), areaToPointTo, parentComp);
            box->deleteOnDismiss = true;
            return *box;
        }

        void dismiss()
        {
            if (dismissed) return;
            dismissed = true;
            setVisible (false);
            if (auto* p = getParentComponent()) p->removeChildComponent (this);
            if (deleteOnDismiss)
            {
                SafePointer<CallOutBox> safe (this);
                MessageManager::callAsync ([safe] { delete safe.getComponent(); });
            }
        }

        bool keyPressed (const KeyPress& k) override
        {
            if (k.isKeyCode (KeyPress::escapeKey)) { dismiss(); return true; }
            return Component::keyPressed (k);
        }

        void resized() override
        {
            if (hosted) hosted->setBounds (getLocalBounds().reduced (8));
        }

        void paint (Graphics& g) override
        {
            const Colour bg = getLookAndFeel().isColourSpecified (PopupMenu::backgroundColourId)
                                  ? getLookAndFeel().findColour (PopupMenu::backgroundColourId) : Colour (0xff1a1e24u);
            const Colour ol = getLookAndFeel().isColourSpecified (AlertWindow::outlineColourId)
                                  ? getLookAndFeel().findColour (AlertWindow::outlineColourId) : Colour (0xff434a54u);
            g.setColour (bg);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
            g.setColour (ol);
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 6.0f, 1.0f);
        }

    private:
        std::unique_ptr<Component> hosted;
        bool deleteOnDismiss = false;
        bool dismissed = false;
    };

    //==========================================================================
    // ResizableWindow, DocumentWindow, DialogWindow, ThreadWithProgressWindow
    struct ComponentBoundsConstrainer
    {
        void setFixedAspectRatio (double r) noexcept { fixedAspect = r; }
        void setSizeLimits (int minW_, int minH_, int maxW_, int maxH_) noexcept
        {
            minW = minW_; minH = minH_; maxW = maxW_; maxH = maxH_;
        }
        void setMinimumSize (int w, int h) noexcept { minW = w; minH = h; }
        void setMaximumSize (int w, int h) noexcept { maxW = w; maxH = h; }
        [[nodiscard]] Rectangle<int> constrainBounds (Rectangle<int> b) const noexcept
        {
            int w = b.getWidth(), h = b.getHeight();
            if (minW > 0) w = jmax (minW, w);
            if (maxW > 0) w = jmin (maxW, w);
            if (minH > 0) h = jmax (minH, h);
            if (maxH > 0) h = jmin (maxH, h);
            if (fixedAspect > 0.01 && h > 0)
            {
                h = roundToInt (static_cast<double> (w) / fixedAspect);
                if (minH > 0 && h < minH) { h = minH; w = roundToInt (static_cast<double> (h) * fixedAspect); }
                if (maxH > 0 && h > maxH) { h = maxH; w = roundToInt (static_cast<double> (h) * fixedAspect); }
            }
            return b.withSize (jmax (1, w), jmax (1, h));
        }
        double fixedAspect = 0.0;
        int minW = 0, minH = 0, maxW = 0, maxH = 0;
    };

    class ResizableWindow : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1005700 };
        ResizableWindow (const String& name, Colour bg, bool) : Component (name), background (bg) {}
        void setBackgroundColour (Colour bg) { background = bg; repaint(); }
        [[nodiscard]] ComponentBoundsConstrainer* getConstrainer() noexcept { return &constrainer; }
        virtual void activeWindowStatusChanged() {}
        void setContentOwned (Component* content, bool resizeToFit)
        {
            if (ownedContent.get() == content) return;
            if (contentComp) removeChildComponent (contentComp);
            ownedContent.reset (content);
            contentComp = content;
            if (content)
            {
                addAndMakeVisible (content);
                if (resizeToFit && content->getWidth() > 0 && content->getHeight() > 0)
                    setSize (content->getWidth(), content->getHeight());
                else
                    resized();
            }
        }
        void setContentNonOwned (Component* content, bool resizeToFit)
        {
            if (contentComp) removeChildComponent (contentComp);
            ownedContent.reset();
            contentComp = content;
            if (content)
            {
                addAndMakeVisible (content);
                if (resizeToFit && content->getWidth() > 0 && content->getHeight() > 0)
                    setSize (content->getWidth(), content->getHeight());
                else
                    resized();
            }
        }
        void clearContentComponent() { setContentNonOwned (nullptr, false); }
        [[nodiscard]] Component* getContentComponent() const noexcept { return contentComp; }
        void setResizable (bool r, bool) { if (auto* p = getPeer()) p->setResizable (r); }
        void setResizeLimits (int minW, int minH, int maxW, int maxH)
        {
            constrainer.setSizeLimits (minW, minH, maxW, maxH);
            if (auto* p = getPeer()) p->setResizeLimits (minW, minH, maxW, maxH);
        }
        void setFullScreen (bool b)
        {
            fullScreen = b;
            if (auto* p = getPeer()) p->setFullScreen (b);
        }
        [[nodiscard]] bool isFullScreen() const noexcept { return getPeer() ? getPeer()->isFullScreen() : fullScreen; }
        void setMinimised (bool b) noexcept { minimised = b; if (auto* p = getPeer()) p->setMinimised (b); }
        [[nodiscard]] bool isMinimised() const noexcept { return getPeer() ? getPeer()->isMinimised() : minimised; }
        [[nodiscard]] String getWindowStateAsString() const
        {
            return (isFullScreen() ? String ("fs ") : String()) + getBounds().toString();
        }
        bool restoreWindowStateFromString (const String& s)
        {
            String rest = s.trim();
            const bool wantFs = rest.startsWith ("fs ");
            if (wantFs) rest = rest.substring (3).trim();
            const auto r = Rectangle<int>::fromString (rest);
            if (r.isEmpty()) return false;
            setBounds (r);
            if (wantFs) setFullScreen (true);
            return true;
        }
        void resized() override { if (contentComp) contentComp->setBounds (getLocalBounds()); }
        void paint (Graphics& g) override { g.fillAll (background); }

    protected:
        Colour background;
        Component* contentComp = nullptr;
        std::unique_ptr<Component> ownedContent;
        bool fullScreen = false, minimised = false;
        ComponentBoundsConstrainer constrainer;
    };

    class DocumentWindow : public ResizableWindow
    {
    public:
        enum TitleBarButtons { minimiseButton = 1, maximiseButton = 2, closeButton = 4, allButtons = 7 };
        DocumentWindow (const String& name, Colour bg, int requiredButtons, bool addToDesktopFlag = true)
            : ResizableWindow (name, bg, addToDesktopFlag)
        {
            int flags = ComponentPeer::windowAppearsOnTaskbar | ComponentPeer::windowHasTitleBar | ComponentPeer::windowHasDropShadow;
            if ((requiredButtons & minimiseButton) != 0) flags |= ComponentPeer::windowHasMinimiseButton;
            if ((requiredButtons & maximiseButton) != 0) flags |= ComponentPeer::windowHasMaximiseButton;
            if ((requiredButtons & closeButton) != 0)    flags |= ComponentPeer::windowHasCloseButton;
            if (addToDesktopFlag) addToDesktop (flags);
        }
        void setUsingNativeTitleBar (bool) {}
        void setMenuBar (MenuBarModel* m, int menuBarHeight = 24)
        {
            if (menuBar) { removeChildComponent (menuBar.get()); menuBar.reset(); }
            if (m != nullptr)
            {
                menuBarH = jmax (18, menuBarHeight);
                menuBar = std::make_unique<MenuBarComponent> (m);
                addAndMakeVisible (menuBar.get());
            }
            else
            {
                menuBarH = 0;
            }
            resized();
        }
        [[nodiscard]] MenuBarComponent* getMenuBarComponent() const noexcept { return menuBar.get(); }
        void resized() override
        {
            auto r = getLocalBounds();
            if (menuBar) menuBar->setBounds (r.removeFromTop (menuBarH));
            if (contentComp) contentComp->setBounds (r);
        }
        void setTitleBarHeight (int) {}
        virtual void closeButtonPressed() { setVisible (false); }
    private:
        std::unique_ptr<MenuBarComponent> menuBar;
        int menuBarH = 0;
    };

    class DialogWindow : public DocumentWindow
    {
    public:
        struct LaunchOptions
        {
            struct ContentHolder
            {
                Component* ptr = nullptr;
                bool owned = false;
                void setOwned (Component* c) { ptr = c; owned = true; }
                void setNonOwned (Component* c) { ptr = c; owned = false; }
                Component* get() const noexcept { return ptr; }
                operator Component*() const noexcept { return ptr; }
            };
            String dialogTitle;
            Colour dialogBackgroundColour { 0xff1c1f25u };
            ContentHolder content;
            Component* componentToCentreAround = nullptr;
            bool escapeKeyTriggersCloseButton = true;
            bool useNativeTitleBar = true;
            bool resizable = true;
            bool useBottomRightCornerResizer = false;
            DialogWindow* launchAsync()
            {
                struct AutoDeleteDialog final : public DialogWindow
                {
                    AutoDeleteDialog (const String& t, Colour bg, bool esc) : DialogWindow (t, bg, esc) {}
                    void closeButtonPressed() override { setVisible (false); delete this; }
                };
                auto* w = new AutoDeleteDialog (dialogTitle, dialogBackgroundColour, escapeKeyTriggersCloseButton);
                w->setResizable (resizable, useBottomRightCornerResizer);
                if (content.ptr)
                {
                    if (content.owned) w->setContentOwned (content.ptr, true);
                    else w->setContentNonOwned (content.ptr, true);
                }
                const int dw = jmax (320, w->getWidth());
                const int dh = jmax (200, w->getHeight());
                if (componentToCentreAround != nullptr)
                    w->centreAroundComponent (componentToCentreAround, dw, dh);
                else
                    w->centreWithSize (dw, dh);
                w->setVisible (true);
                w->toFront (true);
                return w;
            }
        };
        DialogWindow (const String& name, Colour bg, bool escapeCloses_, bool addToDesk = true)
            : DocumentWindow (name, bg, closeButton, addToDesk), escapeCloses (escapeCloses_) {}
        bool keyPressed (const KeyPress& k) override
        {
            if (escapeCloses && k.isKeyCode (KeyPress::escapeKey))
            {
                closeButtonPressed();
                return true;
            }
            return DocumentWindow::keyPressed (k);
        }
    private:
        bool escapeCloses = true;
    };

    class ThreadWithProgressWindow : public Thread
    {
    public:
        ThreadWithProgressWindow (const String& windowTitle, bool hasProgressBar_, bool hasCancelButton_,
                                  int = 10000, const String& cancelText_ = "Cancel", Component* assoc = nullptr)
            : Thread (windowTitle), title (windowTitle), cancelText (cancelText_), associatedComp (assoc),
              hasProgressBar (hasProgressBar_), hasCancelButton (hasCancelButton_) {}
        ~ThreadWithProgressWindow() override
        {
            signalThreadShouldExit();
            if (worker.joinable()) worker.join();
            poller.reset();
            progressWindow.reset();
        }
        void setProgress (double p) noexcept { progress.store (p, std::memory_order_relaxed); }
        void setStatusMessage (const String& s)
        {
            std::lock_guard<std::mutex> lk (msgMutex);
            status = s;
        }
        bool runThread (int = 0)
        {
            finished.store (false, std::memory_order_relaxed);
            run();
            const bool cancelled = threadShouldExit();
            finished.store (true, std::memory_order_relaxed);
            threadComplete (cancelled);
            return ! cancelled;
        }
        void launchThread (int = 0)
        {
            if (! ComponentPeer::isDesktopGuiRunning())
            {
                runThread();
                return;
            }
            if (worker.joinable()) worker.join();
            finished.store (false, std::memory_order_relaxed);

            struct ProgressDialog final : public Component
            {
                ThreadWithProgressWindow& owner;
                double shownProgress = 0.0;
                ProgressBar bar { shownProgress };
                TextButton cancelBtn;
                String shownStatus;

                explicit ProgressDialog (ThreadWithProgressWindow& o) : Component (o.title), owner (o), cancelBtn (o.cancelText.isNotEmpty() ? o.cancelText : String ("Cancel"))
                {
                    modalCentreTarget = o.associatedComp;
                    setSize (400, 140);
                    if (o.hasProgressBar) addAndMakeVisible (bar);
                    if (o.hasCancelButton)
                    {
                        cancelBtn.onClick = [this] { owner.signalThreadShouldExit(); cancelBtn.setEnabled (false); };
                        addAndMakeVisible (cancelBtn);
                    }
                    resized();
                }
                void refresh()
                {
                    shownProgress = owner.progress.load (std::memory_order_relaxed);
                    {
                        std::lock_guard<std::mutex> lk (owner.msgMutex);
                        shownStatus = owner.status;
                    }
                    bar.repaint();
                    repaint();
                }
                void resized() override
                {
                    auto r = getLocalBounds().reduced (16);
                    r.removeFromTop (52);
                    if (owner.hasProgressBar)
                        bar.setBounds (r.removeFromTop (16));
                    if (owner.hasCancelButton)
                    {
                        auto bot = getLocalBounds().reduced (16).removeFromBottom (28);
                        cancelBtn.setBounds (bot.removeFromRight (92));
                    }
                }
                void paint (Graphics& g) override
                {
                    const Colour bg = getLookAndFeel().isColourSpecified (AlertWindow::backgroundColourId)
                                          ? getLookAndFeel().findColour (AlertWindow::backgroundColourId) : Colour (0xff1c1f25u);
                    const Colour tc = getLookAndFeel().isColourSpecified (AlertWindow::textColourId)
                                          ? getLookAndFeel().findColour (AlertWindow::textColourId) : Colour (0xffe6e9efu);
                    g.fillAll (bg);
                    auto r = getLocalBounds().reduced (16);
                    g.setColour (tc);
                    g.setFont (Font (14.5f).boldened());
                    g.drawText (owner.title, r.removeFromTop (24), Justification::centredLeft);
                    g.setFont (Font (12.5f));
                    g.setColour (tc.withMultipliedAlpha (0.75f));
                    g.drawText (shownStatus, r.removeFromTop (22), Justification::centredLeft);
                }
            };

            struct PollTimer final : public Timer
            {
                ThreadWithProgressWindow& owner;
                ProgressDialog* dlg = nullptr;
                int64 startMs = Time::currentTimeMillis();
                const int64 showDelayMs = 150;

                explicit PollTimer (ThreadWithProgressWindow& o) : owner (o) { startTimer (25); }
                void timerCallback() override
                {
                    if (owner.finished.load (std::memory_order_acquire))
                    {
                        stopTimer();
                        if (owner.worker.joinable()) owner.worker.join();
                        const bool cancelled = owner.threadShouldExit();
                        dlg = nullptr;
                        owner.progressWindow.reset();
                        owner.threadComplete (cancelled);
                        return;
                    }
                    if (! dlg && (Time::currentTimeMillis() - startMs) >= showDelayMs)
                    {
                        auto made = std::make_unique<ProgressDialog> (owner);
                        dlg = made.get();
                        made->enterModalState (true, nullptr, false);
                        owner.progressWindow = std::move (made);
                    }
                    if (dlg)
                        dlg->refresh();
                }
            };

            progressWindow.reset();
            worker = std::thread ([this] {
                run();
                finished.store (true, std::memory_order_release);
            });
            poller = std::make_unique<PollTimer> (*this);
        }
        virtual void threadComplete (bool userPressedCancel) { (void) userPressedCancel; }
    private:
        String title, status, cancelText;
        Component::SafePointer<Component> associatedComp;
        bool hasProgressBar = true, hasCancelButton = true;
        std::mutex msgMutex;
        std::atomic<double> progress { 0.0 };
        std::atomic<bool> finished { false };
        std::thread worker;
        std::unique_ptr<Component> progressWindow;
        std::unique_ptr<Timer> poller;
    };

    //==========================================================================
    // MidiKeyboardComponent, AudioDeviceSelectorComponent, PluginListComponent, Editors, RecentlyOpenedFilesList, NSViewComponent, VideoComponent

    class MidiKeyboardComponent : public Component, private MidiKeyboardState::Listener
    {
    public:
        enum Orientation { horizontalKeyboard = 0, verticalKeyboardFacingLeft, verticalKeyboardFacingRight };
        enum ColourIds { whiteNoteColourId = 0x1005000, blackNoteColourId, keySeparatorLineColourId, mouseOverKeyOverlayColourId, keyDownOverlayColourId, textLabelColourId, upDownButtonBackgroundColourId, upDownButtonArrowColourId, shadowColourId };

        MidiKeyboardComponent (MidiKeyboardState& s, Orientation o) : state (s), orient (o)
        {
            state.addListener (this);
        }
        ~MidiKeyboardComponent() override
        {
            if (mouseNote >= 0)
                state.noteOff (midiCh, mouseNote, 0.0f);
            state.removeListener (this);
        }

        void setKeyWidth (float w) noexcept { keyWidth = jmax (4.0f, w); repaint(); }
        [[nodiscard]] float getKeyWidth() const noexcept { return keyWidth; }
        void setAvailableRange (int lo, int hi) noexcept
        {
            lowNote = jlimit (0, 127, lo);
            highNote = jlimit (lowNote, 127, hi);
            lowestVisible = lowNote;
            repaint();
        }
        void setLowestVisibleKey (int note) noexcept { lowestVisible = jlimit (lowNote, highNote, note); repaint(); }
        [[nodiscard]] int getLowestVisibleKey() const noexcept { return lowestVisible; }
        void setMidiChannel (int ch) noexcept { midiCh = jlimit (1, 16, ch); }
        void setKeyPressBaseOctave (int) {}
        void setScrollButtonsVisible (bool b) noexcept { showScrollButtons = b; repaint(); }
        void setOctaveForMiddleC (int oct) noexcept { middleCOctave = oct; repaint(); }
        void clearKeyMappings() {}
        void setVelocity (float v, bool usePos) noexcept { velocity = jlimit (0.01f, 1.0f, v); useMousePosForVelocity = usePos; }

        [[nodiscard]] static bool isBlackNote (int note) noexcept
        {
            const int n = ((note % 12) + 12) % 12;
            return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
        }
        [[nodiscard]] static float noteOffsetInWhiteKeys (int note) noexcept
        {
            static constexpr float offsets[12] = { 0.0f, 0.65f, 1.0f, 1.72f, 2.0f, 3.0f, 3.63f, 4.0f, 4.68f, 5.0f, 5.74f, 6.0f };
            const int oct = note / 12;
            const int deg = ((note % 12) + 12) % 12;
            return static_cast<float> (oct * 7) + offsets[deg];
        }
        [[nodiscard]] Rectangle<float> getRectangleForKey (int noteNumber) const noexcept
        {
            const float baseOff = noteOffsetInWhiteKeys (lowestVisible);
            const float noteOff = noteOffsetInWhiteKeys (noteNumber);
            const float h = static_cast<float> (jmax (1, getHeight()));
            if (isBlackNote (noteNumber))
            {
                const float bw = keyWidth * 0.62f;
                const float x = (noteOff - baseOff) * keyWidth;
                return { x, 0.0f, bw, h * 0.62f };
            }
            const float x = (noteOff - baseOff) * keyWidth;
            return { x, 0.0f, keyWidth, h };
        }
        [[nodiscard]] int getNoteAtPosition (Point<float> p) const noexcept
        {
            if (! getLocalBounds().toFloat().contains (p)) return -1;
            // Black keys sit on top of white keys, so hit-test black keys first.
            for (int note = lowestVisible; note <= highNote; ++note)
                if (isBlackNote (note) && getRectangleForKey (note).contains (p))
                    return note;
            for (int note = lowestVisible; note <= highNote; ++note)
                if (! isBlackNote (note) && getRectangleForKey (note).contains (p))
                    return note;
            return -1;
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled() || e.mods.isPopupMenu()) return;
            const int note = getNoteAtPosition (e.position);
            if (note >= 0)
            {
                if (mouseNote >= 0 && mouseNote != note)
                    state.noteOff (midiCh, mouseNote, 0.0f);
                mouseNote = note;
                const float vel = useMousePosForVelocity
                                      ? jlimit (0.1f, 1.0f, e.position.y / static_cast<float> (jmax (1, getHeight())))
                                      : velocity;
                state.noteOn (midiCh, note, vel);
                repaint();
            }
        }
        void mouseDrag (const MouseEvent& e) override
        {
            if (! isEnabled() || e.mods.isPopupMenu()) return;
            const int note = getNoteAtPosition (e.position);
            if (note == mouseNote) return;
            if (mouseNote >= 0)
                state.noteOff (midiCh, mouseNote, 0.0f);
            mouseNote = note;
            if (mouseNote >= 0)
            {
                const float vel = useMousePosForVelocity
                                      ? jlimit (0.1f, 1.0f, e.position.y / static_cast<float> (jmax (1, getHeight())))
                                      : velocity;
                state.noteOn (midiCh, mouseNote, vel);
            }
            repaint();
        }
        void mouseUp (const MouseEvent&) override
        {
            if (mouseNote >= 0)
            {
                const int old = mouseNote;
                mouseNote = -1;
                state.noteOff (midiCh, old, 0.0f);
                repaint();
            }
        }
        void mouseMove (const MouseEvent& e) override
        {
            const int n = getNoteAtPosition (e.position);
            if (n != hoverNote) { hoverNote = n; repaint(); }
        }
        void mouseExit (const MouseEvent&) override
        {
            if (hoverNote >= 0) { hoverNote = -1; repaint(); }
        }

        void paint (Graphics& g) override
        {
            (void) orient;
            g.fillAll (Colour (0xff14161au));
            const Colour whiteCol = isColourSpecified (whiteNoteColourId) ? findColour (whiteNoteColourId) : Colour (0xffe8ebf0u);
            const Colour blackCol = isColourSpecified (blackNoteColourId) ? findColour (blackNoteColourId) : Colour (0xff181b22u);
            const Colour sepCol   = isColourSpecified (keySeparatorLineColourId) ? findColour (keySeparatorLineColourId) : Colour (0xff3a404cu);
            const Colour downCol  = isColourSpecified (keyDownOverlayColourId) ? findColour (keyDownOverlayColourId) : Colour (0xffff5c1fu);
            const Colour overCol  = isColourSpecified (mouseOverKeyOverlayColourId) ? findColour (mouseOverKeyOverlayColourId) : Colour (0x33ff5c1fu);
            const Colour txtCol   = isColourSpecified (textLabelColourId) ? findColour (textLabelColourId) : Colour (0xff666e7au);

            const float wLimit = static_cast<float> (getWidth());
            // Pass 1: white keys
            for (int note = lowestVisible; note <= highNote; ++note)
            {
                if (isBlackNote (note)) continue;
                const auto kr = getRectangleForKey (note);
                if (kr.getX() >= wLimit) break;
                const bool isDown = state.isNoteOnForChannels (0xffff, note);
                g.setColour (isDown ? downCol : whiteCol);
                g.fillRect (kr.withTrimmedRight (1.0f));
                if (! isDown && note == hoverNote)
                {
                    g.setColour (overCol);
                    g.fillRect (kr.withTrimmedRight (1.0f));
                }
                g.setColour (sepCol);
                g.drawVerticalLine (roundToInt (kr.getRight() - 1.0f), 0.0f, kr.getHeight());
                if (note % 12 == 0 && keyWidth >= 10.0f)
                {
                    const int oct = (note / 12) - (5 - middleCOctave);
                    g.setColour (isDown ? Colours::white : txtCol);
                    g.setFont (Font (jmin (10.5f, keyWidth * 0.65f)));
                    g.drawText ("C" + String (oct), kr.toNearestInt().withTrimmedTop (jmax (0, getHeight() - 15)), Justification::centred, false);
                }
            }
            // Pass 2: black keys
            for (int note = lowestVisible; note <= highNote; ++note)
            {
                if (! isBlackNote (note)) continue;
                const auto kr = getRectangleForKey (note);
                if (kr.getX() >= wLimit) break;
                const bool isDown = state.isNoteOnForChannels (0xffff, note);
                g.setColour (isDown ? downCol : blackCol);
                g.fillRoundedRectangle (kr, 1.5f);
                if (! isDown && note == hoverNote)
                {
                    g.setColour (overCol);
                    g.fillRoundedRectangle (kr, 1.5f);
                }
            }
        }
    private:
        void handleNoteOn (MidiKeyboardState*, int, int, float) override { repaint(); }
        void handleNoteOff (MidiKeyboardState*, int, int, float) override { repaint(); }

        MidiKeyboardState& state;
        Orientation orient = horizontalKeyboard;
        float keyWidth = 16.0f, velocity = 0.8f;
        int lowNote = 0, highNote = 127, lowestVisible = 36, midiCh = 1, middleCOctave = 3;
        int mouseNote = -1, hoverNote = -1;
        bool useMousePosForVelocity = false, showScrollButtons = false;
    };

    class AudioDeviceSelectorComponent : public Component
    {
    public:
        AudioDeviceSelectorComponent (AudioDeviceManager& mgr, int, int maxInCh, int, int, bool showMidiInputs, bool, bool, bool)
            : manager (mgr), showInput (maxInCh > 0), showMidiIn (showMidiInputs)
        {
            outLabel.setText ("Output Device", dontSendNotification);
            inLabel.setText ("Input Device", dontSendNotification);
            rateLabel.setText ("Sample Rate", dontSendNotification);
            bufLabel.setText ("Buffer Size", dontSendNotification);
            midiLabel.setText ("MIDI Inputs", dontSendNotification);
            for (auto* c : std::initializer_list<Component*> { &outLabel, &outBox, &rateLabel, &rateBox, &bufLabel, &bufBox, &testBtn })
                addAndMakeVisible (c);
            if (showInput)
            {
                addAndMakeVisible (inLabel);
                addAndMakeVisible (inBox);
            }
            if (showMidiIn)
            {
                addAndMakeVisible (midiLabel);
                addAndMakeVisible (midiViewport);
                midiViewport.setViewedComponent (&midiListContent, false);
                midiViewport.setScrollBarsShown (true, false);
                rebuildMidiInputList();
            }

            const auto setup = manager.getAudioDeviceSetup();
            if (auto* t = manager.getCurrentDeviceTypeObject())
            {
                t->scanForDevices();
                const auto outNames = t->getDeviceNames (false);
                for (int i = 0; i < outNames.size(); ++i) outBox.addItem (outNames[i], i + 1);
                const int oIdx = outNames.indexOf (setup.outputDeviceName);
                if (oIdx >= 0) outBox.setSelectedItemIndex (oIdx, dontSendNotification);
                else if (! outNames.isEmpty()) outBox.setSelectedItemIndex (0, dontSendNotification);

                if (showInput)
                {
                    inBox.addItem ("(none)", 1);
                    const auto inNames = t->getDeviceNames (true);
                    for (int i = 0; i < inNames.size(); ++i) inBox.addItem (inNames[i], i + 2);
                    const int iIdx = inNames.indexOf (setup.inputDeviceName);
                    if (iIdx >= 0) inBox.setSelectedId (iIdx + 2, dontSendNotification);
                    else inBox.setSelectedId (1, dontSendNotification);
                }
            }
            if (auto* dev = manager.getCurrentAudioDevice())
                availRates = dev->getAvailableSampleRates();
            if (availRates.isEmpty())
                availRates = { 44100.0, 48000.0, 88200.0, 96000.0 };
            for (int i = 0; i < availRates.size(); ++i)
            {
                rateBox.addItem (String (static_cast<int> (availRates[i])) + " Hz", i + 1);
                if (approximatelyEqual (setup.sampleRate, availRates[i], 10.0)) rateBox.setSelectedId (i + 1, dontSendNotification);
            }
            if (rateBox.getSelectedId() == 0 && ! availRates.isEmpty()) rateBox.setSelectedId (1, dontSendNotification);
            const int bufs[] = { 64, 128, 256, 512, 1024, 2048 };
            for (int i = 0; i < 6; ++i)
            {
                bufBox.addItem (String (bufs[i]) + " samples", i + 1);
                if (setup.bufferSize == bufs[i]) bufBox.setSelectedId (i + 1, dontSendNotification);
            }
            if (bufBox.getSelectedId() == 0) bufBox.setSelectedId (4, dontSendNotification);

            auto applySetup = [this] {
                auto s = manager.getAudioDeviceSetup();
                if (outBox.getText().isNotEmpty()) s.outputDeviceName = outBox.getText();
                if (showInput) s.inputDeviceName = (inBox.getSelectedId() > 1) ? inBox.getText() : String();
                const int ri = rateBox.getSelectedItemIndex();
                if (isPositiveAndBelow (ri, availRates.size())) s.sampleRate = availRates[ri];
                const int bufs[] = { 64, 128, 256, 512, 1024, 2048 };
                const int bi = bufBox.getSelectedItemIndex();
                if (isPositiveAndBelow (bi, 6)) s.bufferSize = bufs[bi];
                manager.setAudioDeviceSetup (s, true);
            };
            outBox.onChange  = applySetup;
            inBox.onChange   = applySetup;
            rateBox.onChange = applySetup;
            bufBox.onChange  = applySetup;
            testBtn.onClick  = [this] { manager.playTestSound(); };
            const int midiH = showMidiIn ? 108 : 0;
            setSize (440, (showInput ? 216 : 180) + midiH);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            auto row = [&] (Label& lbl, ComboBox& cb) {
                auto line = r.removeFromTop (28);
                lbl.setBounds (line.removeFromLeft (120));
                cb.setBounds (line);
                r.removeFromTop (8);
            };
            row (outLabel, outBox);
            if (showInput) row (inLabel, inBox);
            row (rateLabel, rateBox);
            row (bufLabel, bufBox);
            r.removeFromTop (6);
            testBtn.setBounds (r.removeFromTop (28).removeFromLeft (140));
            if (showMidiIn)
            {
                r.removeFromTop (12);
                auto midiArea = r;
                midiLabel.setBounds (midiArea.removeFromLeft (120).removeFromTop (24));
                midiViewport.setBounds (midiArea);
                layoutMidiRows();
            }
        }
        void paint (Graphics& g) override
        {
            const Colour bg = getLookAndFeel().isColourSpecified (ResizableWindow::backgroundColourId)
                                  ? getLookAndFeel().findColour (ResizableWindow::backgroundColourId)
                                  : Colour (0xff181b20u);
            g.fillAll (bg);
        }
    private:
        void rebuildMidiInputList()
        {
            midiButtons.clear();
            midiListContent.removeAllChildren();
            const auto devs = MidiInput::getAvailableDevices();
            if (devs.isEmpty())
            {
                noMidiLabel.setText ("No MIDI input devices found.", dontSendNotification);
                midiListContent.addAndMakeVisible (noMidiLabel);
            }
            else
            {
                for (const auto& d : devs)
                {
                    auto* tb = midiButtons.add (new ToggleButton (d.name));
                    tb->setToggleState (manager.isMidiInputDeviceEnabled (d.identifier), dontSendNotification);
                    const String devId = d.identifier;
                    tb->onClick = [this, tb, devId] { manager.setMidiInputDeviceEnabled (devId, tb->getToggleState()); };
                    midiListContent.addAndMakeVisible (tb);
                }
            }
            layoutMidiRows();
        }
        void layoutMidiRows()
        {
            const int w = jmax (140, midiViewport.getWidth() - 12);
            if (midiButtons.isEmpty())
            {
                noMidiLabel.setBounds (0, 0, w, 24);
                midiListContent.setSize (w, 26);
                return;
            }
            int y = 0;
            for (auto* tb : midiButtons)
            {
                tb->setBounds (0, y, w, 24);
                y += 26;
            }
            midiListContent.setSize (w, jmax (26, y));
        }
        AudioDeviceManager& manager;
        bool showInput = false, showMidiIn = false;
        Array<double> availRates;
        Label outLabel, inLabel, rateLabel, bufLabel, midiLabel, noMidiLabel;
        ComboBox outBox, inBox, rateBox, bufBox;
        TextButton testBtn { "Test Sound" };
        Viewport midiViewport;
        Component midiListContent;
        OwnedArray<ToggleButton> midiButtons;
    };

    class PluginListComponent : public Component, private TableListBoxModel, private ChangeListener
    {
    public:
        PluginListComponent (AudioPluginFormatManager& fm, KnownPluginList& list, const File&, PropertiesFile*, bool = true)
            : formats (fm), plugins (list)
        {
            (void) formats;
            auto& hdr = table.getHeader();
            hdr.addColumn ("Name", 1, 240);
            hdr.addColumn ("Format", 2, 80);
            hdr.addColumn ("Category", 3, 130);
            hdr.addColumn ("Manufacturer", 4, 160);
            table.setModel (this);
            table.setMultipleSelectionEnabled (true);
            addAndMakeVisible (table);
            plugins.addChangeListener (this);
            rebuildRows();
        }
        ~PluginListComponent() override { plugins.removeChangeListener (this); }
        [[nodiscard]] TextButton& getOptionsButton() noexcept { return optionsButton; }
        [[nodiscard]] TableListBox& getTableListBox() noexcept { return table; }
        void removeSelectedPlugins()
        {
            const auto sel = table.getSelectedRows();
            for (int i = sel.size() - 1; i >= 0; --i)
            {
                const int row = sel[i];
                if (isPositiveAndBelow (row, (int) sortedTypes.size()))
                    plugins.removeType (sortedTypes[(size_t) row]);
                else if (const int bi = row - (int) sortedTypes.size(); isPositiveAndBelow (bi, (int) sortedBlacklist.size()))
                    plugins.removeFromBlacklist (sortedBlacklist[(size_t) bi]);
            }
            table.deselectAllRows();
            rebuildRows();
        }
        void resized() override { table.setBounds (getLocalBounds()); }
        void paint (Graphics& g) override
        {
            const Colour bg = getLookAndFeel().isColourSpecified (ListBox::backgroundColourId)
                                  ? getLookAndFeel().findColour (ListBox::backgroundColourId)
                                  : Colour (0xff181b20u);
            g.fillAll (bg);
        }
    private:
        void rebuildRows()
        {
            const auto types = plugins.getTypes();
            sortedTypes.assign (types.begin(), types.end());
            const auto bl = plugins.getBlacklistedFiles();
            sortedBlacklist.assign (bl.begin(), bl.end());

            if (sortColumn >= 1 && sortColumn <= 4)
            {
                const int col = sortColumn;
                const bool fwd = sortForwards;
                auto fieldOf = [col] (const PluginDescription& d) -> const String&
                {
                    return col == 1 ? d.name
                         : col == 2 ? d.pluginFormatName
                         : col == 3 ? d.category
                                    : d.manufacturerName;
                };
                std::stable_sort (sortedTypes.begin(), sortedTypes.end(), [&] (const PluginDescription& a, const PluginDescription& b)
                {
                    int cmp = fieldOf (a).compareIgnoreCase (fieldOf (b));
                    if (cmp == 0) cmp = a.name.compareIgnoreCase (b.name);
                    if (cmp == 0) cmp = a.pluginFormatName.compareIgnoreCase (b.pluginFormatName);
                    return fwd ? (cmp < 0) : (cmp > 0);
                });
                std::stable_sort (sortedBlacklist.begin(), sortedBlacklist.end(), [col, fwd] (const String& a, const String& b)
                {
                    const File fa (a), fb (b);
                    const String sa = col == 4 ? fa.getParentDirectory().getFullPathName() : fa.getFileName();
                    const String sb = col == 4 ? fb.getParentDirectory().getFullPathName() : fb.getFileName();
                    const int cmp = sa.compareIgnoreCase (sb);
                    return fwd ? (cmp < 0) : (cmp > 0);
                });
            }

            table.updateContent();
            table.repaint();
        }
        void changeListenerCallback (ChangeBroadcaster*) override { rebuildRows(); }
        void sortOrderChanged (int column, bool forwards) override
        {
            sortColumn = column;
            sortForwards = forwards;
            rebuildRows();
        }
        int getNumRows() override { return (int) (sortedTypes.size() + sortedBlacklist.size()); }
        void paintRowBackground (Graphics& g, int row, int w, int h, bool sel) override
        {
            const Colour base = getLookAndFeel().isColourSpecified (ListBox::backgroundColourId)
                                    ? getLookAndFeel().findColour (ListBox::backgroundColourId)
                                    : Colour (0xff181b20u);
            const bool isDark = (static_cast<int> (base.getRed()) * 299
                                 + static_cast<int> (base.getGreen()) * 587
                                 + static_cast<int> (base.getBlue()) * 114) < 128000;
            const Colour alt = isDark ? base.brighter (0.04f) : base.darker (0.04f);
            g.setColour (sel ? Colour (0x44ff5c1fu) : (row % 2 == 0 ? base : alt));
            g.fillRect (0, 0, w, h);
        }
        void paintCell (Graphics& g, int row, int colId, int w, int h, bool) override
        {
            const Colour tc = getLookAndFeel().isColourSpecified (ListBox::textColourId)
                                  ? getLookAndFeel().findColour (ListBox::textColourId)
                                  : Colour (0xffe6e9efu);
            if (isPositiveAndBelow (row, (int) sortedTypes.size()))
            {
                const auto& d = sortedTypes[(size_t) row];
                const String txt = colId == 1 ? d.name : colId == 2 ? d.pluginFormatName : colId == 3 ? d.category : d.manufacturerName;
                g.setColour (tc);
                g.setFont (Font (12.5f));
                g.drawText (txt, 6, 0, jmax (0, w - 10), h, Justification::centredLeft, true);
                return;
            }
            const int bi = row - (int) sortedTypes.size();
            if (! isPositiveAndBelow (bi, (int) sortedBlacklist.size())) return;
            const File f (sortedBlacklist[(size_t) bi]);
            const String txt = colId == 1 ? f.getFileName() : colId == 2 ? "Not working" : colId == 3 ? "Failed scan" : f.getParentDirectory().getFullPathName();
            g.setColour (Colour (0xffe06c75u));
            g.setFont (Font (12.5f));
            g.drawText (txt, 6, 0, jmax (0, w - 10), h, Justification::centredLeft, true);
        }
        AudioPluginFormatManager& formats;
        KnownPluginList& plugins;
        TableListBox table;
        TextButton optionsButton { "Options..." };
        std::vector<PluginDescription> sortedTypes;
        std::vector<String> sortedBlacklist;
        int sortColumn = 0;
        bool sortForwards = true;
    };

    class AudioProcessorEditor : public Component
    {
    public:
        explicit AudioProcessorEditor (AudioProcessor& p) : processor (p) {}
        explicit AudioProcessorEditor (AudioProcessor* p) : processor (*p) {}
        [[nodiscard]] AudioProcessor* getAudioProcessor() const noexcept { return &processor; }
        void setResizable (bool allowHostResize, bool) noexcept { resizableFlag = allowHostResize; }
        [[nodiscard]] bool isResizable() const noexcept { return resizableFlag; }
        void setResizeLimits (int minW, int minH, int maxW, int maxH)
        {
            constrainer.setSizeLimits (minW, minH, maxW, maxH);
            if (auto* top = getTopLevelComponent(); top && top->getPeer())
                top->getPeer()->setResizeLimits (minW, minH, maxW, maxH);
        }
        [[nodiscard]] ComponentBoundsConstrainer* getConstrainer() noexcept { return &constrainer; }
        AudioProcessor& processor;
    private:
        bool resizableFlag = false;
        ComponentBoundsConstrainer constrainer;
    };

    class GenericAudioProcessorEditor : public AudioProcessorEditor,
                                        private AudioProcessorParameter::Listener,
                                        private Timer
    {
    public:
        explicit GenericAudioProcessorEditor (AudioProcessor& p) : AudioProcessorEditor (p)
        {
            content = std::make_unique<Component>();
            viewport.setViewedComponent (content.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);

            const auto& params = p.getParameters();
            rows.reserve (static_cast<size_t> (params.size()));
            for (int i = 0; i < params.size(); ++i)
            {
                auto* param = params[i];
                if (! param) continue;
                auto row = std::make_unique<ParamRow>();
                row->param = param;
                row->nameLabel.setText (param->getName (48), dontSendNotification);
                row->nameLabel.setJustificationType (Justification::centredLeft);
                row->nameLabel.setFont (Font (12.5f));
                content->addAndMakeVisible (row->nameLabel);

                row->valueLabel.setText (param->getCurrentValueAsText(), dontSendNotification);
                row->valueLabel.setJustificationType (Justification::centredRight);
                row->valueLabel.setFont (Font (12.0f));
                content->addAndMakeVisible (row->valueLabel);

                ParamRow* rawRow = row.get();
                if (auto* bp = dynamic_cast<AudioParameterBool*> (param))
                {
                    row->toggle = std::make_unique<ToggleButton> ();
                    row->toggle->setToggleState (bp->get(), dontSendNotification);
                    row->toggle->onClick = [this, rawRow]
                    {
                        if (updatingFromParam || ! rawRow->param) return;
                        rawRow->param->beginChangeGesture();
                        rawRow->param->setValueNotifyingHost (rawRow->toggle->getToggleState() ? 1.0f : 0.0f);
                        rawRow->param->endChangeGesture();
                        rawRow->valueLabel.setText (rawRow->param->getCurrentValueAsText(), dontSendNotification);
                    };
                    content->addAndMakeVisible (row->toggle.get());
                }
                else if (auto* cp = dynamic_cast<AudioParameterChoice*> (param))
                {
                    row->combo = std::make_unique<ComboBox>();
                    row->combo->addItemList (cp->choices, 1);
                    row->combo->setSelectedItemIndex (cp->getIndex(), dontSendNotification);
                    row->combo->onChange = [this, rawRow, cp]
                    {
                        if (updatingFromParam || ! rawRow->param) return;
                        const int idx = rawRow->combo->getSelectedItemIndex();
                        if (idx >= 0)
                        {
                            rawRow->param->beginChangeGesture();
                            rawRow->param->setValueNotifyingHost (cp->convertTo0to1 (static_cast<float> (idx)));
                            rawRow->param->endChangeGesture();
                            rawRow->valueLabel.setText (rawRow->param->getCurrentValueAsText(), dontSendNotification);
                        }
                    };
                    content->addAndMakeVisible (row->combo.get());
                }
                else
                {
                    row->slider = std::make_unique<Slider> (Slider::LinearHorizontal, Slider::NoTextBox);
                    row->slider->setScrollWheelEnabled (true);
                    row->slider->setRange (0.0, 1.0, 0.0);
                    row->slider->setDoubleClickReturnValue (true, static_cast<double> (param->getDefaultValue()));
                    row->slider->setValue (static_cast<double> (param->getValue()), dontSendNotification);
                    row->slider->onDragStart = [rawRow] { if (rawRow->param) rawRow->param->beginChangeGesture(); };
                    row->slider->onDragEnd   = [rawRow] { if (rawRow->param) rawRow->param->endChangeGesture(); };
                    row->slider->onValueChange = [this, rawRow]
                    {
                        if (updatingFromParam || ! rawRow->param) return;
                        rawRow->param->setValueNotifyingHost (static_cast<float> (rawRow->slider->getValue()));
                        rawRow->valueLabel.setText (rawRow->param->getCurrentValueAsText(), dontSendNotification);
                    };
                    content->addAndMakeVisible (row->slider.get());
                }

                param->addListener (this);
                rows.push_back (std::move (row));
            }

            setSize (440, jlimit (88, 460, static_cast<int> (rows.size()) * rowHeight + 20));
            startTimerHz (15);
        }

        ~GenericAudioProcessorEditor() override
        {
            stopTimer();
            for (auto& r : rows)
                if (r->param) r->param->removeListener (this);
        }

        void resized() override
        {
            const auto area = getLocalBounds().reduced (6);
            viewport.setBounds (area);
            const int contentW = jmax (200, viewport.getMaximumVisibleWidth());
            const int contentH = jmax (area.getHeight(), static_cast<int> (rows.size()) * rowHeight + 8);
            content->setBounds (0, 0, contentW, contentH);

            int y = 4;
            const int nameW = jlimit (96, 160, contentW * 32 / 100);
            const int valW  = jlimit (64, 96, contentW * 20 / 100);
            for (auto& r : rows)
            {
                Rectangle<int> line (4, y, contentW - 8, rowHeight - 4);
                r->nameLabel.setBounds (line.removeFromLeft (nameW));
                line.removeFromLeft (6);
                r->valueLabel.setBounds (line.removeFromRight (valW));
                line.removeFromRight (6);
                if (r->toggle)      r->toggle->setBounds (line);
                else if (r->combo)  r->combo->setBounds (line.reduced (0, 1));
                else if (r->slider) r->slider->setBounds (line);
                y += rowHeight;
            }
        }

        void paint (Graphics& g) override
        {
            const Colour bg = getLookAndFeel().isColourSpecified (ResizableWindow::backgroundColourId)
                                  ? getLookAndFeel().findColour (ResizableWindow::backgroundColourId)
                                  : Colour (0xff16191du);
            g.fillAll (bg);
            if (rows.empty())
            {
                g.setColour (getLookAndFeel().isColourSpecified (Label::textColourId)
                                 ? getLookAndFeel().findColour (Label::textColourId)
                                 : Colour (0xff8b939eu));
                g.setFont (Font (13.0f));
                g.drawText (processor.getName() + " (no automatable parameters)", getLocalBounds().reduced (12), Justification::centred);
            }
        }

    private:
        struct ParamRow
        {
            AudioProcessorParameter* param = nullptr;
            Label nameLabel;
            Label valueLabel;
            std::unique_ptr<Slider> slider;
            std::unique_ptr<ToggleButton> toggle;
            std::unique_ptr<ComboBox> combo;
        };

        void parameterValueChanged (int, float) override { needsSync.store (true, std::memory_order_relaxed); }
        void parameterGestureChanged (int, bool) override {}

        void timerCallback() override
        {
            if (! needsSync.exchange (false, std::memory_order_relaxed))
                return;
            ScopedValueSetter<bool> guard (updatingFromParam, true);
            for (auto& r : rows)
            {
                if (! r->param) continue;
                if (r->toggle)
                    r->toggle->setToggleState (r->param->getValue() >= 0.5f, dontSendNotification);
                else if (auto* cp = dynamic_cast<AudioParameterChoice*> (r->param); cp && r->combo)
                    r->combo->setSelectedItemIndex (cp->getIndex(), dontSendNotification);
                else if (r->slider)
                    r->slider->setValue (static_cast<double> (r->param->getValue()), dontSendNotification);
                r->valueLabel.setText (r->param->getCurrentValueAsText(), dontSendNotification);
            }
        }

        static constexpr int rowHeight = 30;
        Viewport viewport;
        std::unique_ptr<Component> content;
        std::vector<std::unique_ptr<ParamRow>> rows;
        std::atomic<bool> needsSync { false };
        bool updatingFromParam = false;
    };

    class RecentlyOpenedFilesList
    {
    public:
        void setMaxNumberOfItems (int n) noexcept { maxItems = jmax (1, n); }
        void addFile (const File& f)
        {
            removeFile (f);
            files.insert (0, f);
            while (files.size() > maxItems) files.removeLast();
        }
        void removeFile (const File& f) { files.removeAllInstancesOf (f); }
        void clear() { files.clear(); }
        [[nodiscard]] int getNumFiles() const noexcept { return files.size(); }
        [[nodiscard]] File getFile (int i) const { return files[i]; }
        void removeNonExistentFiles()
        {
            for (int i = files.size() - 1; i >= 0; --i)
                if (! files[i].exists()) files.remove (i);
        }
        [[nodiscard]] String toString() const
        {
            StringArray s;
            for (const auto& f : files) s.add (f.getFullPathName());
            return s.joinIntoString ("\n");
        }
        void restoreFromString (const String& text)
        {
            files.clear();
            for (const auto& line : StringArray::fromLines (text))
                if (line.trim().isNotEmpty()) files.add (File (line.trim()));
        }
    private:
        Array<File> files;
        int maxItems = 12;
    };

    /** Native macOS NSView host component (used by TorqCore AVFoundation VideoPlayer & AU/VST3 native views). */
    class NSViewComponent : public Component
    {
    public:
        NSViewComponent() { activeList().push_back (this); }
        ~NSViewComponent() override
        {
            detachPlatformView();
            auto& list = activeList();
            list.erase (std::remove (list.begin(), list.end(), this), list.end());
        }
        void setView (void* nsView)
        {
            if (viewHandle == nsView) { syncPlatformView(); return; }
            detachPlatformView();
            viewHandle = nsView;
            syncPlatformView();
        }
        [[nodiscard]] void* getView() const noexcept { return viewHandle; }
        void resizeToFitView();
        void resized() override                 { syncPlatformView(); }
        void moved() override                   { syncPlatformView(); }
        void visibilityChanged() override       { syncPlatformView(); }
        void parentHierarchyChanged() override  { syncPlatformView(); }

        void syncPlatformView();
        void detachPlatformView();
        std::function<void()> onAttachedToWindow;

        static std::vector<NSViewComponent*>& activeList() noexcept
        {
            static std::vector<NSViewComponent*> list;
            return list;
        }
    private:
        void* viewHandle = nullptr;
    };

    AudioProcessorEditor* createNativeHostedPluginEditor (AudioPluginInstance& owner, tq::AudioProcessor& inner);

    class VideoComponent : public Component
    {
    public:
        explicit VideoComponent (bool = false) {}
        Result load (const File&) { return Result::ok(); }
        void closeVideo() {}
        [[nodiscard]] bool isVideoOpen() const noexcept { return false; }
        void play() {}
        void stop() {}
        [[nodiscard]] bool isPlaying() const noexcept { return false; }
        void setPlayPosition (double) {}
        [[nodiscard]] double getPlayPosition() const noexcept { return 0.0; }
        [[nodiscard]] double getVideoDuration() const noexcept { return 0.0; }
        void setAudioVolume (float) {}
        [[nodiscard]] Rectangle<int> getVideoNativeSize() const noexcept { return {}; }
    };

    //==========================================================================
    // TorqApplication & ScopedTorqInitialiser_GUI
    class TorqApplication
    {
    public:
        virtual ~TorqApplication() = default;
        virtual const String getApplicationName() = 0;
        virtual const String getApplicationVersion() = 0;
        virtual bool moreThanOneInstanceAllowed() { return true; }
        virtual void initialise (const String& commandLine) = 0;
        virtual void shutdown() = 0;
        virtual void systemRequestedQuit() { quit(); }
        virtual void anotherInstanceStarted (const String&) {}

        static void quit() { MessageManager::getInstance()->stopDispatchLoop(); }
        static TorqApplication* getInstance() noexcept { return activeInstance(); }
        static String getCommandLineParameters() { return activeCmdLine(); }

        static int runMain (int argc, char** argv, std::function<std::unique_ptr<TorqApplication>()> factory);

    protected:
        static TorqApplication*& activeInstance() noexcept { static TorqApplication* p = nullptr; return p; }
        static String& activeCmdLine() { static String s; return s; }
    };

    struct ScopedTorqInitialiser_GUI
    {
        ScopedTorqInitialiser_GUI() = default;
        ~ScopedTorqInitialiser_GUI() = default;
    };
}

#define START_TORQ_APPLICATION(AppClass) \
    int main (int argc, char** argv) \
    { \
        return ::torq::TorqApplication::runMain (argc, argv, [] { return std::make_unique<AppClass>(); }); \
    }
