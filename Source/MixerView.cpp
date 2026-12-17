#include "MixerView.h"
#include "MultitrackView.h"
#include "SurroundPad.h"
#include "Surround.h"
#include "Theme.h"
#include "TrackColours.h"

namespace
{
    // The theme's colours, read as they are when painting.
    const torq::Colour& background = Theme::canvas;
    const torq::Colour& stripColour = Theme::surface;
    const torq::Colour& busColour = Theme::base;
    const torq::Colour& folderColour = Theme::raised;

    /** How far up a meter a level (gain) reaches: -60 dB at the bottom, +6 dB at the top. */
    float meterProportion (float gain)
    {
        const auto db = torq::Decibels::gainToDecibels (gain, -60.0f);
        return torq::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
    }
}

//==============================================================================
/** Two bars, left and right, holding each peak and letting it fall back. */
class MixerView::Meter final : public torq::Component,
                                public torq::SettableTooltipClient
{
public:
    void push (float left, float right)
    {
        const float both[] { left, right };
        push (both, 2);
    }

    /** Takes in the newest peaks of its channels (2, a 5.1 master's 6 or a 7.1 master's 8). */
    void push (const float* peaks, int count)
    {
        // Falls by about 4 dB a tick at 30 a second: from full scale to silence in half a second.
        constexpr float fall = 0.63f;

        for (int ch = 0; ch < torq::jmin (count, channels); ++ch)
        {
            shown[ch] = torq::jmax (peaks[ch], shown[ch] * fall);
            if (peaks[ch] >= holds[ch])
            {
                holds[ch] = peaks[ch];
                holdTicks[ch] = 30;
            }
            else if (holdTicks[ch] > 0)
            {
                --holdTicks[ch];
            }
            else
            {
                holds[ch] *= 0.92f;
                if (holds[ch] < 0.001f)
                    holds[ch] = 0.0f;
            }
            clipped = clipped || peaks[ch] >= 1.0f;
        }

        repaint();
    }

    bool hasClipped() const noexcept                { return clipped; }

    void clearClip()
    {
        std::fill (std::begin (holds), std::end (holds), 0.0f);
        std::fill (std::begin (holdTicks), std::end (holdTicks), 0);
        if (std::exchange (clipped, false))
            repaint();
    }

    /** Two bars, or named multichannel bars (up to 16 ch for 9.1.6) for a surround/spatial master. */
    void setChannels (int count, Surround::Layout targetLayout = Surround::Layout::stereo)
    {
        const bool validMulti = (count == 6 || count == 8 || count == 10 || count == 12 || count == 16);
        count = validMulti ? count : 2;
        const auto nextLayout = validMulti ? targetLayout : Surround::Layout::stereo;

        if (count == channels && nextLayout == layout)
            return;

        channels = count;
        layout = nextLayout;
        std::fill (std::begin (shown), std::end (shown), 0.0f);
        std::fill (std::begin (holds), std::end (holds), 0.0f);
        std::fill (std::begin (holdTicks), std::end (holdTicks), 0);
        repaint();
    }

    int getChannels() const noexcept                { return channels; }
    float getShown (int channel) const              { return shown[torq::jlimit (0, channels - 1, channel)]; }

    void paint (torq::Graphics& g) override
    {
        const auto light = Theme::current().light;
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (Theme::inset);
        g.fillRoundedRectangle (bounds, 2.5f);

        const auto named = channels > 2;
        const auto labels = named ? 12 : 0;
        const auto height = getHeight() - labels;
        const auto barWidth = torq::jmax (2, (getWidth() - 1 - channels) / channels);

        // Faint dB reference guide lines across the meter trough (-6, -12, -24, -48 dB).
        for (float db : { -6.0f, -12.0f, -24.0f, -48.0f })
        {
            const auto gy = (float) height * (1.0f - meterProportion (torq::Decibels::decibelsToGain (db)));
            g.setColour (Theme::overlay.withAlpha (light ? 0.10f : 0.08f));
            g.fillRect (1.0f, gy, (float) getWidth() - 2.0f, 1.0f);
        }

        const auto yMinus6 = (float) height * (1.0f - meterProportion (torq::Decibels::decibelsToGain (-6.0f)));

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto x = (float) (1 + ch * (barWidth + 1));
            const auto level = (float) height * meterProportion (shown[ch]);
            const auto top = (float) height - level;

            if (level > 0.5f)
            {
                const auto lowTop = torq::jmax (top, yMinus6);
                if ((float) height > lowTop)
                {
                    g.setGradientFill (torq::ColourGradient (Theme::meterLow, 0.0f, (float) height,
                                                             Theme::meterMid, 0.0f, yMinus6, false));
                    g.fillRect (torq::Rectangle<float> (x, lowTop, (float) barWidth, (float) height - lowTop));
                }

                if (top < yMinus6)
                {
                    g.setColour (Theme::meterHigh);
                    g.fillRect (torq::Rectangle<float> (x, top, (float) barWidth, yMinus6 - top));
                }

                // Subtle LED segment dividers over the illuminated bar.
                g.setColour (Theme::inset.withAlpha (0.28f));
                for (float sy = (float) height - 3.0f; sy > top; sy -= 3.0f)
                    g.fillRect (x, sy, (float) barWidth, 0.8f);
            }

            // Crisp peak-hold cap line.
            if (holds[ch] > 0.002f)
            {
                const auto hy = (float) height - (float) height * meterProportion (holds[ch]);
                g.setColour (holds[ch] >= 1.0f ? Theme::danger : Theme::textStrong.withAlpha (light ? 0.85f : 0.92f));
                g.fillRect (torq::Rectangle<float> (x, torq::jlimit (1.0f, (float) height - 1.5f, hy - 0.75f), (float) barWidth, 1.5f));
            }

            if (named)
            {
                g.setColour (Theme::dimText);
                g.setFont (channels > 10 ? 7.5f : 9.0f);
                const auto chLabel = Surround::layoutChannels (layout) == channels
                                         ? Surround::channelName (layout, ch)
                                         : Surround::channelName (channels, ch);
                g.drawText (chLabel,
                            torq::Rectangle<float> (x - 2.0f, (float) height, (float) barWidth + 4.0f, (float) labels), torq::Justification::centred, false);
            }
        }

        // 0 dB line, and glowing red cap once anything clipped (click to clear).
        const auto zero = (float) height * (1.0f - meterProportion (1.0f));
        if (clipped && ! light)
        {
            g.setColour (Theme::danger.withAlpha (0.32f));
            g.fillRect (0.0f, zero - 3.5f, (float) getWidth(), 6.0f);
        }
        g.setColour (clipped ? Theme::danger : Theme::dimText.withAlpha (0.7f));
        g.fillRect (1.0f, zero - (clipped ? 2.0f : 0.5f), (float) getWidth() - 2.0f, clipped ? 3.0f : 1.0f);

        g.setColour (Theme::line.withAlpha (0.85f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 2.5f, 1.0f);
    }

    void mouseDown (const torq::MouseEvent&) override
    {
        clipped = false;
        repaint();
    }

private:
    float shown[Surround::maxPlayedChannels] {};
    float holds[Surround::maxPlayedChannels] {};
    int holdTicks[Surround::maxPlayedChannels] {};
    int channels = 2;
    Surround::Layout layout = Surround::Layout::stereo;
    bool clipped = false;
};

