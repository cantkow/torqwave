#pragma once

#include <torq/TorqHeader.h>
#include "TimeFormat.h"

/** The main window's controls along the top: transport buttons, the time, zoom buttons; and the
    panel along the bottom that shows the selection's and the view's start, end and duration. */
namespace TransportBar
{
    /** The commands the buttons run, as the main window numbers them. */
    struct Commands
    {
        int goToStart = 0, playPause = 0, stop = 0, record = 0, loop = 0, goToEnd = 0;
        int zoomIn = 0, zoomOut = 0, zoomSelection = 0, zoomFit = 0;
        int patternMode = 0;
    };

    /** A button's tooltip: the command's name and its keys as they are set now, e.g. "Loop Playback (⌘L)". */
    torq::String tooltipFor (torq::ApplicationCommandManager&, int commandId);

    /** The shapes drawn on the buttons, in a 1 x 1 square. */
    namespace Icons
    {
        torq::Path goToStart();
        torq::Path goToEnd();
        torq::Path play();
        torq::Path pause();
        torq::Path stop();
        torq::Path record();
        torq::Path loop();
        torq::Path zoomIn();
        torq::Path zoomOut();
        torq::Path zoomSelection();
        torq::Path zoomFit();
    }

    /** A square button with an icon; lit in its own colour while its toggle state is on. */
    class IconButton final : public torq::Button
    {
    public:
        IconButton (const torq::String& name, torq::Path icon, torq::Colour onColour);

        void setIcon (torq::Path);
        torq::Colour onColour;          // the fill while on
        bool tintedWhenOff = false;     // the icon drawn in onColour while off too (Play, Record)

    protected:
        void paintButton (torq::Graphics&, bool highlighted, bool down) override;

    private:
        torq::Path icon;
    };

    /** The row of transport and zoom buttons with the time between them. A click runs the button's
        command through the command manager, so it does exactly what the menu item and keys do. */
    class Bar final : public torq::Component,
                      private torq::ChangeListener
    {
    public:
        Bar (torq::ApplicationCommandManager&, Commands);
        ~Bar() override;

        /** Shows the state: Play or Pause, recording, looping, time ("REC" while recording), and PAT/SONG mode. */
        void update (bool playing, bool recording, bool looping, const torq::String& time, bool patternModeOn = false);

        /** The tooltips again, after a key change. */
        void refreshTooltips();

        IconButton& getButton (int commandId);
        torq::String getTimeText() const                     { return timeText; }

        /** The width the buttons and the time take at the bar's height. */
        int getIdealWidth() const;
        static constexpr int height = 28, timeWidth = 170;
        void paint (torq::Graphics&) override;
        void resized() override;

    private:
        void changeListenerCallback (torq::ChangeBroadcaster*) override  { refreshTooltips(); }

        torq::ApplicationCommandManager& commands;
        Commands ids;
        torq::OwnedArray<IconButton> transport, zoom;
        std::unique_ptr<torq::TextButton> patternButton;
        torq::String timeText;
        bool showingPlaying = false;
        bool showingRecording = false;
        bool showingPatternMode = false;
        torq::Rectangle<int> timeArea;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Bar)
    };

    /** Selection and View, each with its start, end and duration. A click on the panel calls onClick. */
    class SelectionPanel final : public torq::Component,
                                 public torq::SettableTooltipClient
    {
    public:
        SelectionPanel();

        /** Empty ranges show dashes. Times show a session's timecode when it has one. */
        void set (torq::Range<torq::int64> selection, torq::Range<torq::int64> view, double sampleRate, const TimeFormat::Timecode& timecode = {});

        /** The text in a cell: row 0 is Selection, 1 View; column 0 Start, 1 End, 2 Duration. */
        torq::String getCell (int row, int column) const     { return cells[(size_t) row][(size_t) column]; }

        std::function<void()> onClick;

        void paint (torq::Graphics&) override;
        void mouseUp (const torq::MouseEvent&) override;

        static torq::String format (torq::int64 frames, double sampleRate);

    private:
        std::array<std::array<torq::String, 3>, 2> cells;
    };
}
