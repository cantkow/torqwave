#pragma once

#include <torq/TorqHeader.h>

/** Remembers where windows were left. Each watched window's place is written to the settings as it
    moves or resizes, and put back when it opens again, kept where its title bar can be reached on
    the screens there are now (a screen it was on may have gone). */
class WindowPlaces final : private torq::ComponentListener
{
public:
    explicit WindowPlaces (torq::PropertiesFile&);
    ~WindowPlaces() override;

    /** Puts the window where the place saved under this name left it, if there is one, and saves
        its place under that name from now on. With keepSize, only the position comes back (for a
        window whose content sets its size, such as a plug-in's). Returns whether a saved place was used. */
    bool watch (torq::ResizableWindow&, const torq::String& name, bool keepSize = false);

    /** A window's bounds, moved (and shrunk to fit if need be) onto the first screen when no screen
        shows at least 100 by 20 pixels of its top edge; unchanged otherwise. Screens are their
        usable areas, the main one first. */
    static torq::Rectangle<int> reachable (torq::Rectangle<int> bounds, const torq::Array<torq::Rectangle<int>>& screens);

    static torq::String keyFor (const torq::String& name)   { return "windowPlace " + name; }

private:
    void componentMovedOrResized (torq::Component&, bool wasMoved, bool wasResized) override;
    void componentBeingDeleted (torq::Component&) override;

    torq::PropertiesFile& settings;
    std::vector<std::pair<torq::Component*, torq::String>> watched;
};

/** A bar between two panes side by side, dragged left and right to share the room between them. */
class DividerBar final : public torq::Component
{
public:
    DividerBar();

    std::function<void (int parentX)> onDrag;   // the mouse's x in the parent as the bar is dragged
    std::function<void()> onDragEnd;

    void paint (torq::Graphics&) override;
    void mouseDrag (const torq::MouseEvent&) override;
    void mouseUp (const torq::MouseEvent&) override;
};