//==============================================================================
class MixerView::Strip final : public torq::Component
{
public:
    /** A track's or bus's strip, or the master's (id 0). */
    Strip (MixerView& v, torq::uint32 id) : trackId (id), view (v)
    {
        name.setJustificationType (torq::Justification::centred);
        name.setFont (torq::FontOptions (13.0f, torq::Font::bold));
        name.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (name);
        addAndMakeVisible (meter);
        addAndMakeVisible (readout);
        readout.setJustificationType (torq::Justification::centred);
        readout.setFont (torq::FontOptions (11.0f));

        if (trackId == 0)
        {
            name.setText ("Master", torq::dontSendNotification);
            meter.setTooltip ("What goes to the outputs, after the effects rack. Click to clear clip light.");
            return;
        }

        meter.setTooltip ("Track output meter (post-fader). Click to clear clip light.");

        fader.setSliderStyle (torq::Slider::LinearVertical);
        fader.setScrollWheelEnabled (true);
        fader.setTextBoxStyle (torq::Slider::NoTextBox, true, 0, 0);
        fader.setRange (-60.0, 12.0, 0.1);
        fader.setSkewFactorFromMidPoint (-12.0);
        fader.setDoubleClickReturnValue (true, 0.0);
        // Double-click the readout to type a volume.
        readout.setEditable (false, true, false);
        readout.setTooltip ("Double-click to type a volume, -60 to +12 dB");
        readout.onEditorShow = [this]
        {
            if (auto* e = readout.getCurrentTextEditor())
            {
                e->setText (torq::String (fader.getValue(), 1), false);
                e->selectAll();
                e->setJustification (torq::Justification::centred);
            }
        };
        readout.onTextChange = [this]
        {
            if (const auto typed = parseVolume (readout.getText()); typed.has_value() && fader.isEnabled())
            {
                fader.setValue (*typed, torq::dontSendNotification);
                edit ("Track Volume", false, [volume = *typed] (SessionTrack& t) { t.gainDb = volume; });
            }

            readout.setText (torq::String (fader.getValue(), 1) + " dB", torq::dontSendNotification);
        };

        // While its track writes automation and the session plays, the fader and pan write their
        // envelopes, as the track header's controls do.
        fader.onValueChange = [this]
        {
            const auto db = (float) fader.getValue();
            readout.setText (torq::String (db, 1) + " dB", torq::dontSendNotification);

            if (! record ({ AutomationParameter::volume }, { db }))
                edit ("Track Volume", true, [db] (SessionTrack& t) { t.gainDb = db; });
        };
        fader.onDragEnd = [this] { finishRecording (AutomationParameter::volume); };

        pan.setSliderStyle (torq::Slider::RotaryHorizontalVerticalDrag);
        pan.setTextBoxStyle (torq::Slider::NoTextBox, true, 0, 0);
        pan.setScrollWheelEnabled (true);
        pan.setRange (-100.0, 100.0, 1.0);
        pan.setDoubleClickReturnValue (true, 0.0);
        pan.setTooltip ("Pan (drag or scroll; double-click to centre)");
        Theme::follow (pan, torq::Slider::rotarySliderFillColourId, Theme::accent);
        pan.textFromValueFunction = [] (double value)
        {
            return value == 0.0 ? torq::String ("C") : torq::String (std::abs ((int) value)) + (value < 0.0 ? " L" : " R");
        };
        pan.onValueChange = [this]
        {
            repaint();
            const auto p = (float) pan.getValue() / 100.0f;

            if (! record ({ AutomationParameter::pan }, { p }))
            {
                const bool sp = view.engine.session.getState()->spatial;
                edit ("Track Pan", true, [p, sp] (SessionTrack& t)
                {
                    t.pan = p;
                    if (sp)
                        t.surroundPan.x = p;
                });
            }
        };
        pan.onDragEnd = [this] { finishRecording (AutomationParameter::pan); };
        pan.updateText();   // the text box was made before textFromValueFunction: show "C", not "0"

        // A 5.1, 7.1, or 3D spatial master's controls: the point, the width and the LFE's share.
        surroundPad.onChange = [this] (const SurroundPan& p, bool dragging)
        {
            const bool sp = view.engine.session.getState()->spatial;
            const bool recorded = sp
                ? record ({ AutomationParameter::surroundX, AutomationParameter::surroundY, AutomationParameter::surroundZ }, { p.x, p.y, p.z })
                : record ({ AutomationParameter::surroundX, AutomationParameter::surroundY }, { p.x, p.y });
            if (! recorded)
                edit ("Surround Pan", dragging, [x = p.x, y = p.y, z = p.z] (SessionTrack& t)
                {
                    t.surroundPan.x = x;
                    t.surroundPan.y = y;
                    t.surroundPan.z = z;
                });
        };
        surroundPad.onRelease = [this] { finishRecording (AutomationParameter::surroundX); };

        for (auto* s : { &width, &lfe })
        {
            s->setSliderStyle (torq::Slider::LinearBar);
            s->setScrollWheelEnabled (true);
            Theme::follow (*s, torq::Slider::trackColourId, Theme::lineStrong);
        }

        width.setRange (0.0, 100.0, 1.0);
        width.setDoubleClickReturnValue (true, 100.0);
        width.setTooltip ("Surround width: how far apart its left and right channels play (0: together, as mono)");
        width.textFromValueFunction = [] (double value) { return "W " + torq::String ((int) value) + "%"; };
        width.onValueChange = [this]
        {
            const auto w = (float) width.getValue() / 100.0f;

            if (! record ({ AutomationParameter::surroundWidth }, { w }))
                edit ("Surround Width", true, [w] (SessionTrack& t) { t.surroundPan.width = w; });
        };
        width.onDragEnd = [this] { finishRecording (AutomationParameter::surroundWidth); };

        // The far left is off; otherwise -60 to +10 dB.
        lfe.setRange (-61.0, (double) SurroundPan::maxLfeDb, 1.0);
        lfe.setDoubleClickReturnValue (true, -61.0);
        lfe.setTooltip ("How much also goes to the LFE (far left: none)");
        lfe.textFromValueFunction = [] (double value)
        {
            return value < -60.0 ? torq::String ("LFE off") : "LFE " + torq::String ((int) value) + " dB";
        };
        lfe.onValueChange = [this]
        {
            const auto db = lfe.getValue() < -60.0 ? SurroundPan::lfeOff : (float) lfe.getValue();

            if (! record ({ AutomationParameter::lfe }, { torq::jmax (-60.0f, db) }))
                edit ("LFE Level", true, [db] (SessionTrack& t) { t.surroundPan.lfeDb = db; });
        };
        lfe.onDragEnd = [this] { finishRecording (AutomationParameter::lfe); };

        width.updateText();
        lfe.updateText();

        for (auto* c : std::initializer_list<torq::Component*> { &surroundPad, &width, &lfe })
            addChildComponent (c);

        for (auto* b : { &mute, &solo })
        {
            b->setClickingTogglesState (true);
            Theme::follow (*b, torq::TextButton::buttonOnColourId, b == &mute ? Theme::danger : Theme::warn);
        }

        polarity.setClickingTogglesState (true);
        Theme::follow (polarity, torq::TextButton::buttonOnColourId, Theme::warn);
        polarity.setColour (torq::TextButton::textColourOnId, torq::Colours::black);
        polarity.setTooltip ("Invert polarity: turn the track's output upside down, after its effects");
        polarity.onClick = [this]
        {
            const auto on = polarity.getToggleState();
            edit (on ? "Invert Polarity" : "Restore Polarity", false, [on] (SessionTrack& t) { t.invertPolarity = on; });
        };

        mute.setConnectedEdges (torq::Button::ConnectedOnRight);
        polarity.setConnectedEdges (torq::Button::ConnectedOnLeft | torq::Button::ConnectedOnRight);
        solo.setConnectedEdges (torq::Button::ConnectedOnLeft);

        mute.setTooltip ("Mute");
        solo.setTooltip ("Solo: play only soloed tracks (click multiple tracks or folders to solo together; Alt-click for exclusive solo)");
        mute.onClick = [this]
        {
            const auto on = mute.getToggleState();
            auto next = *view.engine.session.getState();
            if (SessionEdits::setTrackMute (next, trackId, on))
                view.engine.session.apply (std::move (next), on ? "Mute" : "Unmute", false);
        };
        solo.onClick = [this]
        {
            const auto on = solo.getToggleState();
            const auto mods = torq::ModifierKeys::getCurrentModifiers();
            auto next = *view.engine.session.getState();
            if (SessionEdits::setTrackSolo (next, trackId, on, mods.isAltDown()))
                view.engine.session.apply (std::move (next), on ? "Solo" : "Unsolo", false);
        };

        instrumentButton.setTooltip ("Click to open this track's instrument window; right-click to swap");
        Theme::follow (instrumentButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        instrumentButton.onClick = [this]
        {
            if (view.engine.getTrackEffects().getInstrument (trackId) != nullptr && view.onOpenInstrument != nullptr)
                view.onOpenInstrument (trackId);
            else if (view.onInstrumentMenu != nullptr)
                view.onInstrumentMenu (trackId, instrumentButton);
        };
        instrumentButton.addMouseListener (this, false);
        addChildComponent (instrumentButton);

        fxButton.setTooltip ("Open track effects rack (add, swap, bypass, reorder, remove)");
        Theme::follow (fxButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        fxButton.onClick = [this]
        {
            if (view.onFxMenu != nullptr && trackId != 0)
                view.onFxMenu (trackId, fxButton);
        };
        addChildComponent (fxButton);

        for (auto* b : { &mute, &solo, &polarity, &fxButton })
            Theme::markGhost (*b);

        for (auto* c : std::initializer_list<torq::Component*> { &fader, &pan, &mute, &polarity, &solo })
            addAndMakeVisible (c);
    }

    /** Shows the track as it is; the frame is where an automated volume or pan is read. */
    void update (const SessionTrack& t, int index, torq::int64 frame)
    {
        isBus = t.isBus;

        // A folder's strip: its volume, mute and solo, which act on what is in it; no audio to meter.
        if (std::exchange (isFolder, t.isControl()) != t.isControl())   // a folder or VCA: no audio
        {
            pan.setVisible (! isFolder);
            meter.setVisible (! isFolder);
            polarity.setVisible (! isFolder);
        }

        // The master's strip: no pan or solo (the whole mix goes through it).
        pan.setVisible (! isFolder && ! t.isMaster);
        solo.setVisible (! t.isMaster);

        const auto showInst = t.isInstrument && ! isFolder && ! t.isMaster;
        const auto* instPlugin = showInst ? view.engine.getTrackEffects().getInstrument (trackId) : nullptr;
        const auto instChanged = instrumentButton.isVisible() != showInst;
        instrumentButton.setVisible (showInst);
        if (showInst)
        {
            instrumentButton.setButtonText (instPlugin != nullptr ? instPlugin->getName() : torq::String ("+ Inst"));
            instrumentButton.setToggleState (instPlugin != nullptr, torq::dontSendNotification);
            instrumentButton.setTooltip (instPlugin != nullptr
                                             ? "Open " + instPlugin->getName() + " window (right-click to swap)"
                                             : "Choose an instrument for this track");
        }
        if (instChanged)
            resized();

        const auto showFx = ! isFolder && ! t.isMaster && trackId != 0;
        const auto fxChanged = fxButton.isVisible() != showFx;
        fxButton.setVisible (showFx);
        if (showFx)
        {
            auto& te = view.engine.getTrackEffects();
            const auto* inst = te.getInstrument (trackId);
            int fxCount = 0;
            for (int i = 0; i < te.getNumSlots (trackId); ++i)
                if (auto* p = te.getPlugin (trackId, i); p != nullptr && p != inst)
                    ++fxCount;
            const auto label = fxCount > 0 ? ("FX " + torq::String (fxCount)) : torq::String ("FX");
            if (fxButton.getButtonText() != label)
                fxButton.setButtonText (label);
            if (fxButton.getToggleState() != (fxCount > 0))
                fxButton.setToggleState (fxCount > 0, torq::dontSendNotification);
        }
        if (fxChanged)
            resized();

        const auto curState = view.engine.session.getState();
        colour = TrackColours::of (t, index);
        name.setText (t.name, torq::dontSendNotification);
        mute.setToggleState (t.mute, torq::dontSendNotification);
        solo.setToggleState (t.solo, torq::dontSendNotification);
        polarity.setToggleState (t.invertPolarity, torq::dontSendNotification);

        const bool inheritedMute = ! t.mute && curState->isMuted (t);
        const bool hasChildSolo = ! t.solo && curState->hasSoloedMember (t);

        if (inheritedMute)
        {
            mute.setColour (torq::TextButton::buttonColourId, Theme::danger.withAlpha (0.55f));
            mute.setTooltip ("Muted by folder or VCA (click to mute this track directly)");
        }
        else
        {
            mute.setColour (torq::TextButton::buttonColourId, getLookAndFeel().findColour (torq::TextButton::buttonColourId));
            mute.setTooltip (t.mute ? "Muted (click to unmute)" : "Mute");
        }

        if (hasChildSolo)
            solo.setColour (torq::TextButton::buttonColourId, Theme::warn.withAlpha (0.48f));
        else
            solo.setColour (torq::TextButton::buttonColourId, getLookAndFeel().findColour (torq::TextButton::buttonColourId));

        name.setColour (torq::Label::textColourId, curState->isMuted (t) ? Theme::dimText : Theme::text);
        solo.setTooltip (hasChildSolo ? "Some tracks in this folder are soloed. Click to solo all tracks in this folder."
                                      : (t.soloSafe ? "Solo: play only soloed tracks (this track is solo safe and always plays)"
                                                    : "Solo: play only soloed tracks (click multiple tracks or folders to solo together; Alt-click for exclusive solo)"));
        soloSafe = t.soloSafe;

        // An automated control follows its envelope, unless the track writes automation.
        const auto volumeAutomated = t.follows (AutomationParameter::volume), panAutomated = t.follows (AutomationParameter::pan);
        const auto writes = view.writer != nullptr && t.writesAutomation();
        fader.setEnabled (! volumeAutomated || writes);
        readout.setEditable (false, trackId != 0 && ! volumeAutomated, false);
        pan.setEnabled (! panAutomated || writes);
        const torq::String writeTip = writes ? "; move it while playing to write automation (" + automationModeName (t.automationMode) + ")" : "";
        fader.setTooltip ((t.isFolder ? torq::String ("Folder volume: added to the volume of each track and bus in it")
                                    : t.isVca ? torq::String ("VCA volume: added to the volume of each track and bus that has joined it")
                                    : volumeAutomated ? torq::String ("Volume follows its envelope") : torq::String ("Volume")) + writeTip);
        pan.setTooltip ((panAutomated ? torq::String ("Pan follows its envelope") : torq::String ("Pan")) + writeTip);

        const auto db = t.valueAt (AutomationParameter::volume, frame);

        if (! fader.isMouseButtonDown())
            fader.setValue (db, torq::dontSendNotification);

        if (! pan.isMouseButtonDown())
            pan.setValue (std::round (t.valueAt (AutomationParameter::pan, frame) * 100.0f), torq::dontSendNotification);

        if (! readout.isBeingEdited())
            readout.setText (torq::String (db, 1) + " dB", torq::dontSendNotification);

        // The surround controls, in a surround or 3D spatial master; a 5.1 or 7.1 track has neither them nor a pan.
        const auto showSurround = (curState->surround || curState->spatial) && ! isFolder && ! t.isWide();
        pan.setEnabled ((! panAutomated || writes) && ! t.isWide());

        if (t.isWide())
            pan.setTooltip (torq::String (t.sevenOne ? "A 7.1" : "A 5.1") + " track plays its channels to their own speakers: it has no pan");

        if (surroundPad.isVisible() != showSurround)
        {
            for (auto* c : std::initializer_list<torq::Component*> { &surroundPad, &width, &lfe })
                c->setVisible (showSurround);

            resized();
        }

        // Each part that follows an envelope shows its value at the playhead and can't be set.
        const auto& envelopes = t.surroundEnvelopes;
        const auto reads = t.readsAutomation();
        const auto pointAutomated = reads && (! envelopes[0].isEmpty() || ! envelopes[1].isEmpty());
        const auto widthAutomated = reads && ! envelopes[2].isEmpty(), lfeAutomated = reads && ! envelopes[3].isEmpty();
        // While automation is being written they stay live, to record into their envelopes.
        const auto now = t.surroundPanAt (frame);
        const auto writing = writes;
        surroundPad.setEnabled (! pointAutomated || writing);
        width.setEnabled (! widthAutomated || writing);
        lfe.setEnabled (! lfeAutomated || writing);
        surroundPad.setTooltip ((pointAutomated && ! writing ? "Where it plays in the surround master follows its envelopes"
                                                             : "Where it plays in the surround master: drag the point, double-click to put it back in front")
                                + writeTip);
        width.setTooltip ((widthAutomated && ! writing ? "Surround width follows its envelope"
                                                       : "Surround width: how far apart its left and right channels play (0: together, as mono)")
                          + writeTip);
        lfe.setTooltip ((lfeAutomated && ! writing ? "The LFE's share follows its envelope" : "How much also goes to the LFE (far left: none)") + writeTip);

        surroundPad.setSevenOne (curState->sevenOne || curState->spatial);
        surroundPad.setSpatialMode (curState->spatial);

        if (! surroundPad.isMouseButtonDown())
            surroundPad.setPan (now);

        if (! width.isMouseButtonDown())
            width.setValue (std::round (now.width * 100.0f), torq::dontSendNotification);

        if (! lfe.isMouseButtonDown())
            lfe.setValue (now.lfeDb > SurroundPan::lfeOff ? std::round (now.lfeDb) : -61.0, torq::dontSendNotification);

        const MixScene::Strip mixSnap { trackId, t.gainDb, t.pan, t.surroundPan,
                                        t.mute, t.solo, t.invertPolarity, t.sends };
        if (mixSynced && ! (mixSnap == lastMix))
        {
            meter.clearClip();
            if (view.master != nullptr)
                view.master->meter.clearClip();
        }
        lastMix = mixSnap;
        mixSynced = true;

        checkEffectsEdits (view.engine.session.getTrackEffectsEdits (trackId));

        repaint();
    }

    void checkEffectsEdits (torq::uint32 edits)
    {
        if (fxSynced && edits != lastFxEdits)
        {
            meter.clearClip();
            if (view.master != nullptr)
                view.master->meter.clearClip();
        }
        lastFxEdits = edits;
        fxSynced = true;
    }

    void paint (torq::Graphics& g) override
    {
        const auto light = Theme::current().light;
        const auto bg = trackId == 0 ? Theme::hover : isBus ? busColour : isFolder ? folderColour : stripColour;
        g.setGradientFill (torq::ColourGradient (bg.brighter (light ? 0.02f : 0.03f), 0.0f, 0.0f,
                                                 bg.darker (light ? 0.02f : 0.06f), 0.0f, (float) getHeight(), false));
        g.fillAll();

        const auto topStripe = trackId == 0 ? Theme::brandOrange() : colour;
        g.setColour (topStripe);
        g.fillRect (0, 0, getWidth() - 1, 3);
        g.setGradientFill (torq::ColourGradient (topStripe.withAlpha (light ? 0.10f : 0.14f), 0.0f, 3.0f,
                                                 topStripe.withAlpha (0.0f), 0.0f, 24.0f, false));
        g.fillRect (0, 3, getWidth() - 1, 21);

        if (trackId == 0)
        {
            g.setColour (Theme::brandOrange());
            g.fillRect (0, 0, 2, getHeight());
        }

        // Recessed pan value readout beside the rotary pan dial.
        if (pan.isVisible() && ! pan.getBounds().isEmpty() && trackId != 0)
        {
            const auto pr = torq::Rectangle<int> (pan.getRight() + 4, pan.getY(), getWidth() - pan.getRight() - 10, pan.getHeight());
            if (pr.getWidth() >= 18)
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                g.drawFittedText (pan.getTextFromValue (pan.getValue()), pr, torq::Justification::centredLeft, 1, 0.85f);
            }
        }

        // Recessed console switch well behind M / polarity / S cluster.
        if (trackId != 0 && ! isFolder && mute.isVisible() && ! mute.getBounds().isEmpty())
        {
            const auto cluster = mute.getBounds().getUnion (polarity.isVisible() ? polarity.getBounds() : mute.getBounds())
                                     .getUnion (solo.isVisible() ? solo.getBounds() : mute.getBounds()).toFloat();
            g.setColour ((light ? Theme::base.darker (0.04f) : Theme::inset).withAlpha (0.85f));
            g.fillRoundedRectangle (cluster, 4.0f);
            g.setColour (Theme::line.withAlpha (0.75f));
            g.drawRoundedRectangle (cluster.reduced (0.5f), 4.0f, 1.0f);
        }

        // Printed dB scale graticule beside the vertical console fader when strip width and height allow.
        if (trackId != 0 && fader.isVisible() && fader.getHeight() >= 72 && fader.getX() >= 18)
        {
            const auto fb = fader.getBounds().toFloat();
            const auto padY = torq::jlimit (10.0f, 13.0f, fb.getHeight() * 0.14f) * 0.5f + 2.0f;
            const auto topY = fb.getY() + padY;
            const auto botY = torq::jmax (topY + 1.0f, fb.getBottom() - padY);
            g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 8.0f, torq::Font::plain));
            for (double db : { 6.0, 0.0, -12.0, -36.0 })
            {
                const auto p = (float) fader.valueToProportionOfLength (db);
                const auto ty = botY - p * (botY - topY);
                g.setColour (db == 0.0 ? Theme::accentLight : Theme::dimText.withAlpha (0.78f));
                const auto lbl = db > 0.0 ? "+6" : (db == 0.0 ? "0" : torq::String ((int) db));
                g.drawText (lbl, torq::Rectangle<float> (2.0f, ty - 5.0f, fb.getX() - 4.0f, 10.0f), torq::Justification::centredRight, false);
            }
        }

