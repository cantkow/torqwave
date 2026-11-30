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
        constexpr MouseCursor (StandardCursorType t = NormalCursor) noexcept : type (t) {}
        bool operator== (const MouseCursor& o) const noexcept { return type == o.type; }
        bool operator!= (const MouseCursor& o) const noexcept { return type != o.type; }
    };

    class MouseInputSource
    {
    public:
        enum InputSourceType { mouse = 0, touch, pen };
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
        Time mouseDownTime;
        int numberOfClicks = 1;
        int x = 0;
        int y = 0;

        MouseEvent() = default;
        MouseEvent (MouseInputSource src, Point<float> pos, ModifierKeys m, float, float, float, float, float,
                    Component* evComp, Component* origComp, Time evTime, Point<float> downPos, Time downTime, int clicks, bool)
            : source (src), position (pos), mods (m), eventComponent (evComp), originalComponent (origComp),
              eventTime (evTime), mouseDownPos (downPos), mouseDownTime (downTime), numberOfClicks (clicks),
              x (roundToInt (pos.x)), y (roundToInt (pos.y)) {}

        [[nodiscard]] Point<int> getPosition() const noexcept { return { x, y }; }
        [[nodiscard]] Point<int> getMouseDownPosition() const noexcept { return mouseDownPos.roundToInt(); }
        [[nodiscard]] int getMouseDownX() const noexcept { return roundToInt (mouseDownPos.x); }
        [[nodiscard]] int getMouseDownY() const noexcept { return roundToInt (mouseDownPos.y); }
        [[nodiscard]] int getDistanceFromDragStartX() const noexcept { return x - getMouseDownX(); }
        [[nodiscard]] int getDistanceFromDragStartY() const noexcept { return y - getMouseDownY(); }
        [[nodiscard]] int getDistanceFromDragStart() const noexcept { return roundToInt (position.getDistanceFrom (mouseDownPos)); }
        [[nodiscard]] bool mouseWasClicked() const noexcept { return getDistanceFromDragStart() < 6; }
        [[nodiscard]] bool mouseWasDraggedSinceMouseDown() const noexcept { return getDistanceFromDragStart() >= 4; }
        [[nodiscard]] int getNumberOfClicks() const noexcept { return numberOfClicks; }
        [[nodiscard]] Point<int> getScreenPosition() const noexcept { return source.screenPos.roundToInt(); }
        [[nodiscard]] MouseEvent getEventRelativeTo (Component* other) const noexcept
        {
            auto e = *this; e.eventComponent = other; return e;
        }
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
        virtual void drawLabel (Graphics&, Label&) {}
        virtual void drawScrollbar (Graphics&, ScrollBar&, int, int, int, int, bool, int, int, bool, bool) {}
        virtual void drawTextEditorOutline (Graphics&, int, int, TextEditor&) {}
        virtual void fillTextEditorBackground (Graphics&, int, int, TextEditor&) {}
        virtual Font getTextButtonFont (TextButton&, int) { return Font (13.0f); }
        virtual Font getLabelFont (Label&) { return Font (13.0f); }
        virtual Font getComboBoxFont (ComboBox&) { return Font (13.0f); }
        virtual Font getPopupMenuFont() { return Font (13.0f); }

    private:
        std::map<int, Colour> colours;
        static LookAndFeel*& defaultLaf() noexcept { static LookAndFeel* p = nullptr; return p; }
    };

    class LookAndFeel_V4 : public LookAndFeel
    {
    public:
        struct ColourScheme {};
        LookAndFeel_V4() = default;
    };

    class ComponentPeer
    {
    public:
        virtual ~ComponentPeer() = default;
        [[nodiscard]] void* getNativeHandle() const noexcept { return nativeHandle; }
        void setNativeHandle (void* h) noexcept { nativeHandle = h; }
        [[nodiscard]] double getPlatformScaleFactor() const noexcept { return scaleFactor; }
    private:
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
        [[nodiscard]] const Displays& getDisplays() const noexcept { return disp; }
        [[nodiscard]] MouseInputSource getMainMouseSource() const noexcept { return mainMouse; }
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
        [[nodiscard]] virtual String getTooltip() const { return tooltip; }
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
    };

    class Component : public MouseListener
    {
        TORQ_DECLARE_WEAK_REFERENCEABLE (Component)
    public:
        Component() = default;
        explicit Component (const String& n) : compName (n) {}
        ~Component() override
        {
            for (auto* l : compListeners) l->componentBeingDeleted (*this);
            Desktop::getInstance().unregisterTopLevel (this);
            if (parent) parent->removeChildComponent (this);
            for (auto* c : children) c->parent = nullptr;
        }

        Component (const Component&) = delete;
        Component& operator= (const Component&) = delete;

        void setName (const String& n) { compName = n; }
        [[nodiscard]] const String& getName() const noexcept { return compName; }
        void setComponentID (const String& id) { compId = id; }
        [[nodiscard]] const String& getComponentID() const noexcept { return compId; }

        void setBounds (Rectangle<int> r)
        {
            const bool moved = (r.getX() != bounds.getX() || r.getY() != bounds.getY());
            const bool resizedFlag = (r.getWidth() != bounds.getWidth() || r.getHeight() != bounds.getHeight());
            bounds = r;
            if (resizedFlag) resized();
            if (moved || resizedFlag)
            {
                for (auto* l : compListeners) l->componentMovedOrResized (*this, moved, resizedFlag);
                repaint();
            }
        }
        void setBounds (int x, int y, int w, int h) { setBounds ({ x, y, w, h }); }
        void setSize (int w, int h) { setBounds (bounds.withSize (w, h)); }
        void setTopLeftPosition (int x, int y) { setBounds (bounds.withPosition (x, y)); }
        void setTopLeftPosition (Point<int> p) { setTopLeftPosition (p.x, p.y); }
        void setCentrePosition (int cx, int cy) { setBounds (bounds.withCentre ({ cx, cy })); }
        void centreWithSize (int w, int h) { setBounds ((1440 - w) / 2, (900 - h) / 2, w, h); }

        [[nodiscard]] Rectangle<int> getBounds() const noexcept      { return bounds; }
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
        [[nodiscard]] Rectangle<int> getScreenBounds() const noexcept { return bounds.withPosition (localPointToGlobal ({ 0, 0 })); }
        [[nodiscard]] int getScreenX() const noexcept { return getScreenBounds().getX(); }
        [[nodiscard]] int getScreenY() const noexcept { return getScreenBounds().getY(); }

        virtual void setVisible (bool shouldBeVisible)
        {
            if (visible == shouldBeVisible) return;
            visible = shouldBeVisible;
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

        void grabKeyboardFocus() { focusedComponent() = this; focusGained (0); }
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
        void addToDesktop (int = 0, void* = nullptr) { Desktop::getInstance().registerTopLevel (this); }
        void removeFromDesktop() { Desktop::getInstance().unregisterTopLevel (this); }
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

        void setLookAndFeel (LookAndFeel* lf) { customLaf = lf; lookAndFeelChanged(); repaint(); }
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
        virtual void resized() {}
        virtual void visibilityChanged() {}
        virtual void enablementChanged() {}
        virtual void parentHierarchyChanged() {}
        virtual void lookAndFeelChanged() {}
        virtual void colourChanged() {}
        virtual void focusGained (int) {}
        virtual void focusLost (int) {}
        virtual void childrenChanged() {}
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

        void repaint() { dirty = true; if (parent) parent->repaint(); }
        void repaint (Rectangle<int>) { repaint(); }
        void repaint (int, int, int, int) { repaint(); }

        /** Design G1 software paint traversal of this component subtree into a Graphics context. */
        void paintEntireComponent (Graphics& g, bool)
        {
            if (! visible || bounds.isEmpty()) return;
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (getLocalBounds());
            paint (g);
            for (auto* c : children)
            {
                if (! c->isVisible() || c->getBounds().isEmpty()) continue;
                Graphics::ScopedSaveState cs (g);
                g.setOrigin (c->getX(), c->getY());
                c->paintEntireComponent (g, true);
            }
            paintOverChildren (g);
            dirty = false;
        }

        [[nodiscard]] Image createComponentSnapshot (Rectangle<int> areaToGrab, bool = true, float scale = 1.0f)
        {
            const int w = jmax (1, roundToInt (areaToGrab.getWidth() * scale));
            const int h = jmax (1, roundToInt (areaToGrab.getHeight() * scale));
            Image img (Image::ARGB, w, h, true);
            Graphics g (img);
            g.setOrigin (-areaToGrab.getX(), -areaToGrab.getY());
            paintEntireComponent (g, true);
            return img;
        }

        void enterModalState (bool = true, ModalCallbackFunction::Callback* cb = nullptr, bool deleteWhenDismissed = false)
        {
            modalCallback.reset (cb);
            inModal = true;
            deleteOnExitModal = deleteWhenDismissed;
        }
        void exitModalState (int returnValue)
        {
            inModal = false;
            auto cb = std::move (modalCallback);
            if (cb) cb->modalStateFinished (returnValue);
            if (deleteOnExitModal) delete this;
        }
        [[nodiscard]] bool isCurrentlyModal() const noexcept { return inModal; }
        [[nodiscard]] bool isMouseOver (bool = false) const noexcept { return false; }
        [[nodiscard]] bool isMouseButtonDown (bool = false) const noexcept { return false; }
        [[nodiscard]] bool isMouseOverOrDragging (bool = false) const noexcept { return false; }
        [[nodiscard]] Point<int> getMouseXYRelative() const noexcept { return {}; }
        void setBoundsInset (int) {}

    private:
        String compName, compId, accessibleTitle, accessibleDesc, helpText;
        Rectangle<int> bounds;
        bool visible = false, enabled = true, opaque = false, dirty = true;
        bool interceptsClicks = true, interceptsChildClicks = true, wantsFocus = false;
        bool inModal = false, deleteOnExitModal = false;
        float alpha = 1.0f;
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

    class TooltipWindow : public Component
    {
    public:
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
        void attachToComponent (Component*, bool) {}
        void setMinimumHorizontalScale (float) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        std::function<void()> onTextChange;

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
            if (n != dontSendNotification) triggerClick();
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
        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (toggleState ? Colour (0xffff5c1fu) : Colour (0xff262a32u));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (Colour (0xff3a404cu));
            g.drawRoundedRectangle (r, 4.0f, 1.0f);
            g.setColour (Colours::white);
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

        Slider() = default;
        explicit Slider (SliderStyle s, TextEntryBoxPosition tb = TextBoxBelow) : style (s), textPos (tb) {}
        explicit Slider (const String& name) : Component (name) {}

        void setSliderStyle (SliderStyle s) noexcept { style = s; repaint(); }
        [[nodiscard]] SliderStyle getSliderStyle() const noexcept { return style; }
        void setTextBoxStyle (TextEntryBoxPosition pos, bool, int, int) noexcept { textPos = pos; repaint(); }
        void setTextBoxIsEditable (bool) {}
        void setTextValueSuffix (const String& s) { suffix = s; repaint(); }
        void setNumDecimalPlacesToDisplay (int) {}
        void setRange (double minV, double maxV, double interval = 0.0)
        {
            range = NormalisableRange<double> (minV, maxV, interval);
            value = jlimit (minV, maxV, value);
            repaint();
        }
        void setRange (Range<double> r, double interval = 0.0) { setRange (r.getStart(), r.getEnd(), interval); }
        void setNormalisableRange (NormalisableRange<double> r) { range = r; value = jlimit (r.start, r.end, value); repaint(); }
        void setSkewFactor (double f, bool symmetric = false) { range.skew = f; range.symmetricSkew = symmetric; }
        void setSkewFactorFromMidPoint (double mid) { range.setSkewForCentre (mid); }
        void setDoubleClickReturnValue (bool enabled, double val) { hasDefault = enabled; defaultVal = val; }
        void setValue (double v, NotificationType n = sendNotificationAsync)
        {
            const double clamped = range.snapToLegalValue (v);
            if (approximatelyEqual (clamped, value, 1e-12)) return;
            value = clamped;
            repaint();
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

        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }

        std::function<void()> onValueChange;
        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<String (double)> textFromValueFunction;
        std::function<double (const String&)> valueFromTextFunction;

        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            const float prop = static_cast<float> (valueToProportionOfLength (value));
            g.setColour (Colour (0xff262a32u));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (Colour (0xffff5c1fu));
            g.fillRoundedRectangle ({ r.getX(), r.getY(), r.getWidth() * prop, r.getHeight() }, 3.0f);
        }

    private:
        SliderStyle style = LinearHorizontal;
        TextEntryBoxPosition textPos = NoTextBox;
        NormalisableRange<double> range { 0.0, 10.0 };
        double value = 0.0, defaultVal = 0.0;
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
        void addItem (const String& text, int id) { items.push_back ({ text, id, true, false }); }
        void addItemList (const StringArray& list, int firstId) { for (int i = 0; i < list.size(); ++i) addItem (list[i], firstId + i); }
        void addSeparator() { items.push_back ({ {}, 0, false, true }); }
        void addSectionHeading (const String& text) { items.push_back ({ text, 0, false, false }); }
        void clear (NotificationType = sendNotificationAsync) { items.clear(); selectedId = 0; repaint(); }
        [[nodiscard]] int getNumItems() const noexcept { return static_cast<int> (items.size()); }
        [[nodiscard]] String getItemText (int idx) const { return isPositiveAndBelow (idx, getNumItems()) ? items[static_cast<size_t> (idx)].text : String(); }
        [[nodiscard]] int getItemId (int idx) const noexcept { return isPositiveAndBelow (idx, getNumItems()) ? items[static_cast<size_t> (idx)].id : 0; }
        void setSelectedId (int id, NotificationType n = sendNotificationAsync)
        {
            if (selectedId == id) return;
            selectedId = id;
            repaint();
            if (n != dontSendNotification) { if (onChange) onChange(); for (auto* l : listeners) l->comboBoxChanged (this); }
        }
        void setSelectedItemIndex (int idx, NotificationType n = sendNotificationAsync)
        {
            setSelectedId (isPositiveAndBelow (idx, getNumItems()) ? items[static_cast<size_t> (idx)].id : 0, n);
        }
        [[nodiscard]] int getSelectedId() const noexcept { return selectedId; }
        [[nodiscard]] int getSelectedItemIndex() const noexcept
        {
            for (int i = 0; i < getNumItems(); ++i) if (items[static_cast<size_t> (i)].id == selectedId) return i;
            return -1;
        }
        [[nodiscard]] String getText() const { const int idx = getSelectedItemIndex(); return idx >= 0 ? items[static_cast<size_t> (idx)].text : placeholder; }
        void setTextWhenNothingSelected (const String& s) { placeholder = s; repaint(); }
        void setTextWhenNoChoicesAvailable (const String&) {}
        void setJustificationType (Justification) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
        std::function<void()> onChange;

        void paint (Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (Colour (0xff262a32u));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (Colour (0xffe6e9efu));
            g.drawText (getText(), getLocalBounds().reduced (6, 0), Justification::centredLeft);
        }
    private:
        struct Item { String text; int id = 0; bool enabled = true; bool sep = false; };
        std::vector<Item> items;
        int selectedId = 0;
        String placeholder;
        std::vector<Listener*> listeners;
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
        void insertTextAtCaret (const String& t) { setText (text.substring (0, caretPos) + t + text.substring (caretPos), true); }
        void setCaretPosition (int p) noexcept { caretPos = jlimit (0, text.length(), p); }
        [[nodiscard]] int getCaretPosition() const noexcept { return caretPos; }
        void moveCaretToEnd() noexcept { caretPos = text.length(); }
        void selectAll() {}
        void setMultiLine (bool m, bool = true) noexcept { multiLine = m; }
        void setReturnKeyStartsNewLine (bool b) noexcept { returnNewLine = b; }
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
                if (multiLine && returnNewLine) insertTextAtCaret ("\n");
                else { if (onReturnKey) onReturnKey(); for (auto* l : listeners) l->textEditorReturnKeyPressed (*this); }
                return true;
            }
            if (k.isKeyCode (KeyPress::escapeKey)) { if (onEscapeKey) onEscapeKey(); for (auto* l : listeners) l->textEditorEscapeKeyPressed (*this); return true; }
            if (k.isKeyCode (KeyPress::backspaceKey) && caretPos > 0)
            {
                setText (text.substring (0, caretPos - 1) + text.substring (caretPos), true);
                return true;
            }
            if (k.getTextCharacter() >= 32)
            {
                if (maxChars <= 0 || text.length() < maxChars)
                    insertTextAtCaret (String::charToString (k.getTextCharacter()));
                return true;
            }
            return Component::keyPressed (k);
        }

        void paint (Graphics& g) override
        {
            g.setColour (Colour (0xff1c1f25u));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
            g.setColour (text.isEmpty() ? Colour (0xff9aa3b2u) : Colour (0xffe6e9efu));
            g.setFont (font);
            g.drawText (text.isEmpty() ? placeholder : text, getLocalBounds().reduced (6, 2), just);
        }

    private:
        String text, placeholder, allowedChars;
        torq_wchar passChar = 0;
        int caretPos = 0, maxChars = 0;
        bool multiLine = false, returnNewLine = false, readOnly = false;
        Font font { 13.0f };
        Justification just = Justification::centredLeft;
        std::vector<Listener*> listeners;
    };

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
        void setAutoHide (bool) {}
        void addListener (Listener* l) { if (l) listeners.push_back (l); }
        void removeListener (Listener* l) { listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end()); }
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
        void setSelected (bool sel, bool) { if (selected != sel) { selected = sel; itemSelectionChanged (sel); } }
        [[nodiscard]] bool isSelected() const noexcept { return selected; }
        void repaintItem() {}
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
        void clearSelectedItems() {}
        [[nodiscard]] int getNumSelectedItems() const noexcept { return 0; }
        [[nodiscard]] TreeViewItem* getSelectedItem (int) const noexcept { return nullptr; }
        [[nodiscard]] Viewport* getViewport() noexcept { return &vp; }
        void scrollToKeepItemVisible (TreeViewItem*) {}
    private:
        TreeViewItem* root = nullptr;
        bool rootVisible = true, defaultOpen = true;
        int indent = 16;
        Viewport vp;
    };

    class TabbedButtonBar : public Component
    {
    public:
        enum Orientation { TabsAtTop = 0, TabsAtBottom, TabsAtLeft, TabsAtRight };
        explicit TabbedButtonBar (Orientation o = TabsAtTop) : orient (o) {}
        [[nodiscard]] Orientation getOrientation() const noexcept { return orient; }
    private:
        Orientation orient = TabsAtTop;
    };

    class TabbedComponent : public Component
    {
    public:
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
        struct Options
        {
            Rectangle<int> targetArea;
            Component* targetComp = nullptr;
            [[nodiscard]] Options withTargetComponent (Component* c) const { auto o = *this; o.targetComp = c; return o; }
            [[nodiscard]] Options withTargetScreenArea (Rectangle<int> r) const { auto o = *this; o.targetArea = r; return o; }
            [[nodiscard]] Options withMinimumWidth (int) const { return *this; }
            [[nodiscard]] Options withMaximumNumColumns (int) const { return *this; }
            [[nodiscard]] Options withParentComponent (Component*) const { return *this; }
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
            [[nodiscard]] Item& setTicked (bool t) { isTicked = t; return *this; }
            [[nodiscard]] Item& setAction (std::function<void()> fn) { action = std::move (fn); return *this; }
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

        void showMenuAsync (const Options&, std::function<void (int)> cb = {}) const { if (cb) cb (0); }
        void showMenuAsync (const Options&, ModalCallbackFunction::Callback* cb) const { if (cb) { cb->modalStateFinished (0); delete cb; } }
        static void dismissAllActiveMenus() {}

    private:
        std::vector<Item> items;
        int nextAutoId = 100000;
    };

    class MenuBarModel
    {
    public:
        virtual ~MenuBarModel() = default;
        virtual StringArray getMenuBarNames() = 0;
        virtual PopupMenu getMenuForIndex (int topLevelMenuIndex, const String& menuName) = 0;
        virtual void menuItemSelected (int menuItemID, int topLevelMenuIndex) = 0;
        void setApplicationCommandManagerToWatch (ApplicationCommandManager*) {}
        void menuItemsChanged() {}
        static void setMacMainMenu (MenuBarModel*, const PopupMenu* = nullptr, const String& = {}) {}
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
            : windowTitle (title), message (msg) {}

        void addButton (const String& name, int returnVal, const KeyPress& = {}, const KeyPress& = {}) { buttons.push_back ({ name, returnVal }); }
        void addTextEditor (const String& name, const String& initialContents, const String& = {}, bool = false)
        {
            auto ed = std::make_unique<TextEditor> (name);
            ed->setText (initialContents, false);
            editors[name.toStdString()] = std::move (ed);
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
            combos[name.toStdString()] = std::move (cb);
        }
        [[nodiscard]] ComboBox* getComboBoxComponent (const String& name) const
        {
            auto it = combos.find (name.toStdString());
            return it != combos.end() ? it->second.get() : nullptr;
        }
        void addTextBlock (const String&) {}
        void addCustomComponent (Component* c) { if (c) addAndMakeVisible (c); }

        static void showMessageBoxAsync (MessageBoxIconType, const String&, const String&, const String& = "OK", Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr)
        {
            if (cb) { cb->modalStateFinished (0); delete cb; }
        }
        static void showOkCancelBox (MessageBoxIconType, const String&, const String&, const String& = {}, const String& = {}, Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr)
        {
            if (cb) { cb->modalStateFinished (0); delete cb; }
        }
        static void showYesNoCancelBox (MessageBoxIconType, const String&, const String&, const String& = {}, const String& = {}, const String& = {}, Component* = nullptr, ModalCallbackFunction::Callback* cb = nullptr)
        {
            if (cb) { cb->modalStateFinished (0); delete cb; }
        }
        static void showAsync (const MessageBoxOptions&, std::function<void (int)> cb) { if (cb) cb (0); }
        static void showAsync (const MessageBoxOptions&, ModalCallbackFunction::Callback* cb) { if (cb) { cb->modalStateFinished (0); delete cb; } }

    private:
        String windowTitle, message;
        std::vector<std::pair<String, int>> buttons;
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
    class ResizableWindow : public Component
    {
    public:
        enum ColourIds { backgroundColourId = 0x1005700 };
        ResizableWindow (const String& name, Colour bg, bool) : Component (name), background (bg) {}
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
        void setResizable (bool, bool) {}
        void setResizeLimits (int, int, int, int) {}
        void setFullScreen (bool b) noexcept { fullScreen = b; }
        [[nodiscard]] bool isFullScreen() const noexcept { return fullScreen; }
        void setMinimised (bool b) noexcept { minimised = b; }
        [[nodiscard]] bool isMinimised() const noexcept { return minimised; }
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
    };

    class DocumentWindow : public ResizableWindow
    {
    public:
        enum TitleBarButtons { minimiseButton = 1, maximiseButton = 2, closeButton = 4, allButtons = 7 };
        DocumentWindow (const String& name, Colour bg, int requiredButtons, bool addToDesktopFlag = true)
            : ResizableWindow (name, bg, addToDesktopFlag)
        {
            (void) requiredButtons;
            if (addToDesktopFlag) addToDesktop();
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
            String dialogTitle;
            Colour dialogBackgroundColour { 0xff1c1f25u };
            Component* content = nullptr;
            bool ownsContent = false;
            Component* componentToCentreAround = nullptr;
            bool escapeKeyTriggersCloseButton = true;
            bool useNativeTitleBar = true;
            bool resizable = true;
            bool useBottomRightCornerResizer = false;
            void contentSetOwned (Component* c) { content = c; ownsContent = true; }
            DialogWindow* launchAsync() { return new DialogWindow (dialogTitle, dialogBackgroundColour, escapeKeyTriggersCloseButton); }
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
    // DragAndDrop, MidiKeyboardComponent, AudioDeviceSelectorComponent, PluginListComponent, Editors, RecentlyOpenedFilesList, NSViewComponent, VideoComponent
    class DragAndDropTarget
    {
    public:
        struct SourceDetails
        {
            var description;
            Component* sourceComponent = nullptr;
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
        [[nodiscard]] int getNoteAtPosition (Point<float> p) const noexcept
        {
            return jlimit (lowNote, highNote, lowestVisible + static_cast<int> (p.x / jmax (4.0f, keyWidth)));
        }
        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff14161au));
            const int numWhite = jmax (1, static_cast<int> (getWidth() / jmax (8.0f, keyWidth)));
            for (int i = 0; i < numWhite; ++i)
            {
                const Rectangle<float> kr (i * keyWidth, 0.0f, keyWidth - 1.0f, static_cast<float> (getHeight()));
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
        void paint (Graphics& g) override
        {
            g.fillAll (Colour (0xff181b20u));
            g.setColour (Colour (0xffe6e9efu));
            g.drawText ("Plug-Ins (" + String (plugins.getNumTypes()) + ")", getLocalBounds().reduced (12), Justification::topLeft);
        }
    private:
        AudioPluginFormatManager& formats;
        KnownPluginList& plugins;
    };

    class AudioProcessorEditor : public Component
    {
    public:
        explicit AudioProcessorEditor (AudioProcessor& p) : processor (p) {}
        explicit AudioProcessorEditor (AudioProcessor* p) : processor (*p) {}
        [[nodiscard]] AudioProcessor* getAudioProcessor() const noexcept { return &processor; }
        void setResizable (bool, bool) {}
        void setResizeLimits (int, int, int, int) {}
        AudioProcessor& processor;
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
