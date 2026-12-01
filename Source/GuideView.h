#pragma once

#include <torq/TorqHeader.h>
#include "Guide.h"

namespace Guide
{
    /** The user guide in a window of its own: the pages down the left, the page on the right, with
        back and forward. Links to other pages open here; anything else opens in the browser. */
    class Browser final : public torq::Component
    {
    public:
        Browser();
        ~Browser() override;

        /** Shows a page, scrolled to the heading with the anchor if one is given. */
        void show (const torq::String& page, const torq::String& anchor = {});

        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        class PageView;
        class Contents;

        torq::StringArray pageList;
        std::unique_ptr<Contents> contents;
        torq::ListBox contentsList;
        torq::TextButton back { "Back" }, forward { "Forward" };
        torq::Label pageTitle;
        torq::Viewport viewport;
        std::unique_ptr<PageView> pageView;

        struct Place { torq::String page; int scroll = 0; };
        std::vector<Place> history;
        size_t at = 0;

        void open (const torq::String& page, const torq::String& anchor, bool record);
        void follow (const torq::String& link);
        void step (int by);
        void refreshButtons();
    };

    class Window final : public torq::DocumentWindow
    {
    public:
        explicit Window (std::function<void()> onClose);

        Browser& getBrowser()                  { return *browser; }
        void closeButtonPressed() override     { closeCallback(); }

    private:
        Browser* browser = nullptr;
        std::function<void()> closeCallback;
    };
}