        // Recessed channel scribble well behind the dB readout at the bottom of the strip.
        if (readout.isVisible() && ! readout.getBounds().isEmpty())
        {
            const auto rr = readout.getBounds().toFloat();
            g.setColour (light ? Theme::inset : Theme::inset.darker (0.15f));
            g.fillRoundedRectangle (rr, 3.0f);
            g.setColour (topStripe.withAlpha (light ? 0.65f : 0.55f));
            g.fillRect (rr.getX() + 1.0f, rr.getY(), rr.getWidth() - 2.0f, 1.5f);
            g.setColour (Theme::line.withAlpha (0.75f));
            g.drawRoundedRectangle (rr.reduced (0.5f), 3.0f, 0.75f);
        }

        // Solo safe: a bar under the solo button, as in the track headers.
        if (soloSafe && trackId != 0)
        {
            g.setColour (Theme::warn);
            g.fillRect (solo.getX() + 3, solo.getBottom() + 1, solo.getWidth() - 6, 2);
        }

        g.setColour (Theme::line);
        g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
    }

    /** Right-click: solo safe and the colour. */
    torq::PopupMenu createMenu()
    {
        torq::PopupMenu menu;
        const auto* t = view.engine.session.getState()->findTrack (trackId);

        if (t == nullptr)
            return menu;

        menu.addItem ("Solo Safe", true, t->soloSafe, [this, safe = t->soloSafe]
        {
            edit (safe ? "Not Solo Safe" : "Solo Safe", false, [safe] (SessionTrack& track) { track.soloSafe = ! safe; });
        });

        torq::PopupMenu colours;
        colours.addItem ("Automatic", true, t->colour < 0, [this] { edit ("Track Colour", false, [] (SessionTrack& track) { track.colour = -1; }); });

        for (int c = 0; c < (int) TrackColours::palette.size(); ++c)
        {
            torq::PopupMenu::Item item (TrackColours::palette[(size_t) c].name);
            item.setTicked (t->colour == c);
            item.setColour (torq::Colour (TrackColours::palette[(size_t) c].argb));
            item.setAction ([this, c] { edit ("Track Colour", false, [c] (SessionTrack& track) { track.colour = c; }); });
            colours.addItem (std::move (item));
        }

        menu.addSubMenu ("Colour", colours);
        menu.addSeparator();
        addChannelStripItems (menu, view.engine, *view.channelStrips, trackId);

        if (view.addMidiLearnMenu != nullptr)
            view.addMidiLearnMenu (menu, trackId);

        return menu;
    }

    void mouseDown (const torq::MouseEvent& e) override
    {
        if (e.eventComponent == &instrumentButton && e.mods.isPopupMenu())
        {
            if (view.onInstrumentMenu != nullptr)
                view.onInstrumentMenu (trackId, instrumentButton);
            return;
        }
        if (trackId != 0 && e.mods.isPopupMenu())
            createMenu().showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        name.setBounds (r.removeFromTop (20));
        r.removeFromTop (4);
        const auto surround = surroundPad.isVisible();
        if (instrumentButton.isVisible())
        {
            instrumentButton.setBounds (r.removeFromTop (20));
            r.removeFromTop (4);
        }
        if (fxButton.isVisible() && ! surround)
        {
            fxButton.setBounds (r.removeFromTop (20));
            r.removeFromTop (4);
        }

        if (! surround)
            readout.setBounds (r.removeFromBottom (18));

        if (trackId == 0)
        {
            meter.setBounds (r.withSizeKeepingCentre (meter.getChannels() == 6 ? torq::jmin (r.getWidth(), 6 * 15 + 7) : 24, r.getHeight()));
            return;
        }

        auto panRow = r.removeFromTop (26);
        pan.setBounds (panRow.withSizeKeepingCentre (26, 26).translated (panRow.getWidth() >= 68 ? -12 : 0, 0));
        r.removeFromTop (4);
        auto buttons = r.removeFromTop (22);
        if (surround && fxButton.isVisible())
        {
            fxButton.setBounds (buttons.removeFromRight (36));
            buttons.removeFromRight (2);
        }
        const auto each = buttons.getWidth() / 3;
        mute.setBounds (buttons.removeFromLeft (each));
        polarity.setBounds (buttons.removeFromLeft (each));
        solo.setBounds (buttons);
        r.removeFromTop (6);

        // A 5.1 or 7.1 master's (wider) strip: the fader, meter and readout on the right, and on the left
        // the surround pad, as large a square as fits over the width and LFE sliders.
        if (surround)
        {
            auto right = r.removeFromRight (44);
            r.removeFromRight (6);
            readout.setBounds (right.removeFromBottom (18));
            right.removeFromBottom (4);
            meter.setBounds (right.removeFromRight (16));
            right.removeFromRight (4);
            fader.setBounds (right);

            lfe.setBounds (r.removeFromBottom (18));
            r.removeFromBottom (2);
            width.setBounds (r.removeFromBottom (18));
            r.removeFromBottom (4);
            const auto side = torq::jmin (r.getWidth(), r.getHeight());
            surroundPad.setBounds (r.withSizeKeepingCentre (side, side).withY (r.getY()));
            return;
        }

        meter.setBounds (r.removeFromRight (16));
        r.removeFromRight (3);
        if (r.getWidth() >= 48)
            r.removeFromLeft (16);   // room for the printed dB scale graticule (+6, 0, -12, -36)
        fader.setBounds (r);
    }

    const torq::uint32 trackId;
    Meter meter;
    torq::Slider fader, pan;
    SurroundPad surroundPad;
    torq::Slider width, lfe;
    torq::TextButton instrumentButton { "+ Inst" }, fxButton { "FX" }, mute { "M" }, solo { "S" }, polarity { torq::String (torq::CharPointer_UTF8 ("\xc3\x98")) };
    torq::Label readout;

