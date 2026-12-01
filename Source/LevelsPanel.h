#pragma once

#include <torq/TorqHeader.h>

/** The Levels panel: what goes to the outputs as two long bars on a dB scale from -60 to 0, each
    with a falling peak hold, the highest peak since the last reset in numbers, and a clip light.
    The bars run across a wide panel and up a tall one (docked at a side). Click to reset the
    peaks and lights. */
class LevelsPanel final : public torq::Component,
                          public torq::SettableTooltipClient,
                          private torq::Timer
{
public:
    /** The peaks of the left and right channels since the last call. */
    std::function<std::pair<float, float>()> readPeaks;

    LevelsPanel();

    /** Takes in a pair of peaks, as each tick of the timer does. */
    void take (float left, float right);

    /** The highest peak of a channel since the reset, as shown: "-12.3", "-inf" or "+0.4". */
    torq::String readout (int channel) const;
    bool isClipped (int channel) const              { return clipped[channel]; }
    void reset();

    /** Where a level in dB sits across a bar of this width (-60 dB and below at 0, 0 dB at the end). */
    static float xFor (float decibels, float width);

    static constexpr float floorDb = -60.0f;

    /** Taller than wide: the bars stand side by side and fill upwards. */
    bool isVertical() const noexcept                    { return getHeight() > getWidth(); }

    void paint (torq::Graphics&) override;
    void mouseDown (const torq::MouseEvent&) override   { reset(); }

private:
    void timerCallback() override;
    void paintAcross (torq::Graphics&);
    void paintUp (torq::Graphics&);

    float level[2] {}, hold[2] {}, highest[2] {};
    int holdTicks[2] {};
    bool clipped[2] {};

    TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LevelsPanel)
};
