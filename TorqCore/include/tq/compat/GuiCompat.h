#pragma once

#include "tq/compat/CoreCompat.h"
#include "tq/compat/EventsCompat.h"
#include "tq/compat/GraphicsCompat.h"
#include "tq/compat/AudioCompat.h"
#include "tq/compat/PluginsCompat.h"
#include "tq/Gui.h"
#include "tq/Widgets.h"
#include "tq/VideoPlayer.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tq
{
    //==========================================================================
    struct MouseCursor
    {
        enum StandardCursorType
        {
            NormalCursor = 0, WaitCursor, IBeamCursor, CrosshairCursor,
            PointingHandCursor, DraggingHandCursor, LeftRightResizeCursor,
            UpDownResizeCursor, TopLeftCornerResizeCursor, TopRightCornerResizeCursor
        };
        StandardCursorType type = NormalCursor;
        constexpr MouseCursor (StandardCursorType t = NormalCursor) noexcept : type (t) {}
    };

    class LookAndFeel
    {
    public:
        virtual ~LookAndFeel() = default;
        void setColour (int colourId, Colour c) { colours[colourId] = c; }
        [[nodiscard]] Colour findColour (int colourId) const
        {
            auto it = colours.find (colourId);
            return it != colours.end() ? it->second : Colours::white;
        }
    private:
        std::map<int, Colour> colours;
    };

    class LookAndFeel_V4 : public LookAndFeel {};

    class Desktop
    {
    public:
        static Desktop& getInstance() { static Desktop d; return d; }
        void setGlobalScaleFactor (float s) noexcept { scaleFactor = jmax (0.5f, s); }
        [[nodiscard]] float getGlobalScaleFactor() const noexcept { return scaleFactor; }
        [[nodiscard]] Rectangle<int> getMainDisplayArea() const noexcept { return { 0, 0, 1440, 900 }; }
    private:
        float scaleFactor = 1.0f;
    };

    //==========================================================================
    class ComponentListener
    {
    public:
        virtual ~ComponentListener() = default;
        virtual void componentMovedOrResized (Component&, bool, bool) {}
        virtual void componentVisibilityChanged (Component&) {}
        virtual void componentBeingDeleted (Component&) {}
    };

    class SettableTooltipClient
    {
    public:
        virtual ~SettableTooltipClient() = default;
        void setTooltip (const String& t) { tooltip = t; }
        [[nodiscard]] String getTooltip() const { return tooltip; }
    private:
        String tooltip;
    };

    class TooltipWindow : public Component
    {
    public:
        explicit TooltipWindow (Component* = nullptr, int = 700) {}
    };

    //==========================================================================
    enum class MessageBoxIconType { NoIcon = 0, QuestionIcon, WarningIcon, InfoIcon };

    struct FileBrowserComponent
    {
        static constexpr int openMode              = 1 << 0;
        static constexpr int saveMode              = 1 << 1;
        static constexpr int canSelectFiles        = 1 << 2;
        static constexpr int canSelectDirectories  = 1 << 3;
        static constexpr int canSelectMultipleItems = 1 << 4;
        static constexpr int warnAboutOverwriting  = 1 << 5;
    };

    class FileChooser
    {
    public:
        FileChooser (const String& title, const File& initial = {}, const String& patterns = {}, bool = true)
            : dialogTitle (title), initialFile (initial), filePatterns (patterns) {}

        void launchAsync (int flags, std::function<void (const FileChooser&)> callback)
        {
            (void) flags;
            if (callback) callback (*this);
        }

        [[nodiscard]] File getResult() const { return results.empty() ? File() : results.front(); }
        [[nodiscard]] Array<File> getResults() const
        {
            Array<File> out;
            for (const auto& f : results) out.add (f);
            return out;
        }

    private:
        String dialogTitle;
        File initialFile;
        String filePatterns;
        std::vector<File> results;
    };

    class AlertWindow : public Component
    {
    public:
        AlertWindow (const String& title, const String& msg, MessageBoxIconType = MessageBoxIconType::NoIcon)
            : windowTitle (title), message (msg) {}

        void addButton (const String& name, int returnVal) { buttons.push_back ({ name, returnVal }); }
        void addTextEditor (const String& name, const String& initialContents, const String& = {})
        {
            editors[name.toStdString()] = initialContents;
        }
        [[nodiscard]] String getTextEditorContents (const String& name) const
        {
            auto it = editors.find (name.toStdString());
            return it != editors.end() ? it->second : String();
        }
        void enterModalState (bool = true, std::function<void (int)> cb = {}, bool = false)
        {
            if (cb) cb (0);
        }

    private:
        String windowTitle, message;
        std::vector<std::pair<String, int>> buttons;
        std::map<std::string, String> editors;
    };

    //==========================================================================
    class DocumentWindow : public Component
    {
    public:
        DocumentWindow (const String& name, Colour bg, int, bool = true)
            : title (name), background (bg) {}

        void setContentOwned (Component* content, bool resizeToFit)
        {
            ownedContent.reset (content);
            if (content)
            {
                addAndMakeVisible (content);
                if (resizeToFit && content->getWidth() > 0 && content->getHeight() > 0)
                    setBounds (0, 0, content->getWidth(), content->getHeight());
            }
        }
        void setUsingNativeTitleBar (bool) {}
        void setResizable (bool, bool) {}
        void centreWithSize (int w, int h) { setBounds (0, 0, w, h); }
        void setName (const String& n) { title = n; if (peer) peer->setTitle (n.toStdString()); }
        virtual void closeButtonPressed() {}

        void attachNativeWindow (bool headless = false)
        {
            peer = std::make_unique<NativeWindow> (title.toStdString(), jmax (1, getWidth()), jmax (1, getHeight()), headless);
            peer->onCloseRequested = [this] { closeButtonPressed(); };
            peer->setContentComponent (this);
            peer->setVisible (! headless);
        }

    private:
        String title;
        Colour background;
        std::unique_ptr<Component> ownedContent;
        std::unique_ptr<NativeWindow> peer;
    };

    class DialogWindow : public DocumentWindow
    {
    public:
        DialogWindow (const String& name, Colour bg, bool = true)
            : DocumentWindow (name, bg, 0, true) {}
    };

    //==========================================================================
    class MenuBarModel
    {
    public:
        virtual ~MenuBarModel() = default;
        virtual StringArray getMenuBarNames() = 0;
        virtual PopupMenu getMenuForIndex (int topLevelMenuIndex, const String& menuName) = 0;
        virtual void menuItemSelected (int menuItemID, int topLevelMenuIndex) = 0;
        void menuItemsChanged() {}
    };

    class DragAndDropTarget
    {
    public:
        struct SourceDetails
        {
            String description;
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

    class FileDragAndDropTarget
    {
    public:
        virtual ~FileDragAndDropTarget() = default;
        virtual bool isInterestedInFileDrag (const StringArray&) = 0;
        virtual void filesDropped (const StringArray&, int, int) = 0;
    };

    class ProgressBar : public Component
    {
    public:
        explicit ProgressBar (double& p) : progress (p) {}
        void paint (Canvas& g) override
        {
            const UiPalette pal;
            const auto r = getLocalBounds().toFloat();
            g.setColour (pal.surface);
            g.fillRoundedRectangle (r, 3.0f);
            const float frac = jlimit (0.0f, 1.0f, static_cast<float> (progress));
            g.setColour (pal.brandOrange);
            g.fillRoundedRectangle ({ r.x, r.y, r.w * frac, r.h }, 3.0f);
        }
    private:
        double& progress;
    };

    class HyperlinkButton : public TextButton
    {
    public:
        HyperlinkButton (const String& linkText, const String& urlStr)
            : TextButton (linkText.toStdString()), url (urlStr) {}
        [[nodiscard]] const String& getURL() const noexcept { return url; }
    private:
        String url;
    };

    /** Clean-room Design G1 GenericAudioProcessorEditor (auto-renders sliders for any tq::AudioProcessor). */
    class GenericAudioProcessorEditor : public Component
    {
    public:
        explicit GenericAudioProcessorEditor (AudioProcessor& p) : processor (p)
        {
            for (const auto& param : processor.parameters())
            {
                auto sl = std::make_unique<Slider> (Slider::Style::linearHorizontal);
                sl->setRange (0.0, 1.0);
                sl->setValue (param->getValue(), false);
                AudioParameter* raw = param.get();
                sl->onValueChange = [raw] (double v) { raw->setValue (static_cast<float> (v)); };
                addAndMakeVisible (sl.get());
                sliders.push_back (std::move (sl));
            }
            setBounds (0, 0, 360, jmax (60, static_cast<int> (sliders.size()) * 28 + 16));
        }

        void resized() override
        {
            int y = 8;
            for (auto& sl : sliders)
            {
                sl->setBounds (12, y, jmax (40, getWidth() - 24), 22);
                y += 28;
            }
        }

    private:
        AudioProcessor& processor;
        std::vector<std::unique_ptr<Slider>> sliders;
    };

    /** Clean-room RAII GUI lifecycle initializer. */
    struct ScopedGuiInitialiser
    {
        ScopedGuiInitialiser() = default;
        ~ScopedGuiInitialiser() = default;
    };
}