private:
    /** A surround control moved: while automation is written and the session plays, it records
        into its envelopes (starting a pass, or going on with this control's); an automated control
        does nothing otherwise. False to edit the setting. */
    bool record (const std::vector<AutomationTarget>& parameters, const std::vector<float>& values)
    {
        auto& player = view.engine.getPlayer();
        const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session;

        if (auto* w = view.writer; w != nullptr)
        {
            if (w->isAutomationPassUnderWay (trackId, parameters.front()))
            {
                w->continueAutomationPass (trackId, parameters, player.getPositionFrames(), values);
                return true;
            }

            if (w->isWritingAutomation (trackId) && playing)
            {
                w->startAutomationPass (trackId, parameters, player.getPositionFrames(), values);
                return true;
            }
        }

        const auto* t = view.engine.session.getState()->findTrack (trackId);
        return t != nullptr && std::any_of (parameters.begin(), parameters.end(), [t] (auto& p) { return t->follows (p); });
    }

    /** The control was let go: its pass, if one is under way, ends. */
    void finishRecording (AutomationParameter p)
    {
        if (view.writer != nullptr)
            view.writer->releaseAutomationPass (trackId, p);
    }

    void edit (const torq::String& description, bool merge, const std::function<void (SessionTrack&)>& change)
    {
        auto next = *view.engine.session.getState();

        for (auto& t : next.tracks)
        {
            if (t.id == trackId)
            {
                const auto before = t;
                change (t);
                SessionEdits::followGroup (next, before);
                break;
            }
        }

        view.engine.session.apply (std::move (next), description, merge);
    }

    MixerView& view;
    torq::Colour colour;
    torq::Label name;
    bool isBus = false, isFolder = false, soloSafe = false;
    bool mixSynced = false, fxSynced = false;
    MixScene::Strip lastMix;
    torq::uint32 lastFxEdits = 0;
};

