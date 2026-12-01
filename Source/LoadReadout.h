#pragma once

#include <torq/TorqHeader.h>

/** The audio callback's load and the dropouts counted since the readout was last clicked, in the
    status line: "Load 12%  |  0 dropouts" (the device's, and blocks a track's plug-ins were silent). It turns red while the load is over 80% or there have
    been dropouts; clicking it starts the count again. */
class LoadReadout final : public torq::Component,
                          public torq::SettableTooltipClient,
                          private torq::Timer
{
public:
    struct Reading
    {
        double load = 0.0;   // 0 to 1: the share of each callback's time spent processing
        int dropouts = 0;    // under- and overruns since the device was opened
        int skipped = 0;     // blocks a track's plug-ins played silence, their chain being changed; counted as dropouts
    };

    explicit LoadReadout (std::function<Reading()> read);

    /** Reads again and repaints when the text changes (done 4 times a second). */
    void refresh();

    torq::String getText() const                  { return text; }
    bool isWarning() const noexcept               { return warning; }
    int getDropouts() const noexcept              { return shownDropouts; }

    /** Counts dropouts from now (a click does this). */
    void resetDropouts();

    void paint (torq::Graphics&) override;
    void mouseDown (const torq::MouseEvent&) override;

private:
    void timerCallback() override                 { refresh(); }

    std::function<Reading()> read;
    int baseline = 0, lastCount = 0, shownDropouts = 0;
    torq::String text;
    bool warning = false;

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoadReadout)
};
