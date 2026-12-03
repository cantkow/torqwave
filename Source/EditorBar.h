#pragma once

#include <torq/TorqHeader.h>
#include "WaveformView.h"

/** The strip under the file editor. On the left, the tools: Time, Box, Lasso and Brush Selection,
    the one in hand lit, and Heal, on when there is something in the spectrogram to heal. Then the
    times: the cursor, the selection (start, end and length) and the view (start and end); a click
    on the cursor's runs Go to Time, on the selection's Set Selection. Fields that don't fit are
    left out from the right. On the right, the zoom controls, horizontal (out, in, the whole file)
    and vertical (out, in, back to full scale) with the vertical zoom shown between them. Each
    button runs its command, so it does what the menu item and keys do. */
class EditorBar final : public torq::Component,
                        public torq::SettableTooltipClient,
                        private torq::Timer,
                        private torq::ChangeListener
{
public:
    struct Commands
    {
        int zoomOut = 0, zoomIn = 0, zoomFit = 0;
        int verticalOut = 0, verticalIn = 0, verticalReset = 0;
        int goToTime = 0, setSelection = 0;
        int timeTool = 0, boxTool = 0, lassoTool = 0, brushTool = 0, heal = 0;
        int handTool = 0;
    };

    /** The tool buttons, left to right. */
    enum class Tool { time, box, lasso, brush, heal, hand };

    EditorBar (torq::ApplicationCommandManager&, WaveformView&, const AudioDocument&, Commands);
    ~EditorBar() override;

    /** Runs a button's command; by default through the command manager. */
    std::function<void (int commandId)> run;

    torq::TextButton& getButton (int commandId);
    torq::Button& getToolButton (Tool);

    /** The vertical zoom as shown, e.g. "1x" or "8x". */
    static torq::String verticalText (double zoom);
    torq::String getShownVertical() const              { return shownVertical; }

    /** A time field as shown: its name, its text, and where it is (empty when it doesn't fit). */
    struct Field
    {
        torq::String name, text;
        int command = 0;                 // run when it is clicked, or 0
        torq::Rectangle<int> bounds;
    };

    const std::vector<Field>& getFields() const        { return fields; }

    void mouseUp (const torq::MouseEvent&) override;
    void mouseMove (const torq::MouseEvent&) override;
    void mouseExit (const torq::MouseEvent&) override;

    /** The tooltips again, after a key change. */
    void refreshTooltips();

    void paint (torq::Graphics&) override;
    void resized() override;

    static constexpr int height = 24;

private:
    class ToolButton;

    void timerCallback() override;
    void changeListenerCallback (torq::ChangeBroadcaster*) override   { refreshTooltips(); }
    void update();
    void layOutFields();
    torq::Rectangle<int> verticalReadout() const;

    torq::ApplicationCommandManager& commands;
    WaveformView& view;
    const AudioDocument& document;
    Commands ids;
    torq::OwnedArray<torq::TextButton> horizontal, vertical;
    torq::OwnedArray<ToolButton> tools;
    torq::String shownVertical;
    std::vector<Field> fields;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditorBar)
};