//==============================================================================
namespace
{
    /** A scene's button: a click recalls it, a right-click shows its menu. */
    class SceneButton final : public torq::TextButton
    {
    public:
        using TextButton::TextButton;
        std::function<void()> onRightClick;

        void mouseDown (const torq::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick != nullptr)
                onRightClick();
            else
                TextButton::mouseDown (e);
        }
    };
}

MixerView::MixerView (AudioEngine& e) : engine (e)
{
    storeScene = std::make_unique<torq::TextButton> ("Store Scene");
    storeScene->setTooltip ("Keep the mix as it is now (every volume, pan, mute, solo, polarity and send) as a scene to recall with one click");
    storeScene->onClick = [this]
    {
        auto next = *engine.session.getState();
        SessionEdits::storeScene (next);
        engine.session.apply (std::move (next), "Store Mixer Scene");
    };
    addAndMakeVisible (*storeScene);
    sceneViewport.setViewedComponent (&sceneList, false);
    sceneViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (sceneViewport);

    master = std::make_unique<Strip> (*this, 0);
    addAndMakeVisible (*master);
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (false, true);
    addAndMakeVisible (viewport);
    engine.session.addChangeListener (this);
    rebuild();
    startTimerHz (30);
}

MixerView::~MixerView()
{
    engine.session.removeChangeListener (this);
}

