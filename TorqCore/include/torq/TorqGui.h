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
        constexpr MouseCursor (StandardCursorType t = NormalCursor) noexcept : type (t), custom (false) {}
        MouseCursor (const Image&, int, int, float = 1.0f) noexcept : type (NormalCursor), custom (true) {}
        MouseCursor (const ScaledImage&, Point<int>) noexcept : type (NormalCursor), custom (true) {}
        bool operator== (const MouseCursor& o) const noexcept { return type == o.type && custom == o.custom; }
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

        virtual void drawButtonBackground (Graphics&, Button&, const Colour&, bool, bool) {}
        virtual void drawButtonText (Graphics&, TextButton&, bool, bool) {}
        virtual void drawToggleButton (Graphics&, ToggleButton&, bool, bool) {}
        virtual void drawLinearSlider (Graphics&, int, int, int, int, float, float, float, int, Slider&) {}
        virtual void drawRotarySlider (Graphics&, int, int, int, int, float, float, float, Slider&) {}
        virtual void drawComboBox (Graphics&, int, int, bool, int, int, int, int, ComboBox&) {}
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
        virtual void drawScrollbar (Graphics&, ScrollBar&, int, int, int, int, bool, int, int, bool, bool) {}
        virtual void drawTextEditorOutline (Graphics&, int, int, TextEditor&) {}
        virtual void fillTextEditorBackground (Graphics&, int, int, TextEditor&) {}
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
        virtual void setMinimised (bool) {}
        [[nodiscard]] virtual bool isMinimised() const { return false; }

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
            [[nodiscard]] const Display* getDisplayForRect (Rectangle<int>) const noexcept { return getPrimaryDisplay(); }
            [[nodiscard]] const Display* getDisplayForPoint (Point<int>) const noexcept { return getPrimaryDisplay(); }
            [[nodiscard]] Rectangle<int> getTotalBounds (bool) const noexcept { return { 0, 0, 1440, 900 }; }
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
            const auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto area = d ? d->userArea : Rectangle<int> (0, 25, 1440, 875);
            setBounds (area.getX() + (area.getWidth() - w) / 2, area.getY() + (area.getHeight() - h) / 2, w, h);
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

        [[nodiscard]] Point<int> localPointToGlobal (Point<int> pt) const noexcept
        {
            Point<int> p = pt;
            for (const Component* c = this; c != nullptr; c = c->parent)
                p = p + c->bounds.getPosition();
            return p;
        }
        [[nodiscard]] Point<int> getLocalPoint (const Component* source, Point<int> pt) const noexcept
        {
            const auto g = source ? source->localPointToGlobal (pt) : pt;
            const auto me = localPointToGlobal ({ 0, 0 });
            return g - me;
        }
        [[nodiscard]] Point<float> getLocalPoint (const Component* source, Point<float> pt) const noexcept
        {
            const auto srcOrigin = source ? source->localPointToGlobal ({ 0, 0 }).toFloat() : Point<float>();
            const auto myOrigin  = localPointToGlobal ({ 0, 0 }).toFloat();
            return pt + srcOrigin - myOrigin;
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
                    if (c->isVisible())
                        if (auto* hit = c->getComponentAt (x - c->getX(), y - c->getY()))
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
        void setMouseClickGrabsKeyboardFocus (bool) noexcept {}
        void setFocusContainerType (int) noexcept {}
        void setAlwaysOnTop (bool) noexcept {}
        void setMouseCursor (const MouseCursor& c) noexcept { cursor = c; }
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
        void addMouseListener (MouseListener* ml, bool) { if (ml && std::find (mouseListeners.begin(), mouseListeners.end(), ml) == mouseListeners.end()) mouseListeners.push_back (ml); }
        void removeMouseListener (MouseListener* ml) { mouseListeners.erase (std::remove (mouseListeners.begin(), mouseListeners.end(), ml), mouseListeners.end()); }
        void addComponentListener (ComponentListener* cl) { if (cl && std::find (compListeners.begin(), compListeners.end(), cl) == compListeners.end()) compListeners.push_back (cl); }
        void removeComponentListener (ComponentListener* cl) { compListeners.erase (std::remove (compListeners.begin(), compListeners.end(), cl), compListeners.end()); }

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
            for (auto* kl : keyListeners) if (kl->keyPressed (k, this)) return true;
            return false;
        }
        virtual bool keyStateChanged (bool isDown)
        {
            for (auto* kl : keyListeners) if (kl->keyStateChanged (isDown, this)) return true;
            return false;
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
                parent->repaint (area.translated (bounds.getX(), bounds.getY()));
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
            if (bounds.isEmpty() || ! g.clipRegionIntersects (getLocalBounds())) return;
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (getLocalBounds());
            paint (g);
            for (auto* c : children)
            {
                if (! c->isVisible() || c->getBounds().isEmpty()) continue;
                if (! g.clipRegionIntersects (c->getBounds())) continue;
                Graphics::ScopedSaveState cs (g);
                g.setOrigin (c->getX(), c->getY());
                c->paintEntireComponent (g, true);
            }
            paintOverChildren (g);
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
                if (! peer)
                    addToDesktop (ComponentPeer::windowHasTitleBar | ComponentPeer::windowHasCloseButton | ComponentPeer::windowHasDropShadow);
                if (bounds.isEmpty())
                    centreWithSize (420, 180);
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
        [[nodiscard]] bool isActiveWindow() const noexcept { return visible; }
        void setBoundsInset (int) {}

    private:
        String compName, compId, accessibleTitle, accessibleDesc, helpText;
        Rectangle<int> bounds;
        bool visible = false, enabled = true, opaque = false, dirty = true;
        bool interceptsClicks = true, interceptsChildClicks = true, wantsFocus = false;
        bool inModal = false, deleteOnExitModal = false;
        float alpha = 1.0f;
        AffineTransform transform;
        MouseCursor cursor;
        Component* parent = nullptr;
        std::vector<Component*> children;
        LookAndFeel* customLaf = nullptr;
        std::map<int, Colour> compColours;
        std::vector<KeyListener*> keyListeners;
        std::vector<MouseListener*> mouseListeners;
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

    class TooltipWindow : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1001b00, textColourId, outlineColourId };
        explicit TooltipWindow (Component* = nullptr, int = 700) {}
    };

    //==========================================================================
    // Standard Widgets: Label, Button, TextButton, ToggleButton, HyperlinkButton, Slider, ComboBox, TextEditor, ScrollBar, Viewport
    class Label : public Component, public SettableTooltipClient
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
        void setBorderSize (int) {}
        void setEditable (bool editOnSingle, bool editOnDouble = false, bool cancelOnFocusLoss = false)
        {
            editableSingle = editOnSingle; editableDouble = editOnDouble; (void) cancelOnFocusLoss;
        }
        [[nodiscard]] bool isEditable() const noexcept { return editableSingle || editableDouble; }
        [[nodiscard]] bool isBeingEdited() const noexcept { return activeEditor != nullptr; }
        void showEditor();
        void hideEditor (bool discardCurrentEditorContents);
        void attachToComponent (Component*, bool) {}
        void setMinimumHorizontalScale (float) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        [[nodiscard]] TextEditor* getCurrentTextEditor() const noexcept { return activeEditor.get(); }
        std::function<void()> onTextChange;
        std::function<void()> onEditorShow;
        std::function<void()> onEditorHide;

        void paint (Graphics& g) override
        {
            if (isColourSpecified (backgroundColourId)) { g.setColour (findColour (backgroundColourId)); g.fillRect (getLocalBounds()); }
            g.setColour (isColourSpecified (textColourId) ? findColour (textColourId) : Colour (0xffe6e9efu));
            g.setFont (font);
            g.drawText (text, getLocalBounds(), justification);
        }

    private:
        String text;
        Font font { 13.0f };
        Justification justification = Justification::centredLeft;
        bool editableSingle = false, editableDouble = false;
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
        void setTriggeredOnMouseDown (bool) {}
        void triggerClick()
        {
            if (! isEnabled()) return;
            if (clickToggles) toggleState = ! toggleState;
            if (cmdMgr && cmdId != 0) cmdMgr->invokeDirectly (cmdId, true);
            if (onClick) onClick();
            for (auto* l : listeners) l->buttonClicked (this);
            repaint();
        }
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        std::function<void()> onClick;
        std::function<void()> onStateChange;

        void mouseUp (const MouseEvent&) override { if (isEnabled()) triggerClick(); }
        virtual void paintButton (Graphics&, bool, bool) {}
        void paint (Graphics& g) override { paintButton (g, isMouseOver(), isMouseButtonDown()); }

        enum ConnectedEdgeFlags { ConnectedOnLeft = 1, ConnectedOnRight = 2, ConnectedOnTop = 4, ConnectedOnBottom = 8 };

    protected:
        String buttonText;
        bool toggleState = false, clickToggles = false;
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
            if (! getLookAndFeel().isColourSpecified (bgId) && ! isColourSpecified (bgId))
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (bg);
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (Colour (0xff3a404cu));
                g.drawRoundedRectangle (r, 4.0f, 1.0f);
            }
            const int txtId = toggleState ? textColourOnId : textColourOffId;
            g.setColour (isColourSpecified (txtId) || getLookAndFeel().isColourSpecified (txtId) ? findColour (txtId) : Colours::white);
            g.drawText (buttonText, getLocalBounds(), Justification::centred);
        }
    };

    class ToggleButton : public Button
    {
    public:
        enum ColourIds { textColourId = 0x1006501, tickColourId, tickDisabledColourId };
        explicit ToggleButton (const String& text = {}) : Button (text) { setClickingTogglesState (true); }
        void paint (Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float box = jmin (16.0f, b.getHeight() - 4.0f);
            const Rectangle<float> bx (b.getX() + 2.0f, b.getCentreY() - box * 0.5f, box, box);
            g.setColour (toggleState ? Colour (0xffff5c1fu) : Colour (0xff262a32u));
            g.fillRoundedRectangle (bx, 3.0f);
            g.setColour (Colour (0xffe6e9efu));
            g.drawText (buttonText, getLocalBounds().withTrimmedLeft (roundToInt (box) + 8), Justification::centredLeft);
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
        void setTextBoxStyle (TextEntryBoxPosition pos, bool, int, int)
        {
            textPos = pos;
            valueBox.setVisible (textPos != NoTextBox);
            updateText();
        }
        void setTextBoxIsEditable (bool) {}
        void setTextValueSuffix (const String& s) { suffix = s; updateText(); }
        void setNumDecimalPlacesToDisplay (int) {}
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
        void setDoubleClickReturnValue (bool enabled, double val) { hasDefault = enabled; defaultVal = val; }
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
        [[nodiscard]] String getTextFromValue (double v) const { return textFromValueFunction ? textFromValueFunction (v) : (String (v, 2) + suffix); }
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
            if (textPos == TextBoxBelow)      valueBox.setBounds (r.removeFromBottom (jmin (18, r.getHeight() / 3)));
            else if (textPos == TextBoxAbove) valueBox.setBounds (r.removeFromTop (jmin (18, r.getHeight() / 3)));
            else if (textPos == TextBoxLeft)  valueBox.setBounds (r.removeFromLeft (jmin (56, r.getWidth() / 3)));
            else if (textPos == TextBoxRight) valueBox.setBounds (r.removeFromRight (jmin (56, r.getWidth() / 3)));
        }

        void mouseDown (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            dragStartProp = valueToProportionOfLength (value);
            dragStartPos = e.position;
            if (onDragStart) onDragStart();
            for (auto* l : listeners) l->sliderDragStarted (this);
            if (style == LinearHorizontal || style == LinearBar)
            {
                const double w = jmax (1.0, static_cast<double> (getWidth()));
                setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, static_cast<double> (e.position.x) / w)), sendNotificationSync);
            }
            else if (style == LinearVertical || style == LinearBarVertical)
            {
                const double h = jmax (1.0, static_cast<double> (getHeight()));
                setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, 1.0 - static_cast<double> (e.position.y) / h)), sendNotificationSync);
            }
        }

        void mouseDrag (const MouseEvent& e) override
        {
            if (! isEnabled()) return;
            const double fine = e.mods.isShiftDown() ? 0.2 : 1.0;
            if (style == LinearHorizontal || style == LinearBar)
            {
                const double w = jmax (1.0, static_cast<double> (getWidth()));
                setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, static_cast<double> (e.position.x) / w)), sendNotificationSync);
            }
            else if (style == LinearVertical || style == LinearBarVertical)
            {
                const double h = jmax (1.0, static_cast<double> (getHeight()));
                setValue (proportionOfLengthToValue (jlimit (0.0, 1.0, 1.0 - static_cast<double> (e.position.y) / h)), sendNotificationSync);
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
            if (! isEnabled()) return;
            if (onDragEnd) onDragEnd();
            for (auto* l : listeners) l->sliderDragEnded (this);
        }

        void mouseDoubleClick (const MouseEvent&) override
        {
            if (isEnabled() && hasDefault)
                setValue (defaultVal, sendNotificationSync);
        }

        void paint (Graphics& g) override
        {
            auto area = getLocalBounds();
            if (textPos == TextBoxBelow)      area.removeFromBottom (jmin (18, area.getHeight() / 3));
            else if (textPos == TextBoxAbove) area.removeFromTop (jmin (18, area.getHeight() / 3));
            else if (textPos == TextBoxLeft)  area.removeFromLeft (jmin (56, area.getWidth() / 3));
            else if (textPos == TextBoxRight) area.removeFromRight (jmin (56, area.getWidth() / 3));
            const float prop = static_cast<float> (valueToProportionOfLength (value));
            if (style == Rotary || style == RotaryHorizontalDrag || style == RotaryVerticalDrag || style == RotaryHorizontalVerticalDrag)
            {
                getLookAndFeel().drawRotarySlider (g, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                                                   prop, 3.769911f, 8.796459f, *this);
                return;
            }
            const auto r = area.toFloat().reduced (2.0f);
            g.setColour (Colour (0xff262a32u));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (Colour (0xffff5c1fu));
            if (style == LinearVertical || style == LinearBarVertical)
            {
                const float fillH = r.getHeight() * prop;
                g.fillRoundedRectangle ({ r.getX(), r.getBottom() - fillH, r.getWidth(), fillH }, 3.0f);
            }
            else
            {
                g.fillRoundedRectangle ({ r.getX(), r.getY(), r.getWidth() * prop, r.getHeight() }, 3.0f);
            }
        }

    private:
        void initValueBox()
        {
            addChildComponent (valueBox);
            valueBox.setVisible (textPos != NoTextBox);
            updateText();
        }
        Label valueBox;
        SliderStyle style = LinearHorizontal;
        TextEntryBoxPosition textPos = NoTextBox;
        NormalisableRange<double> range { 0.0, 10.0 };
        double value = 0.0, defaultVal = 0.0, dragStartProp = 0.0;
        Point<float> dragStartPos;
        bool hasDefault = false;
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

        explicit ComboBox (const String& name = {}) : Component (name) {}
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
        void setTextWhenNoChoicesAvailable (const String&) {}
        void setJustificationType (Justification) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        [[nodiscard]] PopupMenu* getRootMenu();
        void showPopup();
        void mouseDown (const MouseEvent&) override { if (isEnabled()) showPopup(); }
        std::function<void()> onChange;

        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff262a32u);
            g.setColour (bg);
            g.fillRoundedRectangle (r, 4.0f);
            if (isColourSpecified (outlineColourId) || getLookAndFeel().isColourSpecified (outlineColourId))
            {
                g.setColour (findColour (outlineColourId));
                g.drawRoundedRectangle (r, 4.0f, 1.0f);
            }
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffe6e9efu);
            g.setColour (tc);
            g.drawText (getText(), getLocalBounds().reduced (6, 0), Justification::centredLeft);
        }
    private:
        int selectedId = 0;
        String placeholder, customText;
        bool editable = false;
        std::vector<Listener*> listeners;
        std::shared_ptr<PopupMenu> rootMenu;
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
        class Listener
        {
        public:
            virtual ~Listener() = default;
            virtual void textEditorTextChanged (TextEditor&) {}
            virtual void textEditorReturnKeyPressed (TextEditor&) {}
            virtual void textEditorEscapeKeyPressed (TextEditor&) {}
            virtual void textEditorFocusLost (TextEditor&) {}
        };

        explicit TextEditor (const String& name = {}, torq_wchar passwordChar = 0) : Component (name), passChar (passwordChar) {}
        void setText (const String& t, bool notify = true)
        {
            text = t;
            caretPos = text.length();
            repaint();
            if (notify) { if (onTextChange) onTextChange(); for (auto* l : listeners) l->textEditorTextChanged (*this); }
        }
        [[nodiscard]] const String& getText() const noexcept { return text; }
        [[nodiscard]] bool isEmpty() const noexcept { return text.isEmpty(); }
        void clear() { setText ({}, true); }
        void insertTextAtCaret (const String& t)
        {
            String filtered = allowedChars.isEmpty() ? t : t.retainCharacters (allowedChars);
            if (maxChars > 0)
            {
                const int room = jmax (0, maxChars - text.length());
                if (filtered.length() > room)
                    filtered = filtered.substring (0, room);
            }
            if (filtered.isEmpty()) return;
            setText (text.substring (0, caretPos) + filtered + text.substring (caretPos), true);
        }
        void setCaretPosition (int p) noexcept { caretPos = jlimit (0, text.length(), p); }
        [[nodiscard]] int getCaretPosition() const noexcept { return caretPos; }
        void moveCaretToEnd() noexcept { caretPos = text.length(); }
        void selectAll() {}
        void setMultiLine (bool m, bool = true) noexcept { multiLine = m; }
        void setReturnKeyStartsNewLine (bool b) noexcept { returnNewLine = b; }
        void setTabKeyUsedAsCharacter (bool) noexcept {}
        void setPasswordCharacter (torq_wchar c) noexcept { passChar = c; repaint(); }
        void setSelectAllWhenFocused (bool) noexcept {}
        void setEscapeAndReturnKeysConsumed (bool b) noexcept { escapeAndReturnConsumed = b; }
        void setReadOnly (bool r) noexcept { readOnly = r; }
        [[nodiscard]] bool isReadOnly() const noexcept { return readOnly; }
        void setScrollbarsShown (bool) {}
        void setCaretVisible (bool) {}
        void setPopupMenuEnabled (bool) {}
        void setInputRestrictions (int maxLen, const String& allowed = {}) { maxChars = maxLen; allowedChars = allowed; }
        void setFont (const Font& f) { font = f; repaint(); }
        void applyFontToAllText (const Font& f, bool = true) { setFont (f); }
        void applyColourToAllText (Colour c, bool = true) { setColour (textColourId, c); }
        void setTextToShowWhenEmpty (const String& s, Colour) { placeholder = s; repaint(); }
        void setJustification (Justification j) { just = j; }
        void setIndents (int, int) {}
        void setBorder (int) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }

        std::function<void()> onTextChange;
        std::function<void()> onReturnKey;
        std::function<void()> onEscapeKey;
        std::function<void()> onFocusLost;

        bool keyPressed (const KeyPress& k) override
        {
            if (readOnly) return false;
            if (k.isKeyCode (KeyPress::returnKey))
            {
                if (multiLine && returnNewLine) { insertTextAtCaret ("\n"); return true; }
                if (onReturnKey) onReturnKey();
                for (auto* l : listeners) l->textEditorReturnKeyPressed (*this);
                return escapeAndReturnConsumed;
            }
            if (k.isKeyCode (KeyPress::escapeKey))
            {
                if (onEscapeKey) onEscapeKey();
                for (auto* l : listeners) l->textEditorEscapeKeyPressed (*this);
                return escapeAndReturnConsumed;
            }
            if (k.isKeyCode (KeyPress::backspaceKey) && caretPos > 0)
            {
                setText (text.substring (0, caretPos - 1) + text.substring (caretPos), true);
                return true;
            }
            if (const auto ch = k.getTextCharacter(); ch >= 32)
            {
                if (allowedChars.isNotEmpty() && ! allowedChars.containsChar (ch))
                    return false;
                if (maxChars <= 0 || text.length() < maxChars)
                    insertTextAtCaret (String::charToString (ch));
                return true;
            }
            return Component::keyPressed (k);
        }

        void paint (Graphics& g) override
        {
            const Colour bg = isColourSpecified (backgroundColourId) || getLookAndFeel().isColourSpecified (backgroundColourId)
                                  ? findColour (backgroundColourId) : Colour (0xff1c1f25u);
            g.setColour (bg);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
            const Colour tc = isColourSpecified (textColourId) || getLookAndFeel().isColourSpecified (textColourId)
                                  ? findColour (textColourId) : Colour (0xffe6e9efu);
            g.setColour (text.isEmpty() ? Colour (0xff9aa3b2u) : tc);
            g.setFont (font);
            g.drawText (text.isEmpty() ? placeholder : text, getLocalBounds().reduced (6, 2), just);
        }

    private:
        String text, placeholder, allowedChars;
        torq_wchar passChar = 0;
        int caretPos = 0, maxChars = 0;
        bool multiLine = false, returnNewLine = false, readOnly = false, escapeAndReturnConsumed = true;
        Font font { 13.0f };
        Justification just = Justification::centredLeft;
        std::vector<Listener*> listeners;
    };

    inline void Label::showEditor()
    {
        if (activeEditor != nullptr) return;
        activeEditor = std::make_shared<TextEditor> (getName());
        activeEditor->setText (text, false);
        activeEditor->setBounds (getLocalBounds());
        addAndMakeVisible (activeEditor.get());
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
    }

    class ScrollBar : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000300, thumbColourId, trackColourId };
        class Listener { public: virtual ~Listener() = default; virtual void scrollBarMoved (ScrollBar*, double newStart) = 0; };

        explicit ScrollBar (bool isVert = true) : vertical (isVert) {}
        void setRangeLimits (double lo, double hi, NotificationType = sendNotificationAsync) { minV = lo; maxV = hi; }
        void setCurrentRange (double start, double size, NotificationType n = sendNotificationAsync)
        {
            curStart = jlimit (minV, jmax (minV, maxV - size), start);
            curSize = size;
            repaint();
            if (n != dontSendNotification) for (auto* l : listeners) l->scrollBarMoved (this, curStart);
        }
        void setCurrentRangeStart (double start, NotificationType n = sendNotificationAsync) { setCurrentRange (start, curSize, n); }
        [[nodiscard]] double getCurrentRangeStart() const noexcept { return curStart; }
        [[nodiscard]] double getCurrentRangeSize() const noexcept  { return curSize; }
        [[nodiscard]] double getMinimumRangeLimit() const noexcept { return minV; }
        [[nodiscard]] double getMaximumRangeLimit() const noexcept { return maxV; }
        [[nodiscard]] bool isVertical() const noexcept { return vertical; }
        void setAutoHide (bool) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        void paint (Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            if (bounds.isEmpty()) return;
            if (isColourSpecified (trackColourId) || getLookAndFeel().isColourSpecified (trackColourId))
            {
                const Colour track = findColour (trackColourId);
                if (! track.isTransparent()) { g.setColour (track); g.fillRect (bounds); }
            }
            const double span = jmax (1.0e-9, maxV - minV);
            const double startFrac = jlimit (0.0, 1.0, (curStart - minV) / span);
            const double sizeFrac  = jlimit (0.05, 1.0, curSize / span);
            const Colour thumb = isColourSpecified (thumbColourId) || getLookAndFeel().isColourSpecified (thumbColourId)
                                     ? findColour (thumbColourId) : Colour (0xff666e7au);
            g.setColour (thumb);
            if (vertical)
            {
                const int ty = roundToInt (static_cast<double> (bounds.getHeight()) * startFrac);
                const int th = jmax (8, roundToInt (static_cast<double> (bounds.getHeight()) * sizeFrac));
                g.fillRect (bounds.getX(), bounds.getY() + ty, bounds.getWidth(), th);
            }
            else
            {
                const int tx = roundToInt (static_cast<double> (bounds.getWidth()) * startFrac);
                const int tw = jmax (8, roundToInt (static_cast<double> (bounds.getWidth()) * sizeFrac));
                g.fillRect (bounds.getX() + tx, bounds.getY(), tw, bounds.getHeight());
            }
        }
    private:
        bool vertical = true;
        double minV = 0.0, maxV = 1.0, curStart = 0.0, curSize = 1.0;
        std::vector<Listener*> listeners;
    };

    class Viewport : public Component
    {
    public:
        explicit Viewport (const String& name = {}) : Component (name) {}
        void setViewedComponent (Component* c, bool deleteWhenRemoved = true)
        {
            if (viewed && ownsViewed) delete viewed;
            viewed = c; ownsViewed = deleteWhenRemoved;
            if (viewed) addAndMakeVisible (viewed);
        }
        [[nodiscard]] Component* getViewedComponent() const noexcept { return viewed; }
        void setScrollBarsShown (bool, bool, bool = false, bool = false) {}
        void setScrollBarThickness (int t) noexcept { sbThick = t; }
        void setSingleStepSizes (int, int) noexcept {}
        [[nodiscard]] int getScrollBarThickness() const noexcept { return sbThick; }
        void setViewPosition (int x, int y) { viewX = jmax (0, x); viewY = jmax (0, y); if (viewed) viewed->setTopLeftPosition (-viewX, -viewY); }
        void setViewPosition (Point<int> p) { setViewPosition (p.x, p.y); }
        [[nodiscard]] Point<int> getViewPosition() const noexcept { return { viewX, viewY }; }
        [[nodiscard]] int getViewPositionX() const noexcept { return viewX; }
        [[nodiscard]] int getViewPositionY() const noexcept { return viewY; }
        [[nodiscard]] int getMaximumVisibleWidth() const noexcept  { return jmax (0, getWidth() - sbThick); }
        [[nodiscard]] int getMaximumVisibleHeight() const noexcept { return jmax (0, getHeight() - sbThick); }
        [[nodiscard]] ScrollBar& getVerticalScrollBar() noexcept   { return vBar; }
        [[nodiscard]] ScrollBar& getHorizontalScrollBar() noexcept { return hBar; }
        [[nodiscard]] bool isVerticalScrollBarShown() const noexcept { return viewed != nullptr && viewed->getHeight() > getHeight(); }
        ~Viewport() override { if (viewed && ownsViewed) { removeChildComponent (viewed); delete viewed; } }
    private:
        Component* viewed = nullptr;
        bool ownsViewed = false;
        int viewX = 0, viewY = 0, sbThick = 10;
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
        virtual void deleteKeyPressed (int) {}
        virtual void returnKeyPressed (int) {}
        virtual var getDragSourceDescription (const SparseSet<int>&) { return {}; }
    };

    class ListBox : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1002800, outlineColourId, textColourId };
        explicit ListBox (const String& name = {}, ListBoxModel* m = nullptr) : Component (name), model (m) {}
        void setModel (ListBoxModel* m) { model = m; updateContent(); }
        [[nodiscard]] ListBoxModel* getModel() const noexcept { return model; }
        void setRowHeight (int h) noexcept { rowHeight = jmax (1, h); repaint(); }
        [[nodiscard]] int getRowHeight() const noexcept { return rowHeight; }
        void setMultipleSelectionEnabled (bool b) noexcept { multiSelect = b; }
        void setRowSelectedOnMouseDown (bool) noexcept {}
        [[nodiscard]] int getVisibleRowWidth() const noexcept { return getWidth(); }
        void setOutlineThickness (int) {}
        void updateContent() { repaint(); }
        void selectRow (int row, bool dontScroll = false, bool deselectOthers = true)
        {
            (void) dontScroll;
            if (deselectOthers) selected.clear();
            if (row >= 0) selected.addRange ({ row, row + 1 });
            if (model) model->selectedRowsChanged (row);
            repaint();
        }
        void deselectAllRows() { selected.clear(); if (model) model->selectedRowsChanged (-1); repaint(); }
        void setSelectedRows (const SparseSet<int>& s, NotificationType n = sendNotification)
        {
            selected = s;
            if (n != dontSendNotification && model) model->selectedRowsChanged (getSelectedRow());
            repaint();
        }
        [[nodiscard]] int getSelectedRow (int index = 0) const noexcept { return index < selected.size() ? selected[index] : -1; }
        [[nodiscard]] int getNumSelectedRows() const noexcept { return selected.size(); }
        [[nodiscard]] SparseSet<int> getSelectedRows() const { return selected; }
        [[nodiscard]] bool isRowSelected (int r) const noexcept { return selected.contains (r); }
        void scrollToEnsureRowIsOnscreen (int) {}
        [[nodiscard]] Rectangle<int> getRowPosition (int row, bool) const noexcept { return { 0, row * rowHeight, getWidth(), rowHeight }; }
        [[nodiscard]] int getRowContainingPosition (int, int y) const noexcept { return y >= 0 ? y / rowHeight : -1; }
        [[nodiscard]] Viewport* getViewport() noexcept { return &vp; }
        [[nodiscard]] ScrollBar& getVerticalScrollBar() noexcept { return vp.getVerticalScrollBar(); }

        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff181b20u));
            if (! model) return;
            const int n = model->getNumRows();
            for (int i = 0; i < n; ++i)
            {
                const int y = i * rowHeight;
                if (y > getHeight()) break;
                Graphics::ScopedSaveState ss (g);
                g.setOrigin (0, y);
                model->paintListBoxItem (i, g, getWidth(), rowHeight, isRowSelected (i));
            }
        }

    protected:
        ListBoxModel* model = nullptr;
        int rowHeight = 22;
        bool multiSelect = false;
        SparseSet<int> selected;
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
        }
        void removeAllColumns() { cols.clear(); }
        void setColumnWidth (int colId, int w) { for (auto& c : cols) if (c.id == colId) c.width = w; }
        [[nodiscard]] int getColumnWidth (int colId) const noexcept { for (const auto& c : cols) if (c.id == colId) return c.width; return 0; }
        [[nodiscard]] int getNumColumns (bool = false) const noexcept { return static_cast<int> (cols.size()); }
        [[nodiscard]] int getColumnIdOfIndex (int idx, bool = false) const noexcept { return isPositiveAndBelow (idx, getNumColumns()) ? cols[static_cast<size_t> (idx)].id : 0; }
        void setSortColumnId (int colId, bool forwards) { sortColId = colId; sortFwd = forwards; if (onSortChanged) onSortChanged (colId, forwards); }
        [[nodiscard]] int getSortColumnId() const noexcept { return sortColId; }
        [[nodiscard]] bool isSortedForwards() const noexcept { return sortFwd; }
        void setStretchToFitActive (bool) {}
        void setPopupMenuActive (bool) {}
        void resizeAllColumnsToFit (int totalW)
        {
            if (cols.empty()) return;
            const int w = jmax (20, totalW / static_cast<int> (cols.size()));
            for (auto& c : cols) c.width = w;
        }
        std::function<void (int, bool)> onSortChanged;
    private:
        std::vector<Column> cols;
        int sortColId = 0;
        bool sortFwd = true;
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
        virtual void deleteKeyPressed (int) {}
        virtual void returnKeyPressed (int) {}
        virtual var getDragSourceDescription (const SparseSet<int>&) { return {}; }
    };

    class TableListBox : public ListBox, private ListBoxModel
    {
    public:
        explicit TableListBox (const String& name = {}, TableListBoxModel* m = nullptr)
            : ListBox (name, this), tableModel (m)
        {
            header.onSortChanged = [this] (int col, bool fwd) { if (tableModel) tableModel->sortOrderChanged (col, fwd); };
        }
        void setModel (TableListBoxModel* m) { tableModel = m; updateContent(); }
        [[nodiscard]] TableListBoxModel* getModel() const noexcept { return tableModel; }
        [[nodiscard]] TableHeaderComponent& getHeader() noexcept { return header; }
        void setHeaderHeight (int h) noexcept { headerHeight = h; }
        [[nodiscard]] int getHeaderHeight() const noexcept { return headerHeight; }
        void autoSizeAllColumns() { header.resizeAllColumnsToFit (getWidth()); }
        [[nodiscard]] Rectangle<int> getCellPosition (int colId, int rowNumber, bool relativeToComponentTopLeft) const noexcept
        {
            (void) relativeToComponentTopLeft;
            int x = 0;
            for (int ci = 0; ci < header.getNumColumns(); ++ci)
            {
                const int id = header.getColumnIdOfIndex (ci);
                const int w = header.getColumnWidth (id);
                if (id == colId) return { x, headerHeight + rowNumber * rowHeight, w, rowHeight };
                x += w;
            }
            return { 0, headerHeight + rowNumber * rowHeight, 0, rowHeight };
        }
    private:
        int getNumRows() override { return tableModel ? tableModel->getNumRows() : 0; }
        void paintListBoxItem (int row, Graphics& g, int w, int h, bool sel) override
        {
            if (! tableModel) return;
            tableModel->paintRowBackground (g, row, w, h, sel);
            int x = 0;
            for (int ci = 0; ci < header.getNumColumns(); ++ci)
            {
                const int colId = header.getColumnIdOfIndex (ci);
                const int cw = header.getColumnWidth (colId);
                Graphics::ScopedSaveState ss (g);
                g.setOrigin (x, 0);
                tableModel->paintCell (g, row, colId, cw, h, sel);
                x += cw;
            }
        }
        void selectedRowsChanged (int last) override { if (tableModel) tableModel->selectedRowsChanged (last); }
        void deleteKeyPressed (int last) override { if (tableModel) tableModel->deleteKeyPressed (last); }
        void returnKeyPressed (int last) override { if (tableModel) tableModel->returnKeyPressed (last); }

        TableListBoxModel* tableModel = nullptr;
        TableHeaderComponent header;
        int headerHeight = 24;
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
        virtual ~DragAndDropContainer() = default;
        void startDragging (const var&, Component*, const ScaledImage& = {}, bool = false, const Point<int>* = nullptr, const MouseInputSource* = nullptr) {}
        [[nodiscard]] bool isDragAndDropActive() const noexcept { return false; }
        virtual void dragOperationStarted (const DragAndDropTarget::SourceDetails&) {}
        virtual void dragOperationEnded (const DragAndDropTarget::SourceDetails&) {}
        virtual bool shouldDropFilesWhenDraggedExternally (const DragAndDropTarget::SourceDetails&, StringArray&, bool&) { return false; }
        static bool performExternalDragDropOfFiles (const StringArray&, bool, Component* = nullptr, std::function<void()> = {}) { return false; }
        static DragAndDropContainer* findParentDragContainerFor (Component* c)
        {
            for (Component* p = c; p != nullptr; p = p->getParentComponent())
                if (auto* d = dynamic_cast<DragAndDropContainer*> (p)) return d;
            return nullptr;
        }
    };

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
            item->ownerView = ownerView;
            if (idx < 0) subItems.add (item);
            else subItems.insert (idx, item);
        }
        void clearSubItems() { subItems.clear(); }
        [[nodiscard]] int getNumSubItems() const noexcept { return subItems.size(); }
        [[nodiscard]] TreeViewItem* getSubItem (int i) const noexcept { return subItems[i]; }
        [[nodiscard]] TreeViewItem* getParentItem() const noexcept { return parentItem; }
        [[nodiscard]] TreeView* getOwnerView() const noexcept { return ownerView; }
        void setOpen (bool shouldBeOpen) { if (open != shouldBeOpen) { open = shouldBeOpen; itemOpennessChanged (open); } }
        [[nodiscard]] bool isOpen() const noexcept { return open; }
        void setSelected (bool sel, bool, NotificationType = sendNotification) { if (selected != sel) { selected = sel; itemSelectionChanged (sel); } }
        [[nodiscard]] bool isSelected() const noexcept { return selected; }
        virtual bool isInterestedInDragSource (const DragAndDropTarget::SourceDetails&) { return false; }
        virtual void itemDropped (const DragAndDropTarget::SourceDetails&, int) {}
        virtual bool isInterestedInFileDrag (const StringArray&) { return false; }
        virtual void filesDropped (const StringArray&, int) {}
        void repaintItem() {}
        void treeHasChanged() {}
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
        OwnedArray<TreeViewItem> subItems;
        TreeViewItem* parentItem = nullptr;
        TreeView* ownerView = nullptr;
        bool open = false, selected = false;
    };

    class TreeView : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1000500, linesColourId, dragAndDropIndicatorColourId, selectedItemBackgroundColourId, oddItemsColourId, evenItemsColourId };
        explicit TreeView (const String& name = {}) : Component (name) {}
        void setRootItem (TreeViewItem* r) { root = r; if (root) root->setOwnerView (this); repaint(); }
        [[nodiscard]] TreeViewItem* getRootItem() const noexcept { return root; }
        void setRootItemVisible (bool v) noexcept { rootVisible = v; repaint(); }
        void setDefaultOpenness (bool o) noexcept { defaultOpen = o; }
        void setIndentSize (int s) noexcept { indent = s; }
        void setMultiSelectEnabled (bool) {}
        void clearSelectedItems()
        {
            std::vector<TreeViewItem*> sel;
            collectSelected (root, sel);
            for (auto* it : sel) it->setSelected (false, false);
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
        void scrollToKeepItemVisible (TreeViewItem*) {}
        [[nodiscard]] std::unique_ptr<XmlElement> getOpennessState (bool alsoIncludeScrollPosition = true) const
        {
            return root ? root->getOpennessState (alsoIncludeScrollPosition) : std::make_unique<XmlElement> ("CLOSED");
        }
        void restoreOpennessState (const XmlElement& xml, bool = true)
        {
            if (root) root->restoreOpennessState (xml);
        }
    private:
        static void collectSelected (TreeViewItem* item, std::vector<TreeViewItem*>& out) noexcept
        {
            if (! item) return;
            if (item->isSelected()) out.push_back (item);
            for (int i = 0; i < item->getNumSubItems(); ++i)
                collectSelected (item->getSubItem (i), out);
        }
        TreeViewItem* root = nullptr;
        bool rootVisible = true, defaultOpen = true;
        int indent = 16;
        Viewport vp;
    };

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
        }
        void setCurrentTabIndex (int idx, bool = true)
        {
            if (! isPositiveAndBelow (idx, static_cast<int> (tabs.size()))) return;
            currentIdx = idx;
            for (size_t i = 0; i < tabs.size(); ++i)
                if (tabs[i].content) tabs[i].content->setVisible (static_cast<int> (i) == currentIdx);
            resized();
            currentTabChanged (currentIdx, tabs[static_cast<size_t> (currentIdx)].name);
        }
        [[nodiscard]] int getCurrentTabIndex() const noexcept { return currentIdx; }
        [[nodiscard]] int getNumTabs() const noexcept { return static_cast<int> (tabs.size()); }
        [[nodiscard]] Component* getCurrentContentComponent() const noexcept { return isPositiveAndBelow (currentIdx, getNumTabs()) ? tabs[static_cast<size_t> (currentIdx)].content : nullptr; }
        void setTabBarDepth (int d) noexcept { barDepth = d; resized(); }
        void setOutline (int) {}
        void setIndent (int) {}
        [[nodiscard]] TabbedButtonBar& getTabbedButtonBar() noexcept { return bar; }
        virtual void currentTabChanged (int, const String&) {}
        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromTop (barDepth);
            for (auto& t : tabs) if (t.content) t.content->setBounds (r);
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
            g.setColour (Colour (0xff3a404cu));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f, 8.0f), 4.0f, 1.0f);
            g.setColour (Colour (0xffe6e9efu));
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
            [[nodiscard]] Options withTargetComponent (Component* c) const { auto o = *this; o.targetComp = c; return o; }
            [[nodiscard]] Options withTargetComponent (Component& c) const { return withTargetComponent (&c); }
            [[nodiscard]] Options withTargetScreenArea (Rectangle<int> r) const { auto o = *this; o.targetArea = r; return o; }
            [[nodiscard]] Options withMousePosition() const { return *this; }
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
                if (auto* info = mgr->getCommandForID (id))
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
        static void dismissAllActiveMenus() {}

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
        SafePointer<ComboBox> safe (this);
        rootMenu->showMenuAsync (PopupMenu::Options().withTargetComponent (this), [safe] (int chosenId)
        {
            if (safe != nullptr && chosenId != 0)
                safe->setSelectedId (chosenId, sendNotificationSync);
        });
    }

    class MenuBarModel
    {
    public:
        virtual ~MenuBarModel() = default;
        virtual StringArray getMenuBarNames() = 0;
        virtual PopupMenu getMenuForIndex (int topLevelMenuIndex, const String& menuName) = 0;
        virtual void menuItemSelected (int menuItemID, int topLevelMenuIndex) = 0;
        void setApplicationCommandManagerToWatch (ApplicationCommandManager* m) { watchedMgr = m; }
        [[nodiscard]] ApplicationCommandManager* getWatchedCommandManager() const noexcept { return watchedMgr; }
        void menuItemsChanged();
        static void setMacMainMenu (MenuBarModel* model, const PopupMenu* extraAppleMenuItems = nullptr, const String& recentItemsName = {});
    private:
        ApplicationCommandManager* watchedMgr = nullptr;
    };

    class ProgressBar : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1001900, foregroundColourId };
        explicit ProgressBar (double& p) : progress (p) {}
        void setPercentageDisplay (bool) {}
        void setTextToDisplay (const String& t) { text = t; repaint(); }
        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (Colour (0xff1c1f25u));
            g.fillRoundedRectangle (r, 3.0f);
            const float f = static_cast<float> (jlimit (0.0, 1.0, progress));
            g.setColour (Colour (0xffff5c1fu));
            g.fillRoundedRectangle ({ r.getX(), r.getY(), r.getWidth() * f, r.getHeight() }, 3.0f);
        }
    private:
        double& progress;
        String text;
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

        void launchAsync (int flags, std::function<void (const FileChooser&)> callback, FilePreviewComponent* = nullptr);
        [[nodiscard]] File getResult() const { return results.empty() ? File() : results.front(); }
        [[nodiscard]] Array<File> getResults() const { Array<File> a; for (const auto& f : results) a.add (f); return a; }

    private:
        String dialogTitle;
        File initialFile;
        String filePatterns;
        std::vector<File> results;
    };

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
        AlertWindow (const String& title, const String& msg, MessageBoxIconType = MessageBoxIconType::NoIcon, Component* = nullptr)
            : Component (title), windowTitle (title), message (msg) {}

        void setMessage (const String& msg) { message = msg; repaint(); }
        void addButton (const String& name, int returnVal, const KeyPress& = {}, const KeyPress& = {})
        {
            auto b = std::make_unique<TextButton> (name);
            b->onClick = [this, returnVal] { exitModalState (returnVal); };
            addAndMakeVisible (b.get());
            buttons.push_back ({ name, returnVal, std::move (b) });
            resized();
        }
        [[nodiscard]] TextButton* getButton (const String& name) const noexcept
        {
            for (const auto& b : buttons) if (b.name == name) return b.widget.get();
            return nullptr;
        }
        void addTextEditor (const String& name, const String& initialContents, const String& = {}, bool = false)
        {
            auto ed = std::make_unique<TextEditor> (name);
            ed->setText (initialContents, false);
            addAndMakeVisible (ed.get());
            editors[name.toStdString()] = std::move (ed);
            resized();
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
        void addComboBox (const String& name, const StringArray& items, const String& = {})
        {
            auto cb = std::make_unique<ComboBox> (name);
            cb->addItemList (items, 1);
            if (! items.isEmpty()) cb->setSelectedItemIndex (0, dontSendNotification);
            addAndMakeVisible (cb.get());
            combos[name.toStdString()] = std::move (cb);
            resized();
        }
        [[nodiscard]] ComboBox* getComboBoxComponent (const String& name) const
        {
            auto it = combos.find (name.toStdString());
            return it != combos.end() ? it->second.get() : nullptr;
        }
        void addTextBlock (const String&) {}
        void addCustomComponent (Component* c) { if (c) addAndMakeVisible (c); }

        void resized() override
        {
            auto area = getLocalBounds().reduced (16);
            area.removeFromTop (64);
            for (auto& [k, ed] : editors)
                ed->setBounds (area.removeFromTop (28).reduced (0, 2));
            for (auto& [k, cb] : combos)
                cb->setBounds (area.removeFromTop (28).reduced (0, 2));
            if (! buttons.empty())
            {
                auto row = getLocalBounds().reduced (16).removeFromBottom (30);
                const int bw = jmin (110, (row.getWidth() - 8 * static_cast<int> (buttons.size() - 1)) / static_cast<int> (buttons.size()));
                for (int i = static_cast<int> (buttons.size()) - 1; i >= 0; --i)
                {
                    buttons[static_cast<size_t> (i)].widget->setBounds (row.removeFromRight (bw));
                    row.removeFromRight (8);
                }
            }
        }

        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff1c1f25u));
            g.setColour (Colour (0xffe6e9efu));
            g.setFont (Font (15.0f).boldened());
            g.drawText (windowTitle, getLocalBounds().reduced (16, 12).removeFromTop (22), Justification::centredLeft);
            g.setFont (Font (13.0f));
            g.setColour (Colour (0xffb8c0ccu));
            g.drawText (message, getLocalBounds().reduced (16, 40).removeFromTop (44), Justification::topLeft);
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
        struct ButtonEntry { String name; int ret = 0; std::unique_ptr<TextButton> widget; };
        String windowTitle, message;
        std::vector<ButtonEntry> buttons;
        std::map<std::string, std::unique_ptr<TextEditor>> editors;
        std::map<std::string, std::unique_ptr<ComboBox>> combos;
    };

    class CallOutBox : public Component
    {
    public:
        static CallOutBox& launchAsynchronously (std::unique_ptr<Component> content, Rectangle<int>, Component*)
        {
            static CallOutBox box;
            box.hosted = std::move (content);
            return box;
        }
        void dismiss() { hosted.reset(); }
    private:
        std::unique_ptr<Component> hosted;
    };

    //==========================================================================
    // ResizableWindow, DocumentWindow, DialogWindow, ThreadWithProgressWindow
    struct ComponentBoundsConstrainer
    {
        void setFixedAspectRatio (double r) noexcept { fixedAspect = r; }
        void setSizeLimits (int, int, int, int) noexcept {}
        void setMinimumSize (int, int) noexcept {}
        void setMaximumSize (int, int) noexcept {}
        double fixedAspect = 0.0;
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
        void setResizeLimits (int, int, int, int) {}
        void setFullScreen (bool b) noexcept { fullScreen = b; }
        [[nodiscard]] bool isFullScreen() const noexcept { return fullScreen; }
        void setMinimised (bool b) noexcept { minimised = b; if (auto* p = getPeer()) p->setMinimised (b); }
        [[nodiscard]] bool isMinimised() const noexcept { return getPeer() ? getPeer()->isMinimised() : minimised; }
        [[nodiscard]] String getWindowStateAsString() const { return getBounds().toString(); }
        bool restoreWindowStateFromString (const String& s)
        {
            const auto r = Rectangle<int>::fromString (s);
            if (r.isEmpty()) return false;
            setBounds (r);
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
        void setMenuBar (MenuBarModel*, int = 0) {}
        void setTitleBarHeight (int) {}
        virtual void closeButtonPressed() { setVisible (false); }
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
                w->centreWithSize (dw, dh);
                w->setVisible (true);
                w->toFront (true);
                return w;
            }
        };
        DialogWindow (const String& name, Colour bg, bool escapeCloses, bool addToDesk = true)
            : DocumentWindow (name, bg, closeButton, addToDesk) { (void) escapeCloses; }
    };

    class ThreadWithProgressWindow : public Thread
    {
    public:
        ThreadWithProgressWindow (const String& windowTitle, bool hasProgressBar, bool hasCancelButton,
                                  int timeOutMs = 10000, const String& cancelText = "Cancel", Component* = nullptr)
            : Thread (windowTitle), title (windowTitle) { (void) hasProgressBar; (void) hasCancelButton; (void) timeOutMs; (void) cancelText; }
        void setProgress (double p) noexcept { progress.store (p); }
        void setStatusMessage (const String& s) { status = s; }
        bool runThread (int = 0)
        {
            run();
            threadComplete (! threadShouldExit());
            return ! threadShouldExit();
        }
        void launchThread (int = 0) { runThread(); }
        virtual void threadComplete (bool) {}
    private:
        String title, status;
        std::atomic<double> progress { 0.0 };
    };

    //==========================================================================
    // MidiKeyboardComponent, AudioDeviceSelectorComponent, PluginListComponent, Editors, RecentlyOpenedFilesList, NSViewComponent, VideoComponent

    class MidiKeyboardComponent : public Component
    {
    public:
        enum Orientation { horizontalKeyboard = 0, verticalKeyboardFacingLeft, verticalKeyboardFacingRight };
        enum ColourIds { whiteNoteColourId = 0x1005000, blackNoteColourId, keySeparatorLineColourId, mouseOverKeyOverlayColourId, keyDownOverlayColourId, textLabelColourId, upDownButtonBackgroundColourId, upDownButtonArrowColourId, shadowColourId };

        MidiKeyboardComponent (MidiKeyboardState& s, Orientation o) : state (s), orient (o) {}
        void setKeyWidth (float w) noexcept { keyWidth = w; repaint(); }
        [[nodiscard]] float getKeyWidth() const noexcept { return keyWidth; }
        void setAvailableRange (int lo, int hi) noexcept { lowNote = lo; highNote = hi; repaint(); }
        void setLowestVisibleKey (int note) noexcept { lowestVisible = note; repaint(); }
        [[nodiscard]] int getLowestVisibleKey() const noexcept { return lowestVisible; }
        void setMidiChannel (int ch) noexcept { midiCh = ch; }
        void setKeyPressBaseOctave (int) {}
        void setScrollButtonsVisible (bool) {}
        void setOctaveForMiddleC (int) {}
        void clearKeyMappings() {}
        void setVelocity (float, bool) {}
        [[nodiscard]] int getNoteAtPosition (Point<float> p) const noexcept
        {
            return jlimit (lowNote, highNote, lowestVisible + static_cast<int> (p.x / jmax (4.0f, keyWidth)));
        }
        [[nodiscard]] Rectangle<float> getRectangleForKey (int noteNumber) const noexcept
        {
            const float x = static_cast<float> (noteNumber - lowestVisible) * keyWidth;
            return { x, 0.0f, keyWidth, static_cast<float> (getHeight()) };
        }
        void paint (Graphics& g) override
        {
            (void) state; (void) orient;
            g.fillAll (Colour (0xff14161au));
            const int numWhite = jmax (1, static_cast<int> (static_cast<float> (getWidth()) / jmax (8.0f, keyWidth)));
            for (int i = 0; i < numWhite; ++i)
            {
                const Rectangle<float> kr (static_cast<float> (i) * keyWidth, 0.0f, keyWidth - 1.0f, static_cast<float> (getHeight()));
                g.setColour (Colour (0xffe6e9efu));
                g.fillRect (kr);
            }
        }
    private:
        MidiKeyboardState& state;
        Orientation orient = horizontalKeyboard;
        float keyWidth = 16.0f;
        int lowNote = 0, highNote = 127, lowestVisible = 36, midiCh = 1;
    };

    class AudioDeviceSelectorComponent : public Component
    {
    public:
        AudioDeviceSelectorComponent (AudioDeviceManager& mgr, int, int, int, int, bool, bool, bool, bool) : manager (mgr) {}
        void paint (Graphics& g) override
        {
            (void) manager;
            g.fillAll (Colour (0xff181b20u));
            g.setColour (Colour (0xffe6e9efu));
            g.drawText ("Audio Device Settings", getLocalBounds().reduced (12), Justification::topLeft);
        }
    private:
        AudioDeviceManager& manager;
    };

    class PluginListComponent : public Component
    {
    public:
        PluginListComponent (AudioPluginFormatManager& fm, KnownPluginList& list, const File&, PropertiesFile*, bool = true)
            : formats (fm), plugins (list) {}
        [[nodiscard]] TextButton& getOptionsButton() noexcept { return optionsButton; }
        void removeSelectedPlugins() {}
        void paint (Graphics& g) override
        {
            (void) formats;
            g.fillAll (Colour (0xff181b20u));
            g.setColour (Colour (0xffe6e9efu));
            g.drawText ("Plug-Ins (" + String (plugins.getNumTypes()) + ")", getLocalBounds().reduced (12), Justification::topLeft);
        }
    private:
        AudioPluginFormatManager& formats;
        KnownPluginList& plugins;
        TextButton optionsButton { "Options..." };
    };

    class AudioProcessorEditor : public Component
    {
    public:
        explicit AudioProcessorEditor (AudioProcessor& p) : processor (p) {}
        explicit AudioProcessorEditor (AudioProcessor* p) : processor (*p) {}
        [[nodiscard]] AudioProcessor* getAudioProcessor() const noexcept { return &processor; }
        void setResizable (bool allowHostResize, bool) noexcept { resizableFlag = allowHostResize; }
        [[nodiscard]] bool isResizable() const noexcept { return resizableFlag; }
        void setResizeLimits (int, int, int, int) {}
        [[nodiscard]] ComponentBoundsConstrainer* getConstrainer() noexcept { return &constrainer; }
        AudioProcessor& processor;
    private:
        bool resizableFlag = false;
        ComponentBoundsConstrainer constrainer;
    };

    class GenericAudioProcessorEditor : public AudioProcessorEditor
    {
    public:
        explicit GenericAudioProcessorEditor (AudioProcessor& p) : AudioProcessorEditor (p)
        {
            const auto& params = p.getParameters();
            setSize (400, jmax (80, params.size() * 28 + 16));
        }
        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff181b20u));
            g.setColour (Colour (0xffe6e9efu));
            g.drawText (processor.getName(), getLocalBounds().reduced (8), Justification::topLeft);
        }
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
        void setView (void* nsView) noexcept { viewHandle = nsView; }
        [[nodiscard]] void* getView() const noexcept { return viewHandle; }
        void resizeToFitView() {}
    private:
        void* viewHandle = nullptr;
    };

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