void MixerView::changeListenerCallback (torq::ChangeBroadcaster*)
{
    rebuild();
}

void MixerView::rebuild()
{
    const auto state = engine.session.getState();
    std::vector<std::pair<torq::uint32, bool>> tracks;
    std::vector<int> indices;

    // A strip for each audio/instrument track, bus, folder, and VCA (skipping dedicated Pattern tracks,
    // which route MIDI to real instrument tracks and have no audio channel of their own).
    for (size_t i = 0; i < state->tracks.size(); ++i)
    {
        const auto& t = state->tracks[i];
        if (t.isPattern)
            continue;
        tracks.emplace_back (t.id, t.isBus);
        indices.push_back ((int) i);
    }

    stripTrackIndices = std::move (indices);

    // Strips are made again only when tracks come, go or move; otherwise they are just updated.
    if (tracks != shownTracks)
    {
        shownTracks = tracks;
        strips.clear();

        for (auto& [id, bus] : tracks)
        {
            strips.push_back (std::make_unique<Strip> (*this, id));
            content.addAndMakeVisible (*strips.back());
        }

        resized();
    }

    const auto frame = engine.getPlayer().getPositionFrames();

    for (size_t i = 0; i < strips.size() && i < stripTrackIndices.size(); ++i)
    {
        const auto ti = stripTrackIndices[i];
        if (torq::isPositiveAndBelow (ti, (int) state->tracks.size()))
            strips[i]->update (state->tracks[(size_t) ti], ti, frame);
    }

    rebuildScenes (*state);

    // A multichannel master's meter shows all active channels up to 16 ch (9.1.6).
    const auto layout = state->masterLayout();
    const auto masterCh = state->masterChannels();
    if (std::exchange (shownChannels, masterCh) != masterCh || std::exchange (shownLayout, layout) != layout)
    {
        master->meter.setChannels (masterCh, layout);
        if (masterCh > 2)
            master->meter.setTooltip ("The " + Surround::layoutDisplayName (layout) + " master's " + torq::String (masterCh)
                                      + " channels as mixed, before any stereo fold-down");
        else
            master->meter.setTooltip ("What goes to the outputs, after the effects rack");
        resized();
        master->resized();
    }
}

MixerView::Strip* MixerView::findStrip (torq::uint32 trackId) const
{
    for (auto& s : strips)
        if (s->trackId == trackId)
            return s.get();

    return nullptr;
}

torq::Slider* MixerView::findFader (torq::uint32 trackId) const   { auto* s = findStrip (trackId); return s != nullptr ? &s->fader : nullptr; }
torq::Label* MixerView::findReadout (torq::uint32 trackId) const  { auto* s = findStrip (trackId); return s != nullptr && trackId != 0 ? &s->readout : nullptr; }

std::optional<float> MixerView::parseVolume (const torq::String& text)
{
    auto t = text.trim();

    if (t.endsWithIgnoreCase ("db"))
        t = t.dropLastCharacters (2).trimEnd();

    if (t.startsWithChar ('+'))
        t = t.substring (1);

    // Digits, one point and a leading minus only: no stray letters or empty text.
    if (t.isEmpty() || ! t.containsOnly ("-.0123456789") || t.lastIndexOfChar ('-') > 0 || t.indexOfChar ('.') != t.lastIndexOfChar ('.')
        || ! t.containsAnyOf ("0123456789"))
        return std::nullopt;

    const auto value = std::round (t.getDoubleValue() * 10.0) / 10.0;

    if (value < -60.0 || value > 12.0)
        return std::nullopt;

    return (float) value;
}

torq::Slider* MixerView::findPan (torq::uint32 trackId) const     { auto* s = findStrip (trackId); return s != nullptr ? &s->pan : nullptr; }
SurroundPad* MixerView::findSurroundPad (torq::uint32 trackId) const { auto* s = findStrip (trackId); return s != nullptr && trackId != 0 ? &s->surroundPad : nullptr; }
torq::Slider* MixerView::findSurroundWidth (torq::uint32 trackId) const { auto* s = findStrip (trackId); return s != nullptr && trackId != 0 ? &s->width : nullptr; }
torq::Slider* MixerView::findLfe (torq::uint32 trackId) const     { auto* s = findStrip (trackId); return s != nullptr && trackId != 0 ? &s->lfe : nullptr; }
torq::Button* MixerView::findMute (torq::uint32 trackId) const    { auto* s = findStrip (trackId); return s != nullptr ? &s->mute : nullptr; }
torq::Button* MixerView::findPolarity (torq::uint32 trackId) const { auto* s = findStrip (trackId); return s != nullptr ? &s->polarity : nullptr; }

torq::PopupMenu MixerView::getStripMenu (torq::uint32 trackId) const
{
    auto* s = findStrip (trackId);
    return s != nullptr ? s->createMenu() : torq::PopupMenu();
}

torq::Button* MixerView::findSolo (torq::uint32 trackId) const    { auto* s = findStrip (trackId); return s != nullptr ? &s->solo : nullptr; }

float MixerView::getShownLevel (torq::uint32 trackId, int channel) const
{
    if (trackId == 0)
        return master->meter.getShown (channel);

    auto* s = findStrip (trackId);
    return s != nullptr ? s->meter.getShown (channel) : 0.0f;
}

bool MixerView::hasStripClipped (torq::uint32 trackId) const
{
    if (trackId == 0)
        return master != nullptr && master->meter.hasClipped();

    auto* s = findStrip (trackId);
    return s != nullptr && s->meter.hasClipped();
}

void MixerView::clearAllClips()
{
    for (auto& s : strips)
        s->meter.clearClip();

    if (master != nullptr)
        master->meter.clearClip();
}

int MixerView::getMasterMeterChannels() const   { return master->meter.getChannels(); }

void MixerView::setAutomationWriter (MultitrackView* w)
{
    writer = w;
    shownWriting = writer != nullptr && writer->isWritingAutomation();
    rebuild();
}

void MixerView::updateMeters()
{
    auto& levels = engine.getPlayer().getLevels();

    const bool playing = engine.getPlayer().isPlaying();
    if (playing && ! wasPlayingMeters)
        clearAllClips();
    wasPlayingMeters = playing;

    const auto fxEdits = engine.session.getEffectsEdits();
    const auto rackEdits = engine.getRackEdits();
    if (masterEditsSynced && (fxEdits != lastMasterFxEdits || rackEdits != lastMasterRackEdits))
        if (master != nullptr)
            master->meter.clearClip();
    lastMasterFxEdits = fxEdits;
    lastMasterRackEdits = rackEdits;
    masterEditsSynced = true;

    for (size_t i = 0; i < strips.size() && i < stripTrackIndices.size(); ++i)
    {
        strips[i]->checkEffectsEdits (engine.session.getTrackEffectsEdits (strips[i]->trackId));
        const auto [left, right] = levels.take (stripTrackIndices[i]);
        strips[i]->meter.push (left, right);
    }

    // Writing automation turned on or off: the surround controls come alive, or follow again.
    if (const auto writing = writer != nullptr && writer->isWritingAutomation(); writing != shownWriting)
    {
        shownWriting = writing;
        rebuild();
    }

    // A 5.1 or 7.1 master: its channels as mixed; otherwise what went to the outputs.
    const auto [left, right] = engine.takeMasterPeaks();
    const auto wide = levels.takeMaster();

    if (master->meter.getChannels() > 2)
        master->meter.push (wide.data(), master->meter.getChannels());
    else
        master->meter.push (left, right);

    // An automated volume, pan or surround pan moves as the session plays.
    if (engine.getPlayer().isPlaying())
    {
        const auto state = engine.session.getState();
        const auto frame = engine.getPlayer().getPositionFrames();

        for (size_t i = 0; i < strips.size() && i < stripTrackIndices.size(); ++i)
        {
            const auto ti = stripTrackIndices[i];
            if (torq::isPositiveAndBelow (ti, (int) state->tracks.size())
                && (! state->tracks[(size_t) ti].volumeEnvelope.isEmpty() || ! state->tracks[(size_t) ti].panEnvelope.isEmpty() || state->tracks[(size_t) ti].hasSurroundAutomation()))
                strips[i]->update (state->tracks[(size_t) ti], ti, frame);
        }
    }
}

void MixerView::paint (torq::Graphics& g)
{
    g.fillAll (background);

    if (strips.empty())
    {
        g.setColour (Theme::dimText);
        g.drawText ("No tracks yet", getLocalBounds().withTrimmedRight (stripWidth + 12), torq::Justification::centred);
    }
}

void MixerView::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    if (e.eventComponent != &viewport)
        viewport.mouseWheelMove (e.getEventRelativeTo (&viewport), wheel);
}

void MixerView::rebuildScenes (const SessionState& state)
{
    std::vector<std::pair<torq::uint32, torq::String>> scenes;

    for (auto& scene : state.scenes)
        scenes.emplace_back (scene.id, scene.name);

    if (scenes == shownScenes)
        return;

    shownScenes = scenes;
    sceneButtons.clear();

    for (auto& [id, name] : scenes)
    {
        auto button = std::make_unique<SceneButton> (name);
        button->setTooltip ("Recall " + name + ": its mix for every track it holds. Right-click to store the mix into it again, rename or delete it");
        button->onClick = [this, sceneId = id]
        {
            auto next = *engine.session.getState();

            if (SessionEdits::recallScene (next, sceneId))
                engine.session.apply (std::move (next), "Recall Mixer Scene");
        };
        button->onRightClick = [this, sceneId = id, b = button.get()]
        {
            getSceneMenu (sceneId).showMenuAsync (torq::PopupMenu::Options().withTargetComponent (b));
        };
        sceneList.addAndMakeVisible (*button);
        sceneButtons.emplace_back (id, std::move (button));
    }

    resized();
}

torq::Button* MixerView::findSceneButton (torq::uint32 sceneId) const
{
    for (auto& [id, button] : sceneButtons)
        if (id == sceneId)
            return button.get();

    return nullptr;
}

torq::PopupMenu MixerView::getSceneMenu (torq::uint32 sceneId)
{
    torq::PopupMenu menu;
    const auto* scene = engine.session.getState()->findScene (sceneId);

    if (scene == nullptr)
        return menu;

    menu.addItem ("Update Scene", [this, sceneId]
    {
        auto next = *engine.session.getState();

        if (SessionEdits::updateScene (next, sceneId))
            engine.session.apply (std::move (next), "Update Mixer Scene");
    });

    menu.addItem ("Rename Scene...", [this, sceneId, name = scene->name]
    {
        auto* box = new torq::AlertWindow ("Rename Scene", "A new name for " + name + ":", torq::MessageBoxIconType::NoIcon);
        box->addTextEditor ("name", name);
        box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
        box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
        torq::Component::SafePointer<MixerView> safe (this);
        box->enterModalState (true, torq::ModalCallbackFunction::create ([safe, box, sceneId] (int result)
        {
            if (result == 1 && safe != nullptr)
                safe->renameScene (sceneId, box->getTextEditorContents ("name"));
        }), true);
    });

    menu.addItem ("Delete Scene", [this, sceneId]
    {
        auto next = *engine.session.getState();

        if (SessionEdits::removeScene (next, sceneId))
            engine.session.apply (std::move (next), "Delete Mixer Scene");
    });

    return menu;
}

bool MixerView::renameScene (torq::uint32 sceneId, const torq::String& name)
{
    auto next = *engine.session.getState();

    if (! SessionEdits::renameScene (next, sceneId, name))
        return false;

    engine.session.apply (std::move (next), "Rename Mixer Scene");
    return true;
}

bool MixerView::saveChannelStrip (torq::uint32 trackId, const torq::String& name)
{
    const auto xml = TrackTemplate::create (*engine.session.getState(), trackId, engine.getTrackEffects().createXml (trackId));
    return xml != nullptr && channelStrips->save (name, *xml);
}

void MixerView::addChannelStripItems (torq::PopupMenu& menu, AudioEngine& engine, ChannelStrips::Store& store, torq::uint32 trackId)
{
    const auto* t = engine.session.getState()->findTrack (trackId);

    if (t == nullptr || t->isFolder)
        return;

    menu.addItem ("Save Channel Strip...", [&engine, &store, trackId] { askToSaveChannelStrip (engine, store, trackId); });

    torq::PopupMenu apply;

    for (auto& name : store.getNames())
    {
        apply.addItem (name, [&engine, &store, trackId, name]
        {
            if (const auto xml = store.load (name))
                applyChannelStrip (engine, trackId, *xml, name);
            else
                torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Apply Channel Strip", "Couldn't read " + name + ".");
        });
    }

    if (apply.getNumItems() > 0)
        apply.addSeparator();

    apply.addItem ("Other File...", [&engine, trackId]
    {
        auto chooser = std::make_shared<torq::FileChooser> ("Apply a channel strip or track template",
                                                            torq::File::getSpecialLocation (torq::File::userMusicDirectory),
                                                            torq::String ("*") + TrackTemplate::extension);
        chooser->launchAsync (torq::FileBrowserComponent::openMode | torq::FileBrowserComponent::canSelectFiles, [&engine, trackId, chooser] (const torq::FileChooser& fc)
        {
            if (const auto file = fc.getResult(); file != torq::File())
            {
                if (const auto xml = torq::XmlDocument::parse (file))
                    applyChannelStrip (engine, trackId, *xml, file.getFileNameWithoutExtension());
                else
                    torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Apply Channel Strip", file.getFileName() + " is not a channel strip.");
            }
        });
    });

    menu.addSubMenu ("Apply Channel Strip", apply);
}

void MixerView::askToSaveChannelStrip (AudioEngine& engine, ChannelStrips::Store& store, torq::uint32 trackId)
{
    const auto* t = engine.session.getState()->findTrack (trackId);

    if (t == nullptr)
        return;

    const auto saved = store.getNames();
    auto* box = new torq::AlertWindow ("Save Channel Strip",
                                       "Save " + t->name + "'s effects, sends, volume, pan and output as a preset to apply to any track. "
                                       + (saved.isEmpty() ? torq::String() : "The same name as a saved one replaces it."),
                                       torq::MessageBoxIconType::NoIcon);
    box->addTextEditor ("name", t->name, "Name");
    box->addButton ("Save", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    box->enterModalState (true, torq::ModalCallbackFunction::create ([&engine, &store, box, trackId] (int result)
    {
        if (result != 1)
            return;

        const auto name = box->getTextEditorContents ("name").trim();
        const auto xml = TrackTemplate::create (*engine.session.getState(), trackId, engine.getTrackEffects().createXml (trackId));

        if (name.isEmpty() || xml == nullptr || ! store.save (name, *xml))
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Save Channel Strip",
                                                    name.isEmpty() ? torq::String ("The preset needs a name.")
                                                                   : "Couldn't write the preset into " + store.getFolder().getFullPathName() + ".");
    }), true);
}

void MixerView::applyChannelStrip (AudioEngine& engine, torq::uint32 trackId, const torq::XmlElement& xml, const torq::String& presetName)
{
    const auto applied = engine.applyChannelStrip (trackId, xml, [&engine, presetName] (const torq::String& problems)
    {
        engine.session.sendChangeMessage();   // the strips and headers show the effects

        if (problems.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Apply Channel Strip",
                                                    "Some of " + presetName + " could not be applied:\n\n" + problems);
    });

    if (! applied)
        torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Apply Channel Strip",
                                                presetName + " is not a channel strip, or can't go on that track.");
}

void MixerView::resized()
{
    auto r = getLocalBounds();
    auto column = r.removeFromLeft (sceneColumnWidth).reduced (4);
    storeScene->setBounds (column.removeFromTop (sceneButtonHeight));
    column.removeFromTop (6);
    sceneViewport.setBounds (column);

    const auto listWidth = column.getWidth() - (sceneButtons.size() * (sceneButtonHeight + 3) > (size_t) column.getHeight() ? sceneViewport.getScrollBarThickness() : 0);
    sceneList.setSize (torq::jmax (0, listWidth), (int) sceneButtons.size() * (sceneButtonHeight + 3));

    for (size_t i = 0; i < sceneButtons.size(); ++i)
        sceneButtons[i].second->setBounds (0, (int) i * (sceneButtonHeight + 3), sceneList.getWidth(), sceneButtonHeight);

    const int masterW = shownChannels >= 12 ? 210
                      : shownChannels >= 10 ? 176
                      : shownChannels > 2   ? surroundStripWidth
                                            : stripWidth;
    master->setBounds (r.removeFromRight (masterW + 12));
    viewport.setBounds (r);
    const auto each = shownChannels > 2 ? surroundStripWidth : stripWidth;
    content.setSize (torq::jmax (r.getWidth(), (int) strips.size() * each), torq::jmax (0, r.getHeight() - viewport.getScrollBarThickness()));

    for (size_t i = 0; i < strips.size(); ++i)
        strips[i]->setBounds ((int) i * each, 0, each, content.getHeight());
}
