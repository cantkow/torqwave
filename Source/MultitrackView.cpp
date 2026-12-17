#include "MultitrackView.h"
#include "PatternPickerView.h"
#include "BuiltInEffects.h"
#include "Instrument.h"
#include "OpenFiles.h"
#include "Theme.h"
#include "TimeFormat.h"
#include "Surround.h"
#include "TimeStretch.h"
#include "TempoFollow.h"
#include "ClipEffects.h"
#include "PluginMenu.h"
#include "SequenceLibraryView.h"
#include <map>
#include "Metronome.h"
#include "TrackColours.h"

namespace
{
    // The theme's colours, read as they are when painting.
    const torq::Colour& background = Theme::canvas;
    const torq::Colour& laneColour = Theme::lane;
    const torq::Colour& laneAlternate = Theme::laneAlternate;
    const torq::Colour frozenColour (0xff9fd8ff);
    const torq::Colour& laneLine = Theme::line;
    const torq::Colour& cursorColour = Theme::cursor;
    const torq::Colour& playColour = Theme::textStrong;

    constexpr int edgeGrab = 6;   // pixels from a clip's edge that trim instead of move

    /** A raised-cosine fade's curve, from silence at silentX (on the bottom) to full level at
        fullX (on the top). */
    torq::Path fadeCurve (FadeShape shape, float silentX, float fullX, float top, float bottom)
    {
        torq::Path curve;

        for (int i = 0; i <= 32; ++i)
        {
            const auto t = (float) i / 32.0f;
            const auto level = FadeShapes::level (shape, i, 32);
            const auto point = torq::Point<float> (silentX + (fullX - silentX) * t, bottom - level * (bottom - top));

            if (i == 0)
                curve.startNewSubPath (point);
            else
                curve.lineTo (point);
        }

        return curve;
    }

}

//==============================================================================
class MultitrackView::TrackHeader final : public torq::Component,
                                          public torq::SettableTooltipClient
{
public:
    TrackHeader (MultitrackView& v, torq::uint32 id) : trackId (id), view (v)
    {
        name.setEditable (false, true);
        name.setFont (torq::FontOptions (14.0f, torq::Font::bold));
        name.onTextChange = [this]
        {
            const auto text = name.getText().trim();
            view.editTrack (trackId, "Rename Track", false, [text] (SessionTrack& t) { if (text.isNotEmpty()) t.name = text; });
        };

        arm.setClickingTogglesState (true);
        Theme::follow (arm, torq::TextButton::buttonOnColourId, Theme::danger);
        arm.setTooltip ("Arm for recording: Record puts a take on each armed track, from its input");
        arm.onClick = [this] { view.setArmed (trackId, arm.getToggleState()); };

        inputButton.setTooltip ("The input this track records from");
        inputButton.onClick = [this] { view.showInputMenu (trackId, inputButton); };

        for (auto* b : { &mute, &solo })
        {
            b->setClickingTogglesState (true);
            Theme::follow (*b, torq::TextButton::buttonOnColourId, b == &mute ? Theme::danger : Theme::warn);
        }

        Theme::follow (sendsButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        sendsButton.onClick = [this] { view.showSends (trackId, sendsButton); };

        effectsButton.setTooltip ("This track's effects");
        Theme::follow (effectsButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        effectsButton.onClick = [this] { view.showEffectsMenu (trackId, effectsButton); };

        instrumentButton.setTooltip ("Click to open this track's instrument window (or choose one if empty); right-click or use the arrow to swap instruments");
        Theme::follow (instrumentButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        instrumentButton.setConnectedEdges (torq::Button::ConnectedOnRight);
        instrumentButton.onClick = [this]
        {
            view.selectTrack (index());
            if (view.engine.getTrackEffects().getInstrument (trackId) != nullptr)
                view.showInstrumentWindow (trackId);
            else
                view.showInstrumentMenu (trackId, instrumentButton);
        };
        instrumentButton.addMouseListener (this, false);

        instrumentMenuButton.setTooltip ("Choose, swap, or remove this track's instrument (or route external MIDI Out)");
        Theme::follow (instrumentMenuButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        instrumentMenuButton.setConnectedEdges (torq::Button::ConnectedOnLeft);
        instrumentMenuButton.onClick = [this]
        {
            view.selectTrack (index());
            view.showInstrumentMenu (trackId, instrumentMenuButton);
        };

        automationButton.setTooltip ("Automation Envelopes");
        Theme::follow (automationButton, torq::TextButton::buttonOnColourId, Theme::accentDeep);
        automationButton.onClick = [this]
        {
            const auto targetId = isPattern ? view.ensurePatternBusId (trackId) : trackId;
            if (targetId != 0)
                view.showAutomationMenu (targetId, automationButton);
        };

        mute.setTooltip ("Mute");
        solo.setTooltip ("Solo: play only soloed tracks (click multiple tracks or folders to solo together; Alt-click for exclusive solo)");
        mute.onClick = [this] { view.setTrackMute (trackId, mute.getToggleState()); };
        solo.onClick = [this]
        {
            const auto on = solo.getToggleState();
            const auto mods = torq::ModifierKeys::getCurrentModifiers();
            view.setTrackSolo (trackId, on, mods.isAltDown());
        };

        gain.setRange (-60.0, 12.0, 0.1);
        gain.setSkewFactorFromMidPoint (-12.0);
        gain.setDoubleClickReturnValue (true, 0.0);
        gain.setTextValueSuffix (" dB");
        gain.setTooltip ("Track volume");
        gain.onValueChange = [this]
        {
            const auto db = (float) gain.getValue();
            const auto targetId = isPattern ? view.ensurePatternBusId (trackId) : trackId;

            if (targetId != 0 && (! isPattern ? ! controlChanged (AutomationParameter::volume, db) : true))
                view.editTrack (targetId, isPattern ? "Pattern Track Volume" : "Track Volume", true, [db] (SessionTrack& t) { t.gainDb = db; });
        };

        pan.setRange (-100.0, 100.0, 1.0);
        pan.setDoubleClickReturnValue (true, 0.0);
        pan.setTooltip ("Pan");
        pan.textFromValueFunction = [] (double value)
        {
            return value == 0.0 ? torq::String ("C") : torq::String (std::abs ((int) value)) + (value < 0.0 ? " L" : " R");
        };
        pan.updateText();
        pan.onValueChange = [this]
        {
            const auto p = (float) pan.getValue() / 100.0f;
            const auto targetId = isPattern ? view.ensurePatternBusId (trackId) : trackId;

            if (targetId != 0 && (! isPattern ? ! controlChanged (AutomationParameter::pan, p) : true))
            {
                repaint();
                const bool sp = view.shown().spatial;
                view.editTrack (targetId, isPattern ? "Pattern Track Pan" : "Track Pan", true, [p, sp] (SessionTrack& t)
                {
                    t.pan = p;
                    if (sp)
                        t.surroundPan.x = p;
                });
            }
        };

        gain.setSliderStyle (torq::Slider::LinearBar);
        gain.setScrollWheelEnabled (true);
        Theme::follow (gain, torq::Slider::trackColourId, Theme::lineStrong);
        gain.onDragEnd = [this]
        {
            view.releaseAutomationPass (trackId, AutomationParameter::volume);
            view.rebuildHeaders();
        };

        pan.setSliderStyle (torq::Slider::RotaryHorizontalVerticalDrag);
        pan.setTextBoxStyle (torq::Slider::NoTextBox, true, 0, 0);
        pan.setScrollWheelEnabled (true);
        pan.setTooltip ("Pan (drag or scroll; double-click to centre)");
        Theme::follow (pan, torq::Slider::rotarySliderFillColourId, Theme::accent);
        pan.onDragEnd = [this]
        {
            view.releaseAutomationPass (trackId, AutomationParameter::pan);
            view.rebuildHeaders();
        };

        for (auto* b : { &effectsButton, &arm, &mute, &solo, &sendsButton, &inputButton, &automationButton })
            Theme::markGhost (*b);

        for (auto* c : std::initializer_list<torq::Component*> { &name, &effectsButton, &instrumentButton, &instrumentMenuButton, &arm, &mute, &solo, &gain, &pan, &sendsButton, &inputButton, &automationButton })
        {
            addAndMakeVisible (c);
            c->addMouseListener (this, false);
        }
    }

    /** A control moved. While automation is being written and the session plays, it records
        into the envelope; an automated control does nothing otherwise. False to edit the setting. */
    bool controlChanged (AutomationParameter p, float value)
    {
        // A folder's volume isn't automated: it is always the setting.
        if (isFolder)
            return false;

        auto& player = view.engine.getPlayer();
        const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session;

        if (view.isAutomationPassUnderWay (trackId, p))
        {
            view.continueAutomationPass (trackId, p, player.getHeardFrame(), value);
            return true;
        }

        if (view.isWritingAutomation (trackId) && playing)
        {
            view.startAutomationPass (trackId, p, player.getHeardFrame(), value);
            return true;
        }

        const auto* t = view.shown().findTrack (trackId);
        return t != nullptr && t->follows (p);
    }

    void update (const SessionTrack& t, int index, bool selected)
    {
        colour = TrackColours::of (t, index);
        name.setTooltip (t.note);
        group = t.group;
        isSelected = selected;
        isBus = t.isBus;
        isFolder = t.isFolder;
        isVca = t.isVca;
        isInstrument = t.isInstrument;
        isPattern = t.isPattern;
        patternClipsCount = isPattern ? (int) t.noteClips.size() : 0;
        patternChannelsCount = isPattern ? (int) view.shown().patternTrackChannels (t).size() : 0;
        hasPatternBus = isPattern && t.patternBusId != 0 && view.shown().findTrack (t.patternBusId) != nullptr;
        collapsed = t.collapsed;
        inFolder = t.folderId != 0;
        inPattern = ! inFolder && view.shown().isPatternLinkedChannel (t);
        members = (int) std::count_if (view.shown().tracks.begin(), view.shown().tracks.end(), [&t] (auto& m) { return m.folderId == t.id; });

        // A folder has only its name, mute, solo and volume; a VCA fader those and its automation.
        // A Pattern track matches normal tracks: FX, Volume, Pan, Sends, and Automation all drive its linked Pattern Bus seamlessly.
        // The master has no pan, solo or output: the whole mix goes through it to the outputs.
        effectsButton.setVisible (! t.isControl());
        gain.setVisible (true);
        pan.setVisible (! t.isControl() && ! t.isMaster);
        solo.setVisible (! t.isMaster);
        automationButton.setVisible (! isFolder);
        sendsButton.setVisible (! t.isControl() && ! t.isMaster);
        // An instrument track plays its instrument, so it has no input to record or monitor; an
        // audio track has no instrument.
        arm.setVisible (! isBus && ! t.isControl() && ! isInstrument && ! isPattern);
        arm.setToggleState (view.isArmed (trackId), torq::dontSendNotification);
        inputButton.setVisible (! isBus && ! t.isControl() && ! isInstrument && ! isPattern);
        instrumentButton.setVisible (isInstrument);
        instrumentMenuButton.setVisible (isInstrument);
        inputButton.setButtonText (t.input.isDefault() ? torq::String ("In")
                                   : t.input.channels == 2 ? torq::String (t.input.first + 1) + "/" + torq::String (t.input.first + 2)
                                                           : torq::String (t.input.first + 1));

        const auto& s = view.shown();
        const auto* patBus = (isPattern && t.patternBusId != 0) ? s.findTrack (t.patternBusId) : nullptr;
        const auto& mixTrack = patBus != nullptr ? *patBus : t;

        sendsButton.setButtonText (mixTrack.sends.empty() ? (isBus && ! isPattern ? torq::String ("Output") : torq::String ("Sends"))
                                                          : "Sends " + torq::String ((int) mixTrack.sends.size()));
        sendsButton.setToggleState (! mixTrack.sends.empty() || mixTrack.outputBusId != 0 || mixTrack.deviceOutput >= 0 || mixTrack.ducking.isOn(), torq::dontSendNotification);
        {
            torq::String tip;
            if (mixTrack.outputBusId != 0)
            {
                const auto* ob = s.findTrack (mixTrack.outputBusId);
                tip << "Output: " << (ob != nullptr ? ob->name : torq::String ("Bus"));
            }
            else if (mixTrack.deviceOutput >= 0)
                tip << "Output: Interface " << (mixTrack.deviceOutput + 1) << "/" << (mixTrack.deviceOutput + 2);
            else
                tip << "Output: " << (s.findMaster() != nullptr ? "Master (Default)" : "Mix (Default)");

            if (! mixTrack.isBus && mixTrack.ducking.isOn())
            {
                const auto* kt = s.findTrack (mixTrack.ducking.keyTrackId);
                tip << "  |  Duck under: " << (kt != nullptr ? kt->name : torq::String ("Track"));
            }
            if (! mixTrack.sends.empty())
                tip << "  |  " << (int) mixTrack.sends.size() << (mixTrack.sends.size() == 1 ? " bus send" : " bus sends");

            sendsButton.setTooltip (tip);
        }
        effectsButton.setTooltip (t.isMaster ? "The master bus's effects: the whole mix goes through them, before the master volume"
                                  : isPattern ? "Open Pattern Track Effects rack (manage shared bus FX and every channel's FX)"
                                  : isBus ? "Open Bus Effects rack" : "Open Track Effects rack");
        resized();

        if (! name.isBeingEdited())
            name.setText (t.name, torq::dontSendNotification);

        mute.setToggleState (t.mute, torq::dontSendNotification);
        solo.setToggleState (t.solo, torq::dontSendNotification);
        const bool inheritedMute = ! t.mute && s.isMuted (t);
        const bool hasChildSolo = ! t.solo && s.hasSoloedMember (t);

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

        name.setColour (torq::Label::textColourId, s.isMuted (t) ? Theme::dimText : Theme::text);

        solo.setTooltip (isPattern
                             ? torq::String ("Solo Pattern Track: play only soloed Pattern tracks")
                             : hasChildSolo ? torq::String ("Some tracks in this folder are soloed. Click to solo all tracks in this folder.")
                             : (t.soloSafe ? "Solo: play only soloed tracks (this track is solo safe and always plays)"
                                           : "Solo: play only soloed tracks (click multiple tracks or folders to solo together; Alt-click for exclusive solo)"));

        if (std::exchange (soloSafe, t.soloSafe) != t.soloSafe)
            repaint();

        if (std::exchange (inverted, t.invertPolarity) != t.invertPolarity)
        {
            name.setTooltip (inverted ? "Polarity inverted" : torq::String());
            resized();
            repaint();
        }

        const auto& effects = view.engine.getTrackEffects();
        const auto fxOwnerId = isPattern ? t.patternBusId : trackId;
        const auto* instrument = isPattern ? nullptr : effects.getInstrument (trackId);
        const auto slots = fxOwnerId != 0 ? (effects.getNumSlots (fxOwnerId) - (instrument != nullptr ? 1 : 0)) : 0;
        effectsButton.setButtonText (slots > 0 ? "FX " + torq::String (slots) : torq::String ("FX"));
        effectsButton.setToggleState (slots > 0, torq::dontSendNotification);
        const auto* outTrack = view.engine.session.getState()->findTrack (trackId);
        const auto external = outTrack != nullptr && outTrack->playsMidiOut();
        instrumentButton.setButtonText (instrument != nullptr ? instrument->getName()
                                        : external ? torq::String (outTrack->midiOutName.isNotEmpty() ? outTrack->midiOutName : "MIDI Out")
                                        : torq::String ("+ Instrument"));
        instrumentButton.setToggleState (instrument != nullptr || external, torq::dontSendNotification);
        instrumentMenuButton.setToggleState (instrument != nullptr || external, torq::dontSendNotification);
        instrumentButton.setTooltip (instrument != nullptr
                                         ? "Open " + instrument->getName() + " window (Option-I) - right-click or use the arrow to swap"
                                         : "Choose an instrument for this track");
        auto anyOn = false;

        if (fxOwnerId != 0)
            for (int i = 0; i < slots; ++i)
                anyOn = anyOn || ! effects.isBypassed (fxOwnerId, i + (instrument != nullptr ? 1 : 0));

        effectsButton.setToggleState (anyOn, torq::dontSendNotification);

        // An automated volume or pan follows its envelope; the control shows its value at the cursor.
        // The A button shows the automation mode: A in Read, else its first letter (Off in Off).
        const auto volumeAutomated = mixTrack.follows (AutomationParameter::volume), panAutomated = mixTrack.follows (AutomationParameter::pan);
        automationButton.setToggleState (view.hasLiveAutomation (mixTrack) || mixTrack.writesAutomation(), torq::dontSendNotification);
        automationButton.setButtonText (mixTrack.automationMode == AutomationMode::read ? torq::String ("A")
                                        : mixTrack.automationMode == AutomationMode::off ? torq::String ("Off")
                                                                                         : automationModeName (mixTrack.automationMode).substring (0, 1));
        automationButton.setTooltip ("Automation: " + automationModeName (mixTrack.automationMode) + " (envelopes and mode)");
        const auto writing = mixTrack.writesAutomation();
        gain.setEnabled (! volumeAutomated || writing);
        pan.setEnabled ((! panAutomated || writing) && ! mixTrack.isWide());
        const torq::String automatedTip = writing ? " follows its envelope; drag while playing to write it" : " follows its envelope (A to edit it)";
        gain.setTooltip (isFolder ? "Folder volume: added to the volume of each track and bus in it"
                         : t.isVca ? (volumeAutomated ? "VCA volume" + automatedTip : "VCA volume: added to the volume of each track and bus that has joined it")
                         : isPattern ? "Pattern Track volume (drives the linked Pattern Bus)"
                         : volumeAutomated ? "Volume" + automatedTip : writing ? "Track volume; drag while playing to write automation" : "Track volume");
        pan.setTooltip (mixTrack.isWide() ? torq::String (mixTrack.sevenOne ? "A 7.1" : "A 5.1") + " track plays its channels to their own speakers: it has no pan"
                        : isPattern ? "Pattern Track pan (drives the linked Pattern Bus)"
                        : panAutomated ? "Pan" + automatedTip : writing ? "Pan; drag while playing to write automation" : "Pan");

        if (t.fiveOne)
            effectsButton.setTooltip ("This 5.1 track's effects: each runs on L R, C LFE and Ls Rs as three stereo copies; the built-in compressor and limiter hear all six at once");
        else if (t.sevenOne)
            effectsButton.setTooltip ("This 7.1 track's effects: each runs on L R, C LFE, Lrs Rrs and Lss Rss as four stereo copies; the built-in compressor and limiter hear all eight at once");

        const auto frame = view.controlFrame();

        if (! gain.isMouseButtonDown())
            gain.setValue (mixTrack.valueAt (AutomationParameter::volume, frame), torq::dontSendNotification);

        if (! pan.isMouseButtonDown())
            pan.setValue (std::round (mixTrack.valueAt (AutomationParameter::pan, frame) * 100.0f), torq::dontSendNotification);

        const MixScene::Strip mixSnap { trackId, mixTrack.gainDb, mixTrack.pan, mixTrack.surroundPan,
                                        mixTrack.mute, mixTrack.solo, mixTrack.invertPolarity, mixTrack.sends };
        if (mixSynced && ! (mixSnap == lastMix))
            clearClip();
        lastMix = mixSnap;
        mixSynced = true;

        checkEffectsEdits (view.engine.session.getTrackEffectsEdits (fxOwnerId));

        repaint();
    }

    /** Moves the meter on to these peaks (input: from the track's input while armed). */
    void pushLevels (float left, float right, bool input)
    {
        // Falls by about 4 dB a tick at 30 a second, as the mixer's meters do. The highest peak
        // holds for 1.5 s, then falls the same way.
        constexpr float fall = 0.63f;
        constexpr int holdTicks = 45;
        const auto before = std::tuple (levels[0], levels[1], holds[0], holds[1], clipped);

        // Switching between the input and the mix starts the holds afresh; a clip stays lit.
        if (showingInput != input)
            holds[0] = holds[1] = 0.0f;

        const float peaks[2] { left, right };

        for (int ch = 0; ch < 2; ++ch)
        {
            levels[ch] = torq::jmax (peaks[ch], levels[ch] * fall);

            if (peaks[ch] >= holds[ch])
            {
                holds[ch] = peaks[ch];
                holdLeft[ch] = holdTicks;
            }
            else if (holdLeft[ch] > 0)
            {
                --holdLeft[ch];
            }
            else
            {
                holds[ch] = torq::jmax (levels[ch], holds[ch] * fall);
            }

            clipped = clipped || peaks[ch] >= 1.0f;
        }

        if (levels[0] < 0.001f && levels[1] < 0.001f)
            levels[0] = levels[1] = 0.0f;

        for (auto& h : holds)
            if (h < 0.001f)
                h = 0.0f;

        if (before != std::tuple (levels[0], levels[1], holds[0], holds[1], clipped) || showingInput != input)
        {
            showingInput = input;
            repaint (meterArea());
        }
    }

    float getLevel (int channel) const noexcept     { return levels[torq::jlimit (0, 1, channel)]; }
    float getHold (int channel) const noexcept      { return holds[torq::jlimit (0, 1, channel)]; }
    bool isShowingInput() const noexcept            { return showingInput; }
    bool hasClipped() const noexcept                { return clipped; }

    void clearClip()
    {
        if (std::exchange (clipped, false))
            repaint (meterArea());
    }

    void checkEffectsEdits (torq::uint32 edits)
    {
        if (fxSynced && edits != lastFxEdits)
            clearClip();
        lastFxEdits = edits;
        fxSynced = true;
    }

    torq::Rectangle<int> meterArea() const          { return { getWidth() - 9, 6, 6, getHeight() - 13 }; }

    void paint (torq::Graphics& g) override
    {
        const auto light = Theme::current().light;
        const auto baseBg = isSelected ? Theme::hover : (isBus ? Theme::base : isFolder || isVca ? Theme::raised : Theme::surface);
        g.setGradientFill (torq::ColourGradient (baseBg.brighter (light ? 0.02f : 0.03f), 0.0f, 0.0f,
                                                 baseBg.darker (light ? 0.02f : 0.04f), 0.0f, (float) getHeight(), false));
        g.fillAll();

        const auto stripeColour = isPattern ? Theme::brandOrange() : colour;
        const auto stripeX = (inFolder || inPattern) ? folderIndent : 0;
        const auto stripeW = isBus ? 7 : 4;

        // Subtle ambient wash bleeding rightward off the track colour stripe.
        g.setGradientFill (torq::ColourGradient (stripeColour.withAlpha (isSelected ? (light ? 0.14f : 0.18f) : (light ? 0.07f : 0.09f)),
                                                 (float) (stripeX + stripeW), 0.0f,
                                                 stripeColour.withAlpha (0.0f),
                                                 (float) (stripeX + stripeW + 24), 0.0f, false));
        g.fillRect (stripeX + stripeW, 0, 24, getHeight());

        // Recessed mini-meter well on the right edge, with 3-zone colour gradient and glowing clip LED.
        if (! isFolder && ! isVca)
        {
            auto area = meterArea().toFloat();
            const auto clipBox = area.removeFromTop (3.5f).withTrimmedRight (1.0f);
            if (clipped && ! light)
            {
                g.setColour (Theme::danger.withAlpha (0.35f));
                g.fillRoundedRectangle (clipBox.expanded (1.0f), 1.5f);
            }
            g.setColour (clipped ? Theme::danger : Theme::clipOff);
            g.fillRoundedRectangle (clipBox, 1.0f);
            area.removeFromTop (1.5f);
            g.setColour (Theme::inset);
            g.fillRoundedRectangle (area, 1.5f);
            g.setColour (Theme::line.withAlpha (0.65f));
            g.drawRoundedRectangle (area, 1.5f, 0.75f);

            const auto heightOf = [&area] (float level)
            {
                return torq::jlimit (0.0f, 1.0f, (torq::Decibels::gainToDecibels (level, -60.0f) + 60.0f) / 66.0f) * area.getHeight();
            };

            const auto barColour = showingInput ? torq::Colour (0xffe0705a) : Theme::meterLow;

            for (int ch = 0; ch < 2; ++ch)
            {
                const auto x = area.getX() + 0.5f + (float) ch * 2.5f;
                const auto height = heightOf (levels[ch]);
                if (height > 0.5f)
                {
                    if (showingInput)
                        g.setColour (barColour);
                    else
                        g.setGradientFill (torq::ColourGradient (Theme::meterLow, 0.0f, area.getBottom(),
                                                                 Theme::meterMid, 0.0f, area.getY() + area.getHeight() * 0.18f, false));
                    g.fillRect (torq::Rectangle<float> (x, area.getBottom() - height, 2.0f, height));
                }

                if (holds[ch] > 0.0f)
                {
                    g.setColour (holds[ch] >= 1.0f ? Theme::danger : Theme::textStrong.withAlpha (0.85f));
                    g.fillRect (torq::Rectangle<float> (x, area.getBottom() - torq::jmax (1.0f, heightOf (holds[ch])), 2.0f, 1.0f));
                }
            }
        }
        g.setColour (stripeColour);
        g.fillRect (stripeX, 0, stripeW, getHeight());
        g.setColour (torq::Colours::white.withAlpha (light ? 0.30f : 0.22f));
        g.fillRect (stripeX + stripeW - 1, 0, 1, getHeight());

        // Crisp bottom track separator.
        g.setColour (Theme::line.withAlpha (0.70f));
        g.drawHorizontalLine (getHeight() - 1, (float) (stripeX + stripeW), (float) getWidth());

        if (isPattern)
        {
            const auto box = triangleArea().toFloat().withSizeKeepingCentre (10.0f, 10.0f);
            torq::Path triangle;
            if (collapsed)
                triangle.addTriangle (box.getTopLeft(), box.getBottomLeft(), { box.getRight(), box.getCentreY() });
            else
                triangle.addTriangle (box.getTopLeft(), box.getTopRight(), { box.getCentreX(), box.getBottom() });
            g.setColour (Theme::text);
            g.fillPath (triangle);

            const auto badge = torq::Rectangle<float> (24.0f + (float) (inFolder ? folderIndent : 0),
                                                       (float) (getHeight() < 56 ? 8 : 10), 25.0f, 16.0f);
            g.setColour (Theme::brandOrange());
            g.fillRoundedRectangle (badge, 3.5f);
            g.setColour (torq::Colours::white);
            g.setFont (torq::FontOptions (9.5f, torq::Font::bold));
            g.drawText ("PAT", badge.toNearestInt(), torq::Justification::centred, false);

            if (getHeight() >= 54)
            {
                g.setFont (11.5f);
                g.setColour (Theme::dimText);
                torq::String sub;
                if (patternClipsCount > 0)
                    sub << patternClipsCount << (patternClipsCount == 1 ? " clip" : " clips");
                else
                    sub << "Pattern lane";

                if (patternChannelsCount > 0)
                    sub << "  ·  " << patternChannelsCount << (patternChannelsCount == 1 ? " inst" : " insts")
                        << (collapsed ? " (hidden)" : "");

                if (hasPatternBus)
                    sub << "  ·  FX Bus";

                g.drawText (sub, getLocalBounds().withTrimmedLeft (14 + (inFolder ? folderIndent : 0)).withTrimmedRight (58).withTrimmedTop (36).withHeight (20),
                            torq::Justification::centredLeft, true);
            }
        }

        // A member of a folder or an expanded Pattern Track instrument: a rule down its left.
        if (inFolder)
        {
            g.setColour (Theme::overlay.withAlpha (0.15f));
            g.fillRect (0, 0, 3, getHeight());
        }
        else if (inPattern)
        {
            g.setColour (Theme::brandOrange().withAlpha (0.55f));
            g.fillRect (0, 0, 3, getHeight());
        }

        if (isFolder)
        {
            const auto box = triangleArea().toFloat().withSizeKeepingCentre (10.0f, 10.0f);
            torq::Path triangle;

            if (collapsed)
                triangle.addTriangle (box.getTopLeft(), box.getBottomLeft(), { box.getRight(), box.getCentreY() });
            else
                triangle.addTriangle (box.getTopLeft(), box.getTopRight(), { box.getCentreX(), box.getBottom() });

            g.setColour (Theme::text);
            g.fillPath (triangle);
            g.setFont (12.0f);
            g.setColour (Theme::dimText);
            g.drawText (torq::String (members) + (members == 1 ? " track" : " tracks") + (collapsed ? ", collapsed" : ""),
                        getLocalBounds().withTrimmedLeft (32).withTrimmedTop (32).withHeight (20), torq::Justification::centredLeft);
        }

        if (group != 0)
        {
            g.setColour (Theme::text);
            g.setFont (11.0f);
            g.drawText ("G" + torq::String (group), torq::Rectangle<int> (getWidth() - 30, getHeight() - 15, 26, 12), torq::Justification::centredRight);
        }

        if (inverted && ! isFolder)
        {
            g.setColour (Theme::warn);
            g.setFont (torq::FontOptions (14.0f, torq::Font::bold));
            g.drawText (torq::String (torq::CharPointer_UTF8 ("\xc3\x98")), name.getX() - 14, name.getY(), 14, name.getHeight(), torq::Justification::centred);
        }

        // Crisp pan value readout beside the rotary pan dial on audio/bus track headers when room permits.
        if (! isInstrument && ! isPattern && ! isFolder && pan.isVisible() && ! pan.getBounds().isEmpty())
        {
            const int rightLimit = (inputButton.isVisible() && ! inputButton.getBounds().isEmpty())
                                       ? inputButton.getX() - 3
                                       : (sendsButton.isVisible() && ! sendsButton.getBounds().isEmpty())
                                             ? sendsButton.getX() - 3
                                             : getWidth() - 14;
            const auto pr = torq::Rectangle<int> (pan.getRight() + 4, pan.getY(), rightLimit - (pan.getRight() + 4), pan.getHeight());
            if (pr.getWidth() >= 20)
            {
                g.setColour (Theme::dimText);
                g.setFont (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold));
                g.drawFittedText (pan.getTextFromValue (pan.getValue()), pr, torq::Justification::centredLeft, 1, 0.85f);
            }
        }

        // Solo safe: a bar under the solo button.
        if (soloSafe && solo.isVisible() && ! solo.getBounds().isEmpty())
        {
            g.setColour (Theme::warn);
            g.fillRect (solo.getBounds().getX() + 3, solo.getBounds().getBottom() + 1, solo.getWidth() - 6, 2);
        }

        g.setColour (hoveringBottomEdge || resizingHeight ? Theme::accent : laneLine);
        g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
        if (hoveringBottomEdge || resizingHeight)
            g.drawHorizontalLine (getHeight() - 2, 0.0f, (float) getWidth());
    }

    void resized() override
    {
        const bool narrow = getWidth() < 185;
        const auto padY = getHeight() < 56 ? 4 : 6;
        const int btnGap = narrow ? 2 : 4;
        const int msW = narrow ? 21 : 26;
        auto r = getLocalBounds().withTrimmedLeft ((narrow ? 7 : 10) + ((inFolder || inPattern) ? folderIndent : 0) + ((isFolder || isPattern) ? 18 : 0)).withTrimmedRight (isFolder ? 0 : (narrow ? 4 : 8)).reduced (narrow ? 2 : 4, padY);
        auto top = r.removeFromTop (24);
        solo.setBounds (top.removeFromRight (msW));
        top.removeFromRight (btnGap);
        mute.setBounds (top.removeFromRight (msW));
        top.removeFromRight (btnGap);

        if (isPattern)
        {
            // Full 3-row Pattern Track layout matching Instrument/Audio tracks:
            // Row 1: Collapse chevron + PAT badge + Track Name + M + S
            // Row 2: Clips/instruments summary + FX button (opens visual Track FX Rack)
            // Row 3: Volume + Pan + Sends + A (backed seamlessly by the linked Pattern Bus)
            auto patR = getLocalBounds().withTrimmedLeft ((narrow ? 5 : 8) + (inFolder ? folderIndent : 0)).withTrimmedRight (narrow ? 6 : 12).reduced (0, padY);
            auto patTop = patR.removeFromTop (24);
            solo.setBounds (patTop.removeFromRight (narrow ? 20 : 24));
            patTop.removeFromRight (btnGap);
            mute.setBounds (patTop.removeFromRight (narrow ? 20 : 24));
            patTop.removeFromRight (btnGap);
            patTop.removeFromLeft (narrow ? 36 : 44);   // room for the collapse chevron + PAT badge pill
            name.setBorderSize (1);
            name.setBounds (patTop);

            patR.removeFromTop (6);
            auto row2 = patR.removeFromTop (24);
            effectsButton.setBounds (row2.removeFromRight (narrow ? 32 : 44));

            patR.removeFromTop (6);
            auto mixRow = patR.removeFromTop (22).withTrimmedLeft (narrow ? 2 : 6);
            automationButton.setBounds (mixRow.removeFromRight (narrow ? 20 : 24));
            mixRow.removeFromRight (btnGap);
            sendsButton.setBounds (mixRow.removeFromRight (narrow ? 36 : 50));
            mixRow.removeFromRight (btnGap);
            const auto panW = 22;
            pan.setBounds (mixRow.removeFromRight (panW));
            mixRow.removeFromRight (btnGap);
            gain.setBounds (mixRow);

            for (auto* c : std::initializer_list<torq::Component*> { &effectsButton, &gain, &pan, &automationButton, &sendsButton })
                if (c->getHeight() < 18 || c->getBottom() > getHeight() - 2)
                    c->setBounds ({});
            return;
        }

        if (isFolder)
        {
            name.setBounds (top);
            r.removeFromTop (26);   // the count of its tracks
            gain.setBounds (r.removeFromTop (22));

            if (gain.getBottom() > getHeight() - 2)
                gain.setBounds ({});

            return;
        }

        if (isInstrument)
        {
            // Dedicated 3-row Instrument Track layout:
            // Row 1: Track Name (full breathing room) + M + S
            // Row 2: Split Instrument Bar ([Instrument Name | ▾]) + FX (signal flow L -> R)
            // Row 3: Compact Volume + Pan + Sends + A
            if (inverted)
                top.removeFromLeft (14);

            name.setBounds (top);
            r.removeFromTop (6);

            auto chainRow = r.removeFromTop (24);
            effectsButton.setBounds (chainRow.removeFromRight (narrow ? 30 : 44));
            chainRow.removeFromRight (btnGap);
            instrumentMenuButton.setBounds (chainRow.removeFromRight (narrow ? 16 : 20));
            instrumentButton.setBounds (chainRow);

            r.removeFromTop (6);
            auto mixRow = r.removeFromTop (22);
            automationButton.setBounds (mixRow.removeFromRight (narrow ? 20 : 24));
            mixRow.removeFromRight (btnGap);
            sendsButton.setBounds (mixRow.removeFromRight (narrow ? 36 : 50));
            mixRow.removeFromRight (btnGap);
            const auto panW = 22;
            pan.setBounds (mixRow.removeFromRight (panW));
            mixRow.removeFromRight (btnGap);
            gain.setBounds (mixRow);

            // In a short lane, drop the mix row first so the one-click Instrument + FX row stays accessible.
            for (auto* c : std::initializer_list<torq::Component*> { &instrumentButton, &instrumentMenuButton, &effectsButton, &gain, &pan, &automationButton, &sendsButton })
                if (c->getHeight() < 18 || c->getBottom() > getHeight() - 2)
                    c->setBounds ({});

            return;
        }

        if (! isBus)
        {
            arm.setBounds (top.removeFromRight (msW));
            top.removeFromRight (btnGap);
        }

        effectsButton.setBounds (top.removeFromRight (narrow ? 28 : 40));

        // Inverted polarity: a Ø before the name.
        if (inverted)
            top.removeFromLeft (14);

        name.setBounds (top);
        r.removeFromTop (8);
        gain.setBounds (r.removeFromTop (22));
        r.removeFromTop (6);
        auto bottom = r.removeFromTop (22);

        automationButton.setBounds (bottom.removeFromRight (narrow ? 20 : 26));
        bottom.removeFromRight (btnGap);
        sendsButton.setBounds (bottom.removeFromRight (narrow ? 38 : 56));
        bottom.removeFromRight (btnGap);

        if (! isBus)
        {
            inputButton.setBounds (bottom.removeFromRight (narrow ? 26 : 40));
            bottom.removeFromRight (btnGap);
        }

        pan.setBounds (bottom.removeFromLeft (torq::jmin (24, bottom.getWidth())));

        // In a short lane, the rows that don't fit (or get squeezed) are left out.
        for (auto* c : std::initializer_list<torq::Component*> { &gain, &pan, &automationButton, &sendsButton, &inputButton })
            if (c->getHeight() < 20 || c->getBottom() > getHeight() - 2)
                c->setBounds ({});
    }

    bool overBottomEdge (int y) const noexcept
    {
        return y >= getHeight() - 6 && y <= getHeight();
    }

    void mouseMove (const torq::MouseEvent& e) override
    {
        const auto localPos = e.getEventRelativeTo (this).getPosition();
        const auto onEdge = e.eventComponent == this && overBottomEdge (localPos.y);
        if (std::exchange (hoveringBottomEdge, onEdge) != onEdge)
            repaint();
        setMouseCursor (onEdge ? torq::MouseCursor::UpDownResizeCursor : torq::MouseCursor::NormalCursor);

        const auto overMeter = e.eventComponent == this && ! isFolder && ! isVca && meterArea().expanded (2).contains (localPos);
        if (overMeter)
            setTooltip (clipped
                            ? "Track output meter (post-fader) - clipped (>= 0 dBFS). Lower track volume or FX output, or click to clear."
                            : "Track output meter (post-fader). Click to clear clip light.");
        else
            setTooltip ({});
    }

    void mouseExit (const torq::MouseEvent&) override
    {
        setTooltip ({});
        setMouseCursor (torq::MouseCursor::NormalCursor);
        if (std::exchange (hoveringBottomEdge, false))
            repaint();
    }

    void mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel) override
    {
        if ((e.eventComponent == &gain && gain.isEnabled()) || (e.eventComponent == &pan && pan.isEnabled()))
            return;

        Component::mouseWheelMove (e, wheel);
    }

    void mouseDown (const torq::MouseEvent& e) override
    {
        resizingHeight = false;

        if (e.eventComponent == this && ! e.mods.isPopupMenu() && overBottomEdge (e.y))
        {
            resizingHeight = true;
            resizeAllTracks = e.mods.isShiftDown();
            resizeStartY = e.getScreenPosition().y;
            resizeStartHeight = view.getTrackHeight (trackId);
            view.selectTrack (index());
            repaint();
            return;
        }

        // Clicking anywhere on a track header (including its name, sliders, or buttons) selects that track.
        view.selectTrack (index());

        if (e.eventComponent != this)
        {
            if (e.mods.isPopupMenu())
            {
                if (e.eventComponent == &instrumentButton)
                    view.showInstrumentMenu (trackId, instrumentButton);
                else if (e.eventComponent == &name)
                    showGroupMenu();
            }

            return;
        }

        if (! isFolder && ! isVca && ! e.mods.isPopupMenu() && meterArea().expanded (2).contains (e.getPosition()))
            clearClip();
        else if (e.mods.isPopupMenu())
            showGroupMenu();
        else if (isFolder && triangleArea().contains (e.getPosition()))
            view.setFolderCollapsed (trackId, ! collapsed);
        else if (isPattern && triangleArea().contains (e.getPosition()))
            view.setPatternTrackCollapsed (trackId, ! collapsed);
    }

    void mouseDoubleClick (const torq::MouseEvent& e) override
    {
        if (e.eventComponent == this && overBottomEdge (e.y))
        {
            if (e.mods.isShiftDown())
            {
                view.setLaneHeight (MultitrackView::trackHeight);
                if (view.onLaneHeightChanged != nullptr)
                    view.onLaneHeightChanged (view.getLaneHeight());
            }
            else
            {
                view.resetTrackHeight (trackId);
            }
        }
    }

    /** Where a folder's collapse triangle is. */
    torq::Rectangle<int> triangleArea() const    { return isPattern ? torq::Rectangle<int> (6 + (inFolder ? folderIndent : 0), 6, 16, 24) : torq::Rectangle<int> (8, 6, 20, 24); }

    void showGroupMenu()
    {
        const auto* t = view.engine.session.getState()->findTrack (trackId);

        if (t == nullptr)
            return;

        // Groups link tracks' volume, mute and solo.
        torq::PopupMenu groups;
        groups.addItem ("None", true, t->group == 0, [this] { view.setTrackGroup (trackId, 0); });

        for (int g = 1; g <= SessionTrack::maxGroups; ++g)
            groups.addItem ("Group " + torq::String (g), true, t->group == g, [this, g] { view.setTrackGroup (trackId, g); });

        torq::PopupMenu colours;
        colours.addItem ("Automatic", true, t->colour < 0, [this] { view.setTrackColour (trackId, -1); });

        for (int c = 0; c < (int) TrackColours::palette.size(); ++c)
        {
            torq::PopupMenu::Item item (TrackColours::palette[(size_t) c].name);
            item.setTicked (t->colour == c);
            item.setColour (torq::Colour (TrackColours::palette[(size_t) c].argb));
            item.setAction ([this, c] { view.setTrackColour (trackId, c); });
            colours.addItem (std::move (item));
        }

        torq::PopupMenu menu;

        // The master: no folder, VCA, group, solo, hiding or deleting; it is always there, last.
        if (t->isMaster)
        {
            menu.addSubMenu ("Automation", view.automationMenuFor (trackId));
            menu.addSeparator();
            menu.addItem ("Invert Polarity", true, t->invertPolarity, [this, on = t->invertPolarity] { view.setTrackPolarityInverted (trackId, ! on); });

            if (view.addMidiLearnMenu != nullptr)
                view.addMidiLearnMenu (menu, trackId);

            menu.addSubMenu ("Colour", colours);
            menu.addItem ("Note...", [this] { view.askForTrackNote (trackId); });
            menu.addSeparator();
            view.addTrackItems (menu, trackId);
            menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
            return;
        }

        // Direct access to Automation envelopes/modes and 3D Spatial routing right from the track context menu.
        if (! t->isFolder && ! t->isPattern)
            menu.addSubMenu ("Automation", view.automationMenuFor (trackId));

        if (! t->isControl() && ! t->isPattern)
            menu.addSubMenu ("3D Spatial", view.spatialMenuFor (trackId));

        if (! t->isFolder && ! t->isPattern)
            menu.addSeparator();

        // Folders hold tracks and buses, not other folders.
        if (! t->isFolder)
        {
            torq::PopupMenu folders;
            folders.addItem ("None", true, t->folderId == 0, [this] { view.setTrackFolder (trackId, 0); });

            for (auto& f : view.engine.session.getState()->tracks)
                if (f.isFolder)
                    folders.addItem (f.name, true, t->folderId == f.id, [this, id = f.id] { view.setTrackFolder (trackId, id); });

            folders.addSeparator();
            folders.addItem ("New Folder", [this] { view.addFolderAround (trackId); });
            menu.addSubMenu ("Folder", folders);

            if (t->folderId != 0)
                menu.addItem ("Take Out of Folder", [this] { view.setTrackFolder (trackId, 0); });
        }

        // VCA faders take tracks and buses, not folders, VCAs, or pattern lanes.
        if (! t->isControl() && ! t->isPattern)
        {
            torq::PopupMenu vcas;
            vcas.addItem ("None", true, t->vcaId == 0, [this] { view.setTrackVca (trackId, 0); });

            for (auto& v : view.engine.session.getState()->tracks)
                if (v.isVca)
                    vcas.addItem (v.name, true, t->vcaId == v.id, [this, id = v.id] { view.setTrackVca (trackId, id); });

            vcas.addSeparator();
            vcas.addItem ("New VCA Fader", [this] { view.addVca (trackId); });
            menu.addSubMenu ("VCA", vcas);
        }
        else if (t->isFolder)
        {
            menu.addItem (t->collapsed ? "Expand" : "Collapse", [this, c = t->collapsed] { view.setFolderCollapsed (trackId, ! c); });
        }
        else if (t->isPattern)
        {
            menu.addItem (t->collapsed ? "Expand Pattern Instruments" : "Collapse Pattern Instruments",
                          [this, c = t->collapsed] { view.setPatternTrackCollapsed (trackId, ! c); });
            menu.addItem ("Pattern Track FX...", [this] { view.showEffectsMenu (trackId, effectsButton); });
            if (t->patternBusId != 0)
            {
                if (const auto* bus = view.engine.session.getState()->findTrack (t->patternBusId))
                    menu.addItem (bus->hidden ? "Show Pattern FX Bus in Timeline" : "Hide Pattern FX Bus from Timeline",
                                  [this, bid = bus->id, h = bus->hidden] { view.setTrackHidden (bid, ! h); });
            }
        }

        if (! t->isPattern)
        {
            menu.addSubMenu ("Group", groups);
            menu.addItem ("Solo Safe", true, t->soloSafe, [this, safe = t->soloSafe] { view.setTrackSoloSafe (trackId, ! safe); });

            if (! t->isControl())
                menu.addItem ("Invert Polarity", true, t->invertPolarity, [this, on = t->invertPolarity] { view.setTrackPolarityInverted (trackId, ! on); });

            if (view.addMidiLearnMenu != nullptr)
                view.addMidiLearnMenu (menu, trackId);
        }

        if (! t->isControl() && ! t->isBus && ! t->isPattern)
        {
            // An instrument track holds note clips alone, an audio track audio clips alone: one
            // with no clips of its own kind can become the other kind.
            const auto canTurn = ! t->isFrozen() && ! t->isWide() && (t->isInstrument ? t->noteClips.empty() : t->clips.empty());
            menu.addItem ("Instrument Track", canTurn, t->isInstrument, [this, on = t->isInstrument] { view.setTrackKind (trackId, ! on); });
            menu.addItem ("Musical Timebase", true, t->musical, [this, on = t->musical] { view.setTrackMusical (trackId, ! on); });

            if (t->isInstrument)
            {
                menu.addSubMenu ("Instrument", view.instrumentMenuFor (trackId), ! t->isFrozen());
                menu.addItem ("Add Notes...", ! t->isFrozen() && view.onEditNotes != nullptr, false, [this] { view.onEditNotes (trackId, 0); });
                menu.addItem ("Add Trigger", ! t->isFrozen(), false, [this] { view.addTrigger (trackId); });
            }
            else
            {
                menu.addItem ("5.1 Track", ! t->isFrozen(), t->fiveOne, [this, on = t->fiveOne] { view.setTrackChannels (trackId, on ? 2 : 6); });
                menu.addItem ("7.1 Track", ! t->isFrozen(), t->sevenOne, [this, on = t->sevenOne] { view.setTrackChannels (trackId, on ? 2 : 8); });
            }
        }

        menu.addSubMenu ("Colour", colours);
        menu.addItem ("Note...", [this] { view.askForTrackNote (trackId); });
        menu.addItem ("Hide", [this] { view.setTrackHidden (trackId, true); });
        menu.addSeparator();

        if (t->isFolder)
        {
            menu.addItem ("Delete Folder, Keep Its Tracks", [this] { view.deleteTrack (trackId); });
            menu.addItem ("Delete Folder and Its Tracks", [this] { view.deleteTrack (trackId, true); });
        }
        else
        {
            menu.addItem (t->isBus ? "Delete Bus" : "Delete Track", [this] { view.deleteTrack (trackId); });
        }

        menu.addSeparator();
        view.addTrackItems (menu, trackId);
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
    }

    // Dragged by its bottom edge, resizes this track's lane (Shift-drag resizes all tracks);
    // dragged by its background, moves its track.
    void mouseDrag (const torq::MouseEvent& e) override
    {
        if (resizingHeight)
        {
            const auto target = resizeStartHeight + (e.getScreenPosition().y - resizeStartY);
            if (resizeAllTracks || e.mods.isShiftDown())
                view.setLaneHeight (target);
            else
                view.setTrackHeight (trackId, target);
            return;
        }

        if (e.eventComponent != this || (e.getDistanceFromDragStartY() == 0 && view.trackDropIndex < 0))
            return;

        const auto y = e.getEventRelativeTo (&view).position.y;
        view.trackDropIndex = torq::jlimit (0, torq::jmax (0, (int) view.shown().tracks.size() - 1), view.trackAt ((int) y));
        view.repaint();
    }

    void mouseUp (const torq::MouseEvent& e) override
    {
        if (std::exchange (resizingHeight, false))
        {
            const auto all = std::exchange (resizeAllTracks, false);
            if (all && view.onLaneHeightChanged != nullptr)
                view.onLaneHeightChanged (view.getLaneHeight());
            repaint();
            return;
        }

        if (e.eventComponent != this)
            return;

        const auto to = std::exchange (view.trackDropIndex, -1);
        view.repaint();

        if (to >= 0)
            view.dropTrack (index(), to);
    }

    const torq::uint32 trackId;

private:
    int index() const
    {
        const auto& tracks = view.shown().tracks;

        for (size_t i = 0; i < tracks.size(); ++i)
            if (tracks[i].id == trackId)
                return (int) i;

        return -1;
    }

    MultitrackView& view;
    int group = 0;
    torq::Label name;
    torq::TextButton effectsButton { "FX" }, instrumentButton { "+ Instrument" }, instrumentMenuButton { torq::String (torq::CharPointer_UTF8 ("\xe2\x96\xbe")) },
                     arm { "R" }, mute { "M" }, solo { "S" }, sendsButton { "Sends" }, inputButton { "In" }, automationButton { "A" };
    torq::Slider gain, pan;
    torq::Colour colour;
    bool isSelected = false, isBus = false, isFolder = false, isVca = false, isInstrument = false, isPattern = false, collapsed = false, inFolder = false, inPattern = false, hasPatternBus = false, soloSafe = false, inverted = false;
    int members = 0, patternClipsCount = 0, patternChannelsCount = 0;
    float levels[2] {}, holds[2] {};
    int holdLeft[2] {};
    bool showingInput = false, clipped = false;
    bool mixSynced = false, fxSynced = false;
    MixScene::Strip lastMix;
    torq::uint32 lastFxEdits = 0;
    bool resizingHeight = false, resizeAllTracks = false, hoveringBottomEdge = false;
    int resizeStartY = 0, resizeStartHeight = MultitrackView::trackHeight;
    static constexpr int folderIndent = 8;
};

//==============================================================================
/** A track's routing: its output (the mix or a bus), ducking under another track, one row per
    bus for its sends (on/off, level, before or after the track's volume), and a button that
    makes a new bus with a send to it. A bus's has only its output: the mix, or another bus that
    doesn't play into it. Follows the session, so undo shows here too. */
class MultitrackView::SendsPanel final : public torq::Component,
                                         private torq::ChangeListener
{
public:
    SendsPanel (AudioEngine& e, torq::uint32 id) : engine (e), trackId (id)
    {
        titleLabel.setFont (torq::FontOptions (13.0f, torq::Font::bold));
        addAndMakeVisible (titleLabel);
        summaryLabel.setFont (torq::FontOptions (11.5f));
        summaryLabel.setJustificationType (torq::Justification::centredRight);
        Theme::follow (summaryLabel, torq::Label::textColourId, Theme::dimText);
        addAndMakeVisible (summaryLabel);

        const torq::Component::SafePointer<SendsPanel> safe (this);

        closeButton.setTooltip ("Close Routing & Sends");
        closeButton.onClick = [safe]
        {
            if (safe == nullptr)
                return;
            if (auto* box = dynamic_cast<torq::CallOutBox*> (safe->getParentComponent()))
                box->dismiss();
        };
        addAndMakeVisible (closeButton);

        newBus.onClick = [safe]
        {
            if (safe == nullptr)
                return;
            auto next = *safe->engine.session.getState();
            const auto busId = next.addBus().id;
            SessionEdits::setSend (next, safe->trackId, { busId, 0.0f, false });
            safe->engine.session.apply (std::move (next), "Add Bus and Send");
        };

        output.onChange = [safe]
        {
            if (safe == nullptr)
                return;
            const auto index = safe->output.getSelectedId() - 1;

            if (! torq::isPositiveAndBelow (index, (int) safe->outputChoices.size()))
                return;

            const auto [busId, pair] = safe->outputChoices[(size_t) index];
            auto next = *safe->engine.session.getState();

            if (pair >= 0 ? SessionEdits::setTrackDeviceOutput (next, safe->trackId, pair)
                          : SessionEdits::setTrackOutput (next, safe->trackId, busId))
                safe->engine.session.apply (std::move (next), "Track Output");
        };
        output.setTooltip ("Where this track plays: Master/Mix (Default), a bus, or a hardware output pair");
        addAndMakeVisible (outputLabel);
        addAndMakeVisible (output);
        outputLabel.setText ("Output", torq::dontSendNotification);

        duckKey.setTooltip ("Bring this track down while another track is heard (sidechain ducking)");
        duckKey.onChange = [safe] { if (safe != nullptr) safe->applyDucking ("Duck Under", false); };
        duckLabel.setText ("Duck under", torq::dontSendNotification);
        addAndMakeVisible (duckLabel);
        addAndMakeVisible (duckKey);

        const auto setUp = [this, safe] (torq::Slider& s, double lo, double hi, double step, double mid, const torq::String& suffix, const torq::String& tip)
        {
            s.setSliderStyle (torq::Slider::LinearBar);
            s.setRange (lo, hi, step);
            s.setSkewFactorFromMidPoint (mid);
            s.setTextValueSuffix (suffix);
            s.setTooltip (tip);
            Theme::follow (s, torq::Slider::trackColourId, Theme::lineStrong);
            s.onValueChange = [safe] { if (safe != nullptr) safe->applyDucking ("Ducking", true); };
            addAndMakeVisible (s);
        };

        setUp (duckAmount, -60.0, -1.0, 0.5, -12.0, " dB down", "How far the track comes down");
        setUp (duckThreshold, -80.0, 0.0, 0.5, -40.0, " dB key", "How loud the other track must be to bring it down");
        setUp (duckAttack, 1.0, 500.0, 1.0, 20.0, " ms attack", "How quickly it comes down");
        setUp (duckRelease, 10.0, 5000.0, 10.0, 400.0, " ms release", "How slowly it goes back up");

        sendsHeading.setFont (torq::FontOptions (11.5f, torq::Font::bold));
        sendsHeading.setText ("BUS SENDS", torq::dontSendNotification);
        Theme::follow (sendsHeading, torq::Label::textColourId, Theme::dimText);
        addAndMakeVisible (sendsHeading);

        addAndMakeVisible (newBus);
        addChildComponent (empty);
        empty.setText ("No buses yet. Click + New Bus to add a send.", torq::dontSendNotification);
        Theme::follow (empty, torq::Label::textColourId, Theme::dimText);
        engine.session.addChangeListener (this);
        refresh();
    }

    ~SendsPanel() override
    {
        engine.session.removeChangeListener (this);
    }

    void paint (torq::Graphics& g) override
    {
        g.setColour (Theme::line.withAlpha (0.65f));
        g.drawHorizontalLine (34, 8.0f, (float) getWidth() - 8.0f);
        if (sendsHeading.isVisible())
            g.drawHorizontalLine (sendsHeading.getY() - 5, 8.0f, (float) getWidth() - 8.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto hdr = r.removeFromTop (24);
        closeButton.setBounds (hdr.removeFromRight (22).reduced (0, 2));
        hdr.removeFromRight (6);
        summaryLabel.setBounds (hdr.removeFromRight (185));
        titleLabel.setBounds (hdr);
        r.removeFromTop (8);

        auto top = r.removeFromTop (rowHeight).reduced (0, 2);
        outputLabel.setBounds (top.removeFromLeft (86));
        output.setBounds (top);

        if (duckKey.isVisible())
        {
            r.removeFromTop (2);
            auto duck = r.removeFromTop (rowHeight).reduced (0, 2);
            duckLabel.setBounds (duck.removeFromLeft (86));
            duckKey.setBounds (duck);

            for (auto pair : { std::pair { &duckAmount, &duckThreshold }, std::pair { &duckAttack, &duckRelease } })
            {
                auto line = r.removeFromTop (26).reduced (0, 2);
                pair.first->setBounds (line.removeFromLeft (line.getWidth() / 2 - 3));
                line.removeFromLeft (6);
                pair.second->setBounds (line);
            }
        }

        r.removeFromTop (12);
        sendsHeading.setBounds (r.removeFromTop (18));
        r.removeFromTop (2);

        for (auto* row : rows)
        {
            auto line = r.removeFromTop (rowHeight).reduced (0, 2);
            row->on.setBounds (line.removeFromLeft (134));
            row->pre.setBounds (line.removeFromRight (44));
            line.removeFromRight (4);
            row->level.setBounds (line);
        }

        if (rows.isEmpty())
            empty.setBounds (r.removeFromTop (24));

        r.removeFromTop (6);
        newBus.setBounds (r.removeFromTop (26).removeFromLeft (126));
    }

private:
    struct Row
    {
        torq::uint32 busId = 0;
        torq::ToggleButton on;
        torq::Slider level;
        torq::TextButton pre { "Pre" };
    };

    static constexpr int panelWidth = 420;
    static constexpr int rowHeight = 30;
    torq::Label titleLabel, summaryLabel, sendsHeading;
    torq::TextButton closeButton { "x" };
    torq::Label outputLabel, duckLabel;
    torq::ComboBox output, duckKey;
    torq::Slider duckAmount, duckThreshold, duckAttack, duckRelease;
    std::vector<std::pair<torq::uint32, int>> outputChoices;   // the output list's items: a bus (0 for the mix) or an interface pair
    std::vector<torq::uint32> keyChoices;      // the tracks in the duck-under list, after None

    void applyDucking (const torq::String& description, bool merge)
    {
        const auto index = duckKey.getSelectedItemIndex();
        const auto keyId = (index > 0 && (size_t) (index - 1) < keyChoices.size()) ? keyChoices[(size_t) (index - 1)] : 0u;
        const Ducking d { keyId, (float) duckAmount.getValue(), (float) duckThreshold.getValue(),
                          (float) duckAttack.getValue(), (float) duckRelease.getValue() };
        auto next = *engine.session.getState();

        if (SessionEdits::setDucking (next, trackId, d))
            engine.session.apply (std::move (next), description, merge);
        else
            refresh();   // refused (a loop): show what it is
    }

    void changeListenerCallback (torq::ChangeBroadcaster*) override  { refresh(); }

    /** The send as the row shows it now. */
    SessionSend sendFrom (const Row& row) const
    {
        return { row.busId, (float) row.level.getValue(), row.pre.getToggleState() };
    }

    void apply (const Row& row, const torq::String& description, bool merge)
    {
        auto next = *engine.session.getState();

        if (row.on.getToggleState())
            SessionEdits::setSend (next, trackId, sendFrom (row));
        else
            SessionEdits::removeSend (next, trackId, row.busId);

        engine.session.apply (std::move (next), description, merge);
    }

    void applySize (int w, int h)
    {
        if (getWidth() != w || getHeight() != h)
        {
            setSize (w, h);
            if (auto* box = dynamic_cast<torq::CallOutBox*> (getParentComponent()))
                box->setSize (w + 16, h + 16);
        }
        resized();
    }

    void refresh()
    {
        const auto current = engine.session.getState();
        const auto* track = current->findTrack (trackId);
        const torq::String defaultOutName = current->findMaster() != nullptr ? "Master (Default)" : "Mix (Default)";
        titleLabel.setText (track != nullptr ? track->name : torq::String ("Track Routing"), torq::dontSendNotification);

        std::vector<const SessionTrack*> buses;

        for (auto& t : current->tracks)
            if (t.takesBusInput())
                buses.push_back (&t);

        output.clear (torq::dontSendNotification);
        outputChoices.assign (1, { 0u, -1 });
        output.addItem (defaultOutName, 1);

        // A bus can't play into itself, nor into a bus that plays into it.
        bool addedBusHeading = false;
        for (auto* bus : buses)
        {
            if (track != nullptr && track->isBus && (bus->id == trackId || current->feeds (*bus, trackId)))
                continue;

            if (! addedBusHeading)
            {
                output.addSectionHeading ("Buses");
                addedBusHeading = true;
            }
            outputChoices.push_back ({ bus->id, -1 });
            output.addItem (bus->name, (int) outputChoices.size());
        }

        // The interface's output pairs, past the rack; one the session names that this interface
        // doesn't have is listed too, so it shows.
        const auto names = engine.getDeviceOutputChannelNames();
        const auto pairs = torq::jmin (names.size() / 2, SessionTrack::maxDeviceOutputs / 2);
        const auto chosen = track != nullptr && track->outputBusId == 0 ? track->deviceOutput : -1;

        if (pairs > 0 || chosen >= 2 * pairs)
            output.addSectionHeading ("Interface outputs");

        for (int p = 0; p < pairs; ++p)
        {
            outputChoices.push_back ({ 0u, 2 * p });
            output.addItem (names[2 * p] + " / " + names[2 * p + 1], (int) outputChoices.size());
        }

        if (chosen >= 2 * pairs && chosen >= 0)
        {
            outputChoices.push_back ({ 0u, chosen });
            output.addItem ("Out " + torq::String (chosen + 1) + "/" + torq::String (chosen + 2) + " (not on this interface)", (int) outputChoices.size());
        }

        const auto now = std::pair<torq::uint32, int> { track != nullptr ? track->outputBusId : 0u, track != nullptr && track->outputBusId == 0 ? track->deviceOutput : -1 };
        const auto out = std::find (outputChoices.begin(), outputChoices.end(), now);
        const int selectedOutId = out == outputChoices.end() ? 1 : (int) (out - outputChoices.begin()) + 1;
        output.setSelectedId (selectedOutId, torq::dontSendNotification);

        // Build a concise routing status label in the header so default vs custom routing is unmistakable.
        torq::String outSummary;
        if (selectedOutId == 1)
            outSummary = "Out: " + defaultOutName;
        else if (track != nullptr && track->outputBusId != 0)
        {
            const auto* outBus = current->findTrack (track->outputBusId);
            outSummary = "Out: " + (outBus != nullptr ? outBus->name : torq::String ("Bus"));
        }
        else if (chosen >= 0)
            outSummary = "Out: Ch " + torq::String (chosen + 1) + "/" + torq::String (chosen + 2);

        const bool isBusTrack = track != nullptr && track->isBus;
        for (auto* c : std::initializer_list<torq::Component*> { &duckLabel, &duckKey, &duckAmount, &duckThreshold, &duckAttack, &duckRelease })
            c->setVisible (! isBusTrack);
        for (auto* c : std::initializer_list<torq::Component*> { &sendsHeading, &newBus })
            c->setVisible (true);

        if (! isBusTrack)
        {
            duckKey.clear (torq::dontSendNotification);
            duckKey.addItem ("None (Off)", 1);
            keyChoices.clear();

            for (auto& t : current->tracks)
            {
                if (! t.isBus && ! t.isControl() && ! t.isPattern && t.id != trackId)
                {
                    keyChoices.push_back (t.id);
                    duckKey.addItem (t.name, (int) keyChoices.size() + 1);
                }
            }

            const auto ducking = track != nullptr ? track->ducking : Ducking();
            const auto key = std::find (keyChoices.begin(), keyChoices.end(), ducking.keyTrackId);
            duckKey.setSelectedItemIndex (key == keyChoices.end() ? 0 : (int) (key - keyChoices.begin()) + 1, torq::dontSendNotification);
            duckAmount.setValue (ducking.amountDb, torq::dontSendNotification);
            duckThreshold.setValue (ducking.thresholdDb, torq::dontSendNotification);
            duckAttack.setValue (ducking.attackMs, torq::dontSendNotification);
            duckRelease.setValue (ducking.releaseMs, torq::dontSendNotification);

            for (auto* s : { &duckAmount, &duckThreshold, &duckAttack, &duckRelease })
            {
                s->setEnabled (ducking.isOn());
                s->setAlpha (ducking.isOn() ? 1.0f : 0.45f);
            }
        }

        // Buses available as send targets (for a bus track, exclude itself and any bus feeding it to prevent cycles).
        std::vector<const SessionTrack*> sendBuses;
        for (auto* bus : buses)
        {
            if (isBusTrack && (bus->id == trackId || current->feeds (*bus, trackId)))
                continue;
            sendBuses.push_back (bus);
        }

        const int activeSends = track != nullptr ? (int) track->sends.size() : 0;
        if (activeSends > 0)
            outSummary << "  ·  " << activeSends << (activeSends == 1 ? " send" : " sends");
        summaryLabel.setText (outSummary, torq::dontSendNotification);

        auto same = track != nullptr && (int) sendBuses.size() == rows.size();

        for (size_t i = 0; same && i < sendBuses.size(); ++i)
            same = rows[(int) i]->busId == sendBuses[i]->id;

        if (! same)
        {
            rows.clear();

            for (auto* bus : sendBuses)
            {
                auto* row = rows.add (new Row());
                row->busId = bus->id;
                row->level.setSliderStyle (torq::Slider::LinearBar);
                row->level.setRange (-60.0, 12.0, 0.1);
                row->level.setSkewFactorFromMidPoint (-12.0);
                row->level.setDoubleClickReturnValue (true, 0.0);
                row->level.setTextValueSuffix (" dB");
                Theme::follow (row->level, torq::Slider::trackColourId, Theme::lineStrong);
                row->pre.setClickingTogglesState (true);
                row->pre.setTooltip ("Send before the track's volume");
                Theme::follow (row->pre, torq::TextButton::buttonOnColourId, Theme::accentDeep);

                // Turning a level or Pre on a send that is off turns it on.
                const torq::Component::SafePointer<SendsPanel> safe (this);
                const auto bid = bus->id;
                auto findRow = [safe, bid]() -> Row*
                {
                    if (safe == nullptr)
                        return nullptr;
                    for (auto* r : safe->rows)
                        if (r->busId == bid)
                            return r;
                    return nullptr;
                };
                row->on.onClick = [safe, findRow]
                {
                    if (auto* r = findRow())
                        safe->apply (*r, r->on.getToggleState() ? "Add Send" : "Remove Send", false);
                };
                row->level.onValueChange = [safe, findRow]
                {
                    if (auto* r = findRow())
                    {
                        r->on.setToggleState (true, torq::dontSendNotification);
                        safe->apply (*r, "Send Level", true);
                    }
                };
                row->pre.onClick = [safe, findRow]
                {
                    if (auto* r = findRow())
                    {
                        r->on.setToggleState (true, torq::dontSendNotification);
                        safe->apply (*r, "Send Before or After Volume", false);
                    }
                };

                for (auto* c : std::initializer_list<torq::Component*> { &row->on, &row->level, &row->pre })
                    addAndMakeVisible (c);
            }
        }

        empty.setVisible (rows.isEmpty());

        for (auto* row : rows)
        {
            const auto* bus = current->findTrack (row->busId);
            const auto* send = track != nullptr ? track->findSend (row->busId) : nullptr;
            row->on.setButtonText (bus != nullptr ? bus->name : torq::String());
            row->on.setToggleState (send != nullptr, torq::dontSendNotification);
            row->pre.setToggleState (send != nullptr && send->preFader, torq::dontSendNotification);

            if (! row->level.isMouseButtonDown())
                row->level.setValue (send != nullptr ? send->gainDb : 0.0, torq::dontSendNotification);

            row->level.setAlpha (send != nullptr ? 1.0f : 0.45f);
        }

        const int sendsBodyH = rows.isEmpty() ? 24 : rows.size() * rowHeight;
        const int duckH = isBusTrack ? 0 : (2 + rowHeight + 52);
        const int totalH = 16 + 24 + 8 + rowHeight + duckH + 12 + 18 + 2 + sendsBodyH + 6 + 26 + 4;
        applySize (panelWidth, totalH);
    }

    AudioEngine& engine;
    const torq::uint32 trackId;
    torq::OwnedArray<Row> rows;
    torq::Label empty;
    torq::TextButton newBus { "+ New Bus" };
};

//==============================================================================
/** Visual per-track / Pattern Track FX Rack popover matching Master Bus Effects:
    one-click bypass, Edit, reorder up/down, Sidechain key, remove, and + Add Effect,
    plus direct drill-in to every instrument channel's FX when opened on a Pattern Track. */
class MultitrackView::TrackFxPanel final : public torq::Component,
                                           private torq::ChangeListener
{
public:
    TrackFxPanel (MultitrackView& v, torq::uint32 id) : view (v), trackId (id)
    {
        const torq::Component::SafePointer<TrackFxPanel> safe (this);

        backButton.setTooltip ("Back to Pattern Track FX");
        backButton.onClick = [safe]
        {
            if (safe != nullptr && safe->returnPatternTrackId != 0)
            {
                safe->trackId = safe->returnPatternTrackId;
                safe->returnPatternTrackId = 0;
                safe->refresh();
            }
        };
        addChildComponent (backButton);

        titleLabel.setFont (torq::FontOptions (13.5f, torq::Font::bold));
        addAndMakeVisible (titleLabel);

        addButton.setTooltip ("Insert a built-in or third-party effect onto this track");
        addButton.onClick = [safe] { if (safe != nullptr) safe->showAddMenu(); };
        addAndMakeVisible (addButton);

        closeButton.setTooltip ("Close Track Effects");
        closeButton.onClick = [safe]
        {
            if (safe == nullptr)
                return;
            if (auto* box = dynamic_cast<torq::CallOutBox*> (safe->getParentComponent()))
                box->dismiss();
        };
        addAndMakeVisible (closeButton);

        emptyLabel.setText ("No effects yet. Click + Add Effect to insert a plug-in.", torq::dontSendNotification);
        Theme::follow (emptyLabel, torq::Label::textColourId, Theme::dimText);
        addChildComponent (emptyLabel);

        channelsHeading.setFont (torq::FontOptions (11.0f, torq::Font::bold));
        channelsHeading.setText ("PATTERN CHANNELS", torq::dontSendNotification);
        Theme::follow (channelsHeading, torq::Label::textColourId, Theme::dimText);
        addChildComponent (channelsHeading);

        busVisButton.setTooltip ("Show or hide the Pattern Track's linked FX Bus as its own timeline lane");
        busVisButton.onClick = [safe]
        {
            if (safe == nullptr)
                return;
            const auto busId = safe->view.ensurePatternBusId (safe->trackId);
            if (busId == 0)
                return;
            auto next = *safe->view.engine.session.getState();
            for (auto& tr : next.tracks)
                if (tr.id == busId)
                {
                    tr.hidden = ! tr.hidden;
                    break;
                }
            safe->view.engine.session.apply (std::move (next), "Toggle Pattern FX Bus Lane");
        };
        addChildComponent (busVisButton);

        view.engine.addChangeListener (this);
        view.engine.session.addChangeListener (this);
        refresh();
    }

    ~TrackFxPanel() override
    {
        view.engine.removeChangeListener (this);
        view.engine.session.removeChangeListener (this);
    }

    void paint (torq::Graphics& g) override
    {
        g.fillAll (Theme::surface);
        g.setColour (Theme::line.withAlpha (0.65f));
        g.drawHorizontalLine (40, 10.0f, (float) getWidth() - 10.0f);
        if (channelsHeading.isVisible())
            g.drawHorizontalLine (channelsHeading.getY() - 6, 10.0f, (float) getWidth() - 10.0f);
    }

    void paintOverChildren (torq::Graphics& g) override
    {
        if (dragFromRow < 0 || dropGap < 0 || slotRows.isEmpty())
            return;
        if (dropGap == dragFromRow || dropGap == dragFromRow + 1)
            return;

        float lineY = 0.0f;
        if (dropGap == 0)
            lineY = (float) slotRows[0]->getY() - 2.0f;
        else if (dropGap >= slotRows.size())
            lineY = (float) slotRows.getLast()->getBottom() + 2.0f;
        else
            lineY = 0.5f * (float) (slotRows[dropGap - 1]->getBottom() + slotRows[dropGap]->getY());

        const float x1 = 10.0f;
        const float x2 = (float) getWidth() - 10.0f;
        g.setColour (Theme::brandOrange());
        g.fillRoundedRectangle (x1 + 4.0f, lineY - 1.5f, x2 - x1 - 8.0f, 3.0f, 1.5f);
        g.fillEllipse (x1, lineY - 4.0f, 8.0f, 8.0f);
        g.fillEllipse (x2 - 8.0f, lineY - 4.0f, 8.0f, 8.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto hdr = r.removeFromTop (28);
        closeButton.setBounds (hdr.removeFromRight (24).reduced (0, 2));
        hdr.removeFromRight (6);
        addButton.setBounds (hdr.removeFromRight (108).reduced (0, 1));
        hdr.removeFromRight (8);
        if (backButton.isVisible())
        {
            backButton.setBounds (hdr.removeFromLeft (68).reduced (0, 2));
            hdr.removeFromLeft (6);
        }
        titleLabel.setBounds (hdr);
        r.removeFromTop (10);

        if (slotRows.isEmpty())
        {
            emptyLabel.setBounds (r.removeFromTop (28));
        }
        else
        {
            for (auto* row : slotRows)
            {
                row->setBounds (r.removeFromTop (slotRowH));
                r.removeFromTop (4);
            }
        }

        if (channelsHeading.isVisible())
        {
            r.removeFromTop (10);
            auto chHdr = r.removeFromTop (20);
            if (busVisButton.isVisible())
                busVisButton.setBounds (chHdr.removeFromRight (118));
            channelsHeading.setBounds (chHdr);
            r.removeFromTop (4);

            for (auto* ch : channelRows)
            {
                ch->setBounds (r.removeFromTop (channelRowH));
                r.removeFromTop (3);
            }
        }
    }

private:
    int computeDropGap (int panelY) const
    {
        int gap = 0;
        for (int i = 0; i < slotRows.size(); ++i)
            if (panelY > slotRows[i]->getBounds().getCentreY())
                gap = i + 1;
        return gap;
    }

    void updateDrag (int rowIdx, int panelY)
    {
        dragFromRow = rowIdx;
        dropGap = computeDropGap (panelY);
        repaint();
    }

    void finishDrag (torq::uint32 fxOwnerId)
    {
        const int fromRow = dragFromRow;
        const int gap = dropGap;
        dragFromRow = -1;
        dropGap = -1;
        repaint();

        if (fromRow < 0 || fromRow >= slotRows.size() || gap < 0)
            return;
        if (gap == fromRow || gap == fromRow + 1)
            return;

        const int targetRow = (gap > fromRow) ? (gap - 1) : gap;
        if (targetRow < 0 || targetRow >= slotRows.size() || targetRow == fromRow)
            return;

        const int fromSlot = slotRows[fromRow]->slot;
        const int toSlot = slotRows[targetRow]->slot;
        if (fromSlot != toSlot)
            view.engine.moveTrackPlugin (fxOwnerId, fromSlot, toSlot);
    }

    struct SlotRow final : public torq::Component
    {
        struct SlotBody final : public torq::Component,
                                public torq::SettableTooltipClient
        {
            SlotBody (SlotRow& ownerRow, torq::String titleText, torq::String fmtText, bool isBypassed)
                : row (ownerRow), title (std::move (titleText)), format (std::move (fmtText)), bypassed (isBypassed)
            {
                setTooltip ("Click to open editor, drag up/down to reorder, right-click for menu");
                setMouseCursor (torq::MouseCursor::PointingHandCursor);
            }

            void paint (torq::Graphics& g) override
            {
                const auto b = getLocalBounds().toFloat().reduced (0.5f);
                const bool draggingMe = row.panel.dragFromRow == row.rowIndex;
                g.setColour (draggingMe ? Theme::accentDeep.withAlpha (0.55f)
                                        : hovered ? Theme::surface.brighter (0.14f)
                                                  : Theme::surface.brighter (0.04f));
                g.fillRoundedRectangle (b, 4.0f);
                g.setColour (draggingMe ? Theme::brandOrange()
                                        : hovered ? Theme::accent.withAlpha (0.7f)
                                                  : Theme::line.withAlpha (0.85f));
                g.drawRoundedRectangle (b, 4.0f, 1.0f);

                auto tr = getLocalBounds().reduced (8, 0);
                const float alpha = bypassed ? 0.48f : 1.0f;
                if (format.isNotEmpty())
                {
                    g.setFont (torq::FontOptions (11.0f));
                    g.setColour (Theme::dimText.withAlpha (alpha));
                    g.drawText (format, tr.removeFromRight (64), torq::Justification::centredRight, true);
                    tr.removeFromRight (4);
                }
                g.setFont (torq::FontOptions (12.5f, bypassed ? torq::Font::plain : torq::Font::bold));
                g.setColour (Theme::text.withAlpha (alpha));
                g.drawText (title, tr, torq::Justification::centredLeft, true);
            }

            void mouseEnter (const torq::MouseEvent&) override { hovered = true; repaint(); }
            void mouseExit (const torq::MouseEvent&) override { hovered = false; repaint(); }

            void mouseDown (const torq::MouseEvent& e) override
            {
                dragging = false;
                if (e.mods.isPopupMenu())
                {
                    row.showContextMenu (*this);
                    return;
                }
                downPos = e.getEventRelativeTo (&row.panel).getPosition();
            }

            void mouseDrag (const torq::MouseEvent& e) override
            {
                if (e.mods.isPopupMenu())
                    return;
                const auto p = e.getEventRelativeTo (&row.panel).getPosition();
                if (! dragging && std::abs (p.y - downPos.y) >= 6)
                {
                    dragging = true;
                    setMouseCursor (torq::MouseCursor::DraggingHandCursor);
                }
                if (dragging)
                    row.panel.updateDrag (row.rowIndex, p.y);
            }

            void mouseUp (const torq::MouseEvent& e) override
            {
                setMouseCursor (torq::MouseCursor::PointingHandCursor);
                if (e.mods.isPopupMenu())
                    return;
                if (dragging)
                {
                    dragging = false;
                    row.panel.finishDrag (row.fxId);
                    return;
                }
                if (getLocalBounds().contains (e.getPosition()))
                    row.openEditor();
            }

            SlotRow& row;
            torq::String title, format;
            bool bypassed = false;
            bool hovered = false;
            bool dragging = false;
            torq::Point<int> downPos;
        };

        SlotRow (TrackFxPanel& owner, torq::uint32 fxOwnerId, int slotIndex, int rIndex, int displayNum, int firstEffectSlot, int totalSlots)
            : panel (owner), fxId (fxOwnerId), slot (slotIndex), rowIndex (rIndex), firstSlot (firstEffectSlot), numSlots (totalSlots)
        {
            auto& effects = panel.view.engine.getTrackEffects();
            auto* plugin = effects.getPlugin (fxId, slot);
            const auto desc = plugin != nullptr ? plugin->getPluginDescription() : torq::PluginDescription();
            const bool bypassed = effects.isBypassed (fxId, slot);
            currentPluginName = desc.name;

            body = std::make_unique<SlotBody> (*this, torq::String (displayNum) + ". " + desc.name, desc.pluginFormatName, bypassed);
            addAndMakeVisible (body.get());

            bypass.setToggleState (! bypassed, torq::dontSendNotification);
            bypass.setTooltip (bypassed ? "Bypassed: click to enable" : "Active: click to bypass");

            const torq::Component::SafePointer<TrackFxPanel> safe (&panel);
            const auto fid = fxId;
            const auto idx = slot;
            bypass.onClick = [safe, fid, idx, b = &bypass]
            {
                if (safe != nullptr)
                    safe->view.engine.setTrackPluginBypassed (fid, idx, ! b->getToggleState());
            };

            swapBtn.setTooltip ("Swap plug-in in slot " + torq::String (displayNum));
            swapBtn.onClick = [safe, fid, idx, btn = &swapBtn, cur = currentPluginName]
            {
                if (safe != nullptr)
                    safe->showSwapMenu (fid, idx, cur, *btn);
            };

            remove.setTooltip ("Remove effect");
            remove.onClick = [safe, fid, idx]
            {
                if (safe != nullptr)
                    safe->view.engine.removeTrackPlugin (fid, idx);
            };

            const auto st = panel.view.engine.session.getState();
            const auto* fxTrack = st->findTrack (fid);
            hasSc = fxTrack != nullptr && effects.hasSidechain (fid, idx);
            if (hasSc)
            {
                const auto slotId = effects.getSlotId (fid, idx);
                const auto keyId = fxTrack->sidechainKey (slotId);
                sc.setToggleState (keyId != 0, torq::dontSendNotification);
                Theme::follow (sc, torq::TextButton::buttonOnColourId, Theme::accentDeep);
                const auto* kt = keyId != 0 ? st->findTrack (keyId) : nullptr;
                sc.setTooltip (kt != nullptr ? "Sidechain key: " + kt->name : torq::String ("Choose sidechain key track"));
                sc.onClick = [safe, fid, slotId, btn = &sc]
                {
                    if (safe != nullptr)
                        safe->showSidechainMenu (fid, slotId, *btn);
                };
                addAndMakeVisible (sc);
            }

            for (auto* c : std::initializer_list<torq::Component*> { &bypass, &swapBtn, &remove })
                addAndMakeVisible (c);

            setMouseCursor (torq::MouseCursor::DraggingHandCursor);
        }

        void openEditor()
        {
            if (auto* p = panel.view.engine.getTrackEffects().getPlugin (fxId, slot); p != nullptr && panel.view.onEditPlugin != nullptr)
                panel.view.onEditPlugin (*p);
        }

        void showContextMenu (torq::Component& anchor)
        {
            const torq::Component::SafePointer<TrackFxPanel> safe (&panel);
            const auto fid = fxId;
            const auto idx = slot;
            const bool bypassed = panel.view.engine.getTrackEffects().isBypassed (fid, idx);
            torq::PopupMenu menu;
            menu.addItem ("Open Editor", true, false, [safe, fid, idx]
            {
                if (safe != nullptr)
                    if (auto* p = safe->view.engine.getTrackEffects().getPlugin (fid, idx); p != nullptr && safe->view.onEditPlugin != nullptr)
                        safe->view.onEditPlugin (*p);
            });
            torq::Array<torq::PluginDescription> types;
            for (auto& t : panel.view.engine.knownPlugins.getTypes())
                if (! t.isInstrument)
                    types.add (t);
            if (! types.isEmpty())
            {
                torq::PopupMenu swapSub;
                PluginMenu::add (swapSub, types, 100);
                menu.addSubMenu ("Swap Plug-in", swapSub);
            }
            menu.addSeparator();
            menu.addItem (bypassed ? "Enable Effect" : "Bypass Effect", true, false, [safe, fid, idx, bypassed]
            {
                if (safe != nullptr)
                    safe->view.engine.setTrackPluginBypassed (fid, idx, ! bypassed);
            });
            menu.addItem ("Move Up", idx > firstSlot, false, [safe, fid, idx]
            {
                if (safe != nullptr)
                    safe->view.engine.moveTrackPlugin (fid, idx, idx - 1);
            });
            menu.addItem ("Move Down", idx + 1 < numSlots, false, [safe, fid, idx]
            {
                if (safe != nullptr)
                    safe->view.engine.moveTrackPlugin (fid, idx, idx + 1);
            });
            menu.addSeparator();
            menu.addItem ("Remove Effect", true, false, [safe, fid, idx]
            {
                if (safe != nullptr)
                    safe->view.engine.removeTrackPlugin (fid, idx);
            });
            menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor), [safe, fid, idx, types] (int choice)
            {
                const int ti = PluginMenu::chosen (types, choice - 99);
                if (safe != nullptr && ti >= 0)
                    safe->view.replaceTrackEffect (fid, idx, types[ti]);
            });
        }

        void paint (torq::Graphics& g) override
        {
            const bool draggingMe = panel.dragFromRow == rowIndex;
            g.setColour (draggingMe ? Theme::raised.brighter (0.12f) : Theme::raised);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f);

            // Tactile 2x3 drag grip on the left
            const float gx = 8.0f;
            const float cy = (float) getHeight() * 0.5f;
            g.setColour (draggingMe ? Theme::brandOrange() : (gripHovered ? Theme::text : Theme::dimText.withAlpha (0.75f)));
            for (int r = -1; r <= 1; ++r)
            {
                g.fillEllipse (gx, cy + (float) r * 5.0f - 1.25f, 2.5f, 2.5f);
                g.fillEllipse (gx + 5.0f, cy + (float) r * 5.0f - 1.25f, 2.5f, 2.5f);
            }
        }

        void mouseEnter (const torq::MouseEvent&) override { gripHovered = true; repaint(); }
        void mouseExit (const torq::MouseEvent&) override { gripHovered = false; repaint(); }

        void mouseDown (const torq::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                showContextMenu (*this);
                return;
            }
            gripDragging = false;
            gripDownY = e.getEventRelativeTo (&panel).y;
        }

        void mouseDrag (const torq::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            const int py = e.getEventRelativeTo (&panel).y;
            if (! gripDragging && std::abs (py - gripDownY) >= 4)
                gripDragging = true;
            if (gripDragging)
                panel.updateDrag (rowIndex, py);
        }

        void mouseUp (const torq::MouseEvent& e) override
        {
            if (gripDragging)
            {
                gripDragging = false;
                panel.finishDrag (fxId);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (5, 4);
            r.removeFromLeft (16); // drag grip area
            bypass.setBounds (r.removeFromLeft (24));
            r.removeFromLeft (4);
            remove.setBounds (r.removeFromRight (24));
            r.removeFromRight (4);
            if (hasSc)
            {
                sc.setBounds (r.removeFromRight (32));
                r.removeFromRight (4);
            }
            swapBtn.setBounds (r.removeFromRight (26));
            r.removeFromRight (2);
            body->setBounds (r);
        }

        TrackFxPanel& panel;
        torq::uint32 fxId = 0;
        int slot = 0;
        int rowIndex = 0;
        int firstSlot = 0;
        int numSlots = 0;
        bool hasSc = false;
        bool gripHovered = false;
        bool gripDragging = false;
        int gripDownY = 0;
        torq::String currentPluginName;
        torq::ToggleButton bypass;
        std::unique_ptr<SlotBody> body;
        torq::TextButton swapBtn { torq::String::fromUTF8 ("\xe2\x96\xbc") },
                         sc { "SC" },
                         remove { "x" };
    };

    struct ChannelRow final : public torq::Component
    {
        ChannelRow (TrackFxPanel& owner, const SessionTrack& ch, int trackIndex)
            : panel (owner), channelId (ch.id), dotColour (TrackColours::of (ch, trackIndex))
        {
            auto& effects = panel.view.engine.getTrackEffects();
            const auto* inst = effects.getInstrument (channelId);
            torq::StringArray fxNames;
            for (int i = 0; i < effects.getNumSlots (channelId); ++i)
                if (auto* p = effects.getPlugin (channelId, i); p != nullptr && p != inst)
                    fxNames.add (p->getName());

            name.setFont (torq::FontOptions (12.5f, torq::Font::bold));
            name.setText (ch.name, torq::dontSendNotification);
            summary.setFont (torq::FontOptions (11.5f));
            summary.setText (fxNames.isEmpty() ? "No effects" : fxNames.joinIntoString (", "), torq::dontSendNotification);
            Theme::follow (summary, torq::Label::textColourId, Theme::dimText);

            openBtn.setButtonText (fxNames.isEmpty() ? "FX >" : "FX " + torq::String (fxNames.size()) + " >");
            openBtn.setToggleState (! fxNames.isEmpty(), torq::dontSendNotification);
            Theme::follow (openBtn, torq::TextButton::buttonOnColourId, Theme::accentDeep);
            const torq::Component::SafePointer<TrackFxPanel> safe (&panel);
            const auto cid = channelId;
            openBtn.onClick = [safe, cid]
            {
                if (safe != nullptr)
                {
                    safe->returnPatternTrackId = safe->trackId;
                    safe->trackId = cid;
                    safe->refresh();
                }
            };

            for (auto* c : std::initializer_list<torq::Component*> { &name, &summary, &openBtn })
                addAndMakeVisible (c);
        }

        void paint (torq::Graphics& g) override
        {
            g.setColour (Theme::raised);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f);
            g.setColour (dotColour);
            g.fillEllipse (8.0f, (float) getHeight() * 0.5f - 4.0f, 8.0f, 8.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6, 4);
            r.removeFromLeft (16);
            openBtn.setBounds (r.removeFromRight (60));
            r.removeFromRight (6);
            name.setBounds (r.removeFromLeft (120));
            r.removeFromLeft (6);
            summary.setBounds (r);
        }

        TrackFxPanel& panel;
        torq::uint32 channelId = 0;
        torq::Colour dotColour;
        torq::Label name, summary;
        torq::TextButton openBtn { "FX >" };
    };

    void showSwapMenu (torq::uint32 fxOwnerId, int slotIdx, const torq::String& currentName, torq::Component& anchor)
    {
        torq::Array<torq::PluginDescription> types;
        for (auto& type : view.engine.knownPlugins.getTypes())
            if (! type.isInstrument)
                types.add (type);

        torq::PopupMenu menu;
        if (currentName.isNotEmpty())
            menu.addSectionHeader ("Swap " + currentName + " with...");

        if (types.isEmpty())
            menu.addItem ("No effects found (scan in Plug-ins...)", false, false, nullptr);
        else
            PluginMenu::add (menu, types, 1);

        menu.addSeparator();
        const int removeId = 900001;
        menu.addItem (removeId, "Remove Effect");

        const torq::Component::SafePointer<TrackFxPanel> safe (this);
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor), [safe, fxOwnerId, slotIdx, types, removeId] (int choice)
        {
            if (safe == nullptr || choice <= 0)
                return;
            if (choice == removeId)
            {
                safe->view.engine.removeTrackPlugin (fxOwnerId, slotIdx);
                return;
            }
            const int ti = PluginMenu::chosen (types, choice);
            if (ti >= 0)
                safe->view.replaceTrackEffect (fxOwnerId, slotIdx, types[ti]);
        });
    }

    void showAddMenu()
    {
        torq::Array<torq::PluginDescription> types;
        for (auto& type : view.engine.knownPlugins.getTypes())
            if (! type.isInstrument)
                types.add (type);

        torq::PopupMenu menu;
        if (types.isEmpty())
            menu.addItem ("No effects found (scan in Plug-ins...)", false, false, nullptr);
        else
            PluginMenu::add (menu, types, 1);

        const torq::Component::SafePointer<TrackFxPanel> safe (this);
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (addButton), [safe, types] (int choice)
        {
            if (safe == nullptr || choice <= 0 || choice > types.size())
                return;
            const auto st = safe->view.engine.session.getState();
            const auto* tr = st->findTrack (safe->trackId);
            const auto fxId = (tr != nullptr && tr->isPattern) ? safe->view.ensurePatternBusId (safe->trackId) : safe->trackId;
            if (fxId != 0)
                safe->view.addTrackEffect (fxId, types[choice - 1]);
        });
    }

    void showSidechainMenu (torq::uint32 fxOwnerId, torq::uint32 slotId, torq::Component& anchor)
    {
        const auto st = view.engine.session.getState();
        const auto* fxTrack = st->findTrack (fxOwnerId);
        if (fxTrack == nullptr)
            return;

        const auto chosen = fxTrack->sidechainKey (slotId);
        torq::PopupMenu menu;
        const torq::Component::SafePointer<TrackFxPanel> safe (this);
        menu.addItem ("None", true, chosen == 0, [safe, fxOwnerId, slotId]
        {
            if (safe == nullptr) return;
            auto next = *safe->view.engine.session.getState();
            if (SessionEdits::setSidechain (next, fxOwnerId, slotId, 0u))
                safe->view.engine.session.apply (std::move (next), "Sidechain");
        });

        for (const auto& t : st->tracks)
        {
            if (! t.isBus && ! t.isControl() && ! t.isPattern && t.id != fxOwnerId)
            {
                const auto kid = t.id;
                menu.addItem (t.name, ! st->listensTo (t, fxOwnerId), chosen == kid, [safe, fxOwnerId, slotId, kid]
                {
                    if (safe == nullptr) return;
                    auto next = *safe->view.engine.session.getState();
                    if (SessionEdits::setSidechain (next, fxOwnerId, slotId, kid))
                        safe->view.engine.session.apply (std::move (next), "Sidechain");
                });
            }
        }
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (anchor));
    }

    void applySize (int w, int h)
    {
        if (getWidth() != w || getHeight() != h)
        {
            setSize (w, h);
            if (auto* box = dynamic_cast<torq::CallOutBox*> (getParentComponent()))
                box->setSize (w + 16, h + 16);
        }
        resized();
    }

    void changeListenerCallback (torq::ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        const auto st = view.engine.session.getState();
        const auto* tr = st->findTrack (trackId);
        const bool isPatternTrack = tr != nullptr && tr->isPattern;
        const auto fxId = isPatternTrack ? tr->patternBusId : trackId;
        auto& effects = view.engine.getTrackEffects();

        backButton.setVisible (returnPatternTrackId != 0);
        if (returnPatternTrackId != 0)
            backButton.setButtonText ("< Back");

        titleLabel.setText (tr != nullptr ? (tr->name + "  -  Effects") : torq::String ("Track Effects"), torq::dontSendNotification);

        dragFromRow = -1;
        dropGap = -1;
        slotRows.clear();
        const auto* inst = (! isPatternTrack && fxId != 0) ? effects.getInstrument (fxId) : nullptr;
        const int totalSlots = fxId != 0 ? effects.getNumSlots (fxId) : 0;
        const int firstEffectSlot = (inst != nullptr && totalSlots > 0 && effects.getPlugin (fxId, 0) == inst) ? 1 : 0;
        int displayNum = 0;

        for (int i = 0; i < totalSlots; ++i)
        {
            auto* p = effects.getPlugin (fxId, i);
            if (p == nullptr || p == inst)
                continue;
            const int rIdx = slotRows.size();
            auto* row = slotRows.add (new SlotRow (*this, fxId, i, rIdx, ++displayNum, firstEffectSlot, totalSlots));
            addAndMakeVisible (row);
        }

        emptyLabel.setVisible (slotRows.isEmpty());

        channelRows.clear();
        if (isPatternTrack && tr != nullptr)
        {
            const auto chIds = st->patternTrackChannels (*tr);
            for (auto cid : chIds)
            {
                for (size_t ti = 0; ti < st->tracks.size(); ++ti)
                {
                    if (st->tracks[ti].id == cid)
                    {
                        auto* row = channelRows.add (new ChannelRow (*this, st->tracks[ti], (int) ti));
                        addAndMakeVisible (row);
                        break;
                    }
                }
            }

            const auto* patBus = fxId != 0 ? st->findTrack (fxId) : nullptr;
            busVisButton.setVisible (patBus != nullptr);
            if (patBus != nullptr)
                busVisButton.setButtonText (patBus->hidden ? "Show Bus Lane" : "Hide Bus Lane");
        }
        else
        {
            busVisButton.setVisible (false);
        }

        channelsHeading.setVisible (isPatternTrack && (! channelRows.isEmpty() || busVisButton.isVisible()));

        int h = 16 + 28 + 10;
        h += slotRows.isEmpty() ? 28 : (slotRows.size() * (slotRowH + 4));
        if (channelsHeading.isVisible())
            h += 10 + 20 + 4 + channelRows.size() * (channelRowH + 3);
        h += 8;

        applySize (panelWidth, h);
    }

    static constexpr int panelWidth = 516;
    static constexpr int slotRowH = 38;
    static constexpr int channelRowH = 32;

    MultitrackView& view;
    torq::uint32 trackId = 0;
    torq::uint32 returnPatternTrackId = 0;
    int dragFromRow = -1;
    int dropGap = -1;
    torq::TextButton backButton { "< Back" }, addButton { "+ Add Effect" }, closeButton { "x" }, busVisButton { "Show Bus Lane" };
    torq::Label titleLabel, emptyLabel, channelsHeading;
    torq::OwnedArray<SlotRow> slotRows;
    torq::OwnedArray<ChannelRow> channelRows;
};

//==============================================================================
MultitrackView::MultitrackView (AudioEngine& e) : engine (e)
{
    state = engine.session.getState();
    engine.setTrackEffectsListener ([this] (const TrackEffects::ParameterTouch& touch)
    {
        auto& player = engine.getPlayer();
        const auto playing = player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session;
        effectParameterTouched (touch, playing ? std::optional<torq::int64> (player.getHeardFrame()) : std::nullopt);
    });
    addAndMakeVisible (headerArea);
    headerArea.setInterceptsMouseClicks (false, true);   // its empty space is the view's: a right-click there opens the lane menu
    addAndMakeVisible (hScroll);
    addAndMakeVisible (vScroll);
    hScroll.addListener (this);
    vScroll.addListener (this);
    hScroll.setAutoHide (false);
    engine.session.addChangeListener (this);
    rebuildHeaders();
    startTimerHz (30);
}

MultitrackView::~MultitrackView()
{
    engine.setTrackEffectsListener (nullptr);
    finishAutomationPasses();
    engine.session.removeChangeListener (this);
}

//==============================================================================
torq::uint32 MultitrackView::ensurePatternBusId (torq::uint32 patternTrackId)
{
    const auto cur = engine.session.getState();
    if (const auto* tr = cur->findTrack (patternTrackId))
    {
        if (! tr->isPattern)
            return patternTrackId;
        if (tr->patternBusId != 0 && cur->findTrack (tr->patternBusId) != nullptr)
            return tr->patternBusId;
    }

    auto next = *cur;
    const auto busId = SessionEdits::ensurePatternTrackBus (next, patternTrackId);
    if (busId != 0)
        engine.session.apply (std::move (next), "Pattern Track Bus");
    return busId;
}

std::unique_ptr<torq::Component> MultitrackView::createSendsPanel (torq::uint32 trackId)
{
    return std::make_unique<SendsPanel> (engine, trackId);
}

std::unique_ptr<torq::Component> MultitrackView::createEffectsPanel (torq::uint32 trackId)
{
    return std::make_unique<TrackFxPanel> (*this, trackId);
}

void MultitrackView::showSends (torq::uint32 trackId, torq::Component& target)
{
    if (activeEffectsBox != nullptr)
    {
        activeEffectsBox->dismiss();
        activeEffectsBox = nullptr;
    }
    if (activeSendsBox != nullptr)
    {
        activeSendsBox->dismiss();
        activeSendsBox = nullptr;
    }
    const auto targetId = ensurePatternBusId (trackId);
    if (targetId != 0)
        activeSendsBox = &torq::CallOutBox::launchAsynchronously (createSendsPanel (targetId), target.getScreenBounds(), nullptr);
}

namespace
{
    bool isSurroundParameter (AutomationParameter p)
    {
        return std::find (surroundParameters.begin(), surroundParameters.end(), p) != surroundParameters.end();
    }

    /** A surround/spatial envelope's name in the menu and on its lane, saying which way is up. */
    torq::String surroundEnvelopeName (AutomationParameter p)
    {
        switch (p)
        {
            case AutomationParameter::surroundX:     return "Left-Right (left at the top)";
            case AutomationParameter::surroundY:     return "Front-Back (front at the top)";
            case AutomationParameter::surroundWidth: return "Width";
            case AutomationParameter::lfe:           return "LFE (off at the bottom)";
            case AutomationParameter::surroundZ:     return "Elevation Z (ceiling at the top)";
            case AutomationParameter::surroundSize:  return "Object Size";
            default:                                 return "Surround";
        }
    }
}

torq::PopupMenu MultitrackView::parameterMenu (torq::AudioPluginInstance& plugin, torq::uint32 slotId, const SessionTrack& track,
                                              const std::optional<AutomationTarget>& showing, int firstId, std::vector<AutomationTarget>& targets,
                                              std::function<void (const AutomationTarget&)> onChoose)
{
    std::vector<std::pair<int, torq::String>> byIndex;

    for (auto& [id, parameter] : TrackEffects::parametersById (plugin))
        byIndex.emplace_back (parameter->getParameterIndex(), id);

    std::sort (byIndex.begin(), byIndex.end());
    torq::PopupMenu parameters;

    // An instrument with many parameters (Torqwave Synth's) names its groups: a sub-menu each, in its order,
    // marked when anything in it is automated.
    const auto* builtIn = dynamic_cast<const BuiltInEffects::BuiltInEffect*> (&plugin);
    const auto groups = builtIn != nullptr ? builtIn->parameterGroups() : torq::StringArray();
    std::vector<torq::PopupMenu> grouped ((size_t) groups.size());
    std::vector<bool> groupAutomated ((size_t) groups.size(), false);

    for (auto& [index, id] : byIndex)
    {
        const auto target = AutomationTarget::effect (slotId, id);
        const auto* parameter = plugin.getParameters()[index];
        const auto automated = ! track.envelope (target).isEmpty();
        const auto group = groups.indexOf (builtIn != nullptr ? builtIn->parameterGroupOf (id) : torq::String());
        auto& into = group >= 0 ? grouped[(size_t) group] : parameters;
        const auto label = parameter->getName (60) + (automated ? " (automated)" : "");

        if (onChoose != nullptr)
        {
            torq::PopupMenu::Item item (label);
            item = item.setID (firstId + (int) targets.size());
            item = item.setTicked (showing == target);
            item = item.setAction ([onChoose, target] { onChoose (target); });
            into.addItem (std::move (item));
        }
        else
        {
            into.addItem (firstId + (int) targets.size(), label, true, showing == target);
        }

        targets.push_back (target);

        if (group >= 0 && automated)
            groupAutomated[(size_t) group] = true;
    }

    for (int g = 0; g < groups.size(); ++g)
        if (grouped[(size_t) g].getNumItems() > 0)
        {
            if (g > 0 && groups[g - 1].startsWith ("Oscillator ") && ! groups[g].startsWith ("Oscillator "))
                parameters.addSeparator();

            parameters.addSubMenu (groups[g] + (groupAutomated[(size_t) g] ? " (automated)" : ""), grouped[(size_t) g]);
        }

    return parameters;
}

torq::PopupMenu MultitrackView::automationMenuFor (torq::uint32 trackId)
{
    torq::PopupMenu menu;
    const auto* track = shown().findTrack (trackId);

    if (track == nullptr)
        return menu;

    const torq::Component::SafePointer<MultitrackView> safe (this);
    const auto showing = getShownEnvelope (trackId);
    const auto showingEffect = showing.has_value() && showing->parameter == AutomationParameter::effect;
    const auto showingSurround = showing.has_value() && isSurroundParameter (showing->parameter);

    menu.addSectionHeader ("Mode");

    for (auto m : { AutomationMode::off, AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
        menu.addItem (automationModeName (m), true, track->automationMode == m,
                      [safe, trackId, m] { if (safe != nullptr) safe->setAutomationMode (trackId, m); });

    menu.addSeparator();
    menu.addItem ("Show Volume Envelope", true, showing == AutomationParameter::volume,
                  [safe, trackId] { if (safe != nullptr) safe->showEnvelope (trackId, AutomationParameter::volume); });

    if (! track->isVca)
        menu.addItem ("Show Pan Envelope", true, showing == AutomationParameter::pan,
                      [safe, trackId] { if (safe != nullptr) safe->showEnvelope (trackId, AutomationParameter::pan); });

    // Where it plays in a surround or 3D spatial master (or kept from one): a 5.1 or 7.1 track has no surround pan.
    if ((shown().surround || shown().spatial || track->hasSurroundAutomation()) && ! track->isControl() && ! track->isWide())
    {
        torq::PopupMenu surround;

        for (size_t i = 0; i < surroundParameters.size(); ++i)
        {
            const auto param = surroundParameters[i];
            surround.addItem (surroundEnvelopeName (param) + (track->surroundEnvelopes[i].isEmpty() ? "" : " (automated)"),
                              true, showing == param,
                              [safe, trackId, param] { if (safe != nullptr) safe->showEnvelope (trackId, param); });
        }

        menu.addSubMenu ("Show Surround / 3D Envelope", surround);
    }

    // The instrument's parameters, then each effect's, in the plug-in's order; automated ones say
    // so. The instrument is named alone and the effects numbered from 1, as the FX menu has them.
    std::vector<AutomationTarget> effectTargets;
    const auto& effects = engine.getTrackEffects();
    const auto firstEffectSlot = effects.getInstrument (trackId) != nullptr ? 1 : 0;

    for (int slot = 0; slot < effects.getNumSlots (trackId); ++slot)
    {
        auto* plugin = effects.getPlugin (trackId, slot);
        const auto parameters = parameterMenu (*plugin, effects.getSlotId (trackId, slot), *track, showing, 1000, effectTargets,
                                               [safe, trackId] (const AutomationTarget& target)
                                               {
                                                   if (safe != nullptr)
                                                       safe->showEnvelope (trackId, target);
                                               });
        const auto name = slot < firstEffectSlot ? plugin->getName() : torq::String (slot - firstEffectSlot + 1) + ". " + plugin->getName();
        menu.addSubMenu ("Show " + name + " Envelope", parameters, parameters.getNumItems() > 0);
    }

    menu.addItem ("Hide Envelope", showing.has_value(), false,
                  [safe, trackId] { if (safe != nullptr) safe->showEnvelope (trackId, std::nullopt); });
    menu.addSeparator();
    menu.addItem ("Clear Volume Envelope", ! track->volumeEnvelope.isEmpty(), false,
                  [safe, trackId]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      if (SessionEdits::setEnvelope (next, trackId, AutomationParameter::volume, {}))
                          safe->engine.session.apply (std::move (next), "Clear Volume Envelope");
                  });
    menu.addItem ("Clear Pan Envelope", ! track->panEnvelope.isEmpty(), false,
                  [safe, trackId]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      if (SessionEdits::setEnvelope (next, trackId, AutomationParameter::pan, {}))
                          safe->engine.session.apply (std::move (next), "Clear Pan Envelope");
                  });
    menu.addItem ("Clear Shown Effect Envelope", showingEffect && ! track->envelope (*showing).isEmpty(), false,
                  [safe, trackId, showing]
                  {
                      if (safe == nullptr || ! showing.has_value()) return;
                      auto next = *safe->engine.session.getState();
                      if (SessionEdits::setEnvelope (next, trackId, *showing, {}))
                          safe->engine.session.apply (std::move (next), "Clear Effect Envelope");
                  });

    if (track->hasSurroundAutomation() || showingSurround)
        menu.addItem ("Clear Shown Surround Envelope", showingSurround && ! track->envelope (*showing).isEmpty(), false,
                      [safe, trackId, showing]
                      {
                          if (safe == nullptr || ! showing.has_value()) return;
                          auto next = *safe->engine.session.getState();
                          if (SessionEdits::setEnvelope (next, trackId, *showing, {}))
                              safe->engine.session.apply (std::move (next), "Clear Surround Envelope");
                      });

    return menu;
}

torq::PopupMenu MultitrackView::spatialMenuFor (torq::uint32 trackId)
{
    torq::PopupMenu menu;
    const auto* track = shown().findTrack (trackId);

    if (track == nullptr || track->isMaster || track->isControl())
        return menu;

    const torq::Component::SafePointer<MultitrackView> safe (this);
    const bool sessionSpatial = shown().spatial;

    menu.addItem ("3D Spatial Master (7.1.2 + Objects)", true, sessionSpatial,
                  [safe, enable = ! sessionSpatial]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      if (SessionEdits::setSpatial (next, enable))
                          safe->engine.session.apply (std::move (next), enable ? "3D Spatial Master" : "Stereo Master");
                      if (enable && safe->onOpenSpatialMonitor != nullptr)
                          safe->onOpenSpatialMonitor();
                  });

    menu.addSeparator();
    menu.addItem ("Route to 7.1.2 Bed", true, track->spatialRole == SpatialRole::bed,
                  [safe, trackId]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      bool changed = SessionEdits::setTrackSpatialRole (next, trackId, SpatialRole::bed);
                      if (! next.spatial)
                          changed = SessionEdits::setSpatial (next, true) || changed;
                      if (changed)
                          safe->engine.session.apply (std::move (next), "Track to 7.1.2 Bed");
                  });
    menu.addItem ("Route as 3D Object", true, track->spatialRole == SpatialRole::object,
                  [safe, trackId]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      bool changed = SessionEdits::setTrackSpatialRole (next, trackId, SpatialRole::object);
                      if (! next.spatial)
                          changed = SessionEdits::setSpatial (next, true) || changed;
                      if (changed)
                          safe->engine.session.apply (std::move (next), "Track to 3D Object");
                      if (safe->onOpenSpatialMonitor != nullptr)
                          safe->onOpenSpatialMonitor();
                  });
    menu.addItem ("Stereo Object Pair", track->spatialRole == SpatialRole::object, track->spatialObjectStereo,
                  [safe, trackId, on = ! track->spatialObjectStereo]
                  {
                      if (safe == nullptr) return;
                      auto next = *safe->engine.session.getState();
                      if (SessionEdits::setTrackSpatialObjectStereo (next, trackId, on))
                          safe->engine.session.apply (std::move (next), "Object Stereo Pair");
                  });

    torq::PopupMenu binaural;
    const std::pair<const char*, BinauralMode> modes[] {
        { "Off (Direct)", BinauralMode::off },
        { "Near Room",    BinauralMode::nearField },
        { "Mid Room",     BinauralMode::mid },
        { "Far Room",     BinauralMode::farField }
    };

    for (const auto& [label, mode] : modes)
        binaural.addItem (label, true, track->binauralMode == mode,
                          [safe, trackId, mode]
                          {
                              if (safe == nullptr) return;
                              auto next = *safe->engine.session.getState();
                              if (SessionEdits::setTrackBinauralMode (next, trackId, mode))
                                  safe->engine.session.apply (std::move (next), "Binaural Distance");
                          });

    menu.addSubMenu ("Binaural Room", binaural);
    menu.addSeparator();
    menu.addItem ("Open 3D Spatial Monitor", onOpenSpatialMonitor != nullptr, false,
                  [safe, trackId]
                  {
                      if (safe == nullptr) return;
                      safe->chooseTrack (trackId);
                      if (safe->onOpenSpatialMonitor != nullptr)
                          safe->onOpenSpatialMonitor();
                  });
    return menu;
}

void MultitrackView::showAutomationMenu (torq::uint32 trackId, torq::Component& target)
{
    auto menu = automationMenuFor (trackId);

    if (menu.getNumItems() > 0)
        menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (target));
}

void MultitrackView::showClipMenu (torq::uint32 clipId, torq::PopupMenu first)
{
    const auto where = shown().findClip (clipId);

    if (! where.has_value())
        return;

    const auto& clip = shown().tracks[(size_t) where->first].clips[(size_t) where->second];
    const torq::Component::SafePointer<MultitrackView> safe (this);
    torq::PopupMenu menu (std::move (first));

    if (menu.getNumItems() > 0)
        menu.addSeparator();

    // Sound design: the clip's audio in the editor, its own effects, and layers made one sound.
    const auto source = clip.source;
    menu.addItem ("Edit in Place", ! clip.locked, false, [safe, clipId] { if (safe != nullptr && safe->onEditClip != nullptr) safe->onEditClip (clipId); });
    menu.addItem ("Open Source File", source.existsAsFile(), false, [safe, source] { if (safe != nullptr && safe->onOpenInEditor != nullptr) safe->onOpenInEditor (source); });
    menu.addItem ("Clip Effects...", ! clip.locked, clip.effects.isOn(), [safe, clipId] { if (safe != nullptr && safe->onClipEffects != nullptr) safe->onClipEffects (clipId); });
    menu.addItem ("Convert to MIDI (Melody)", true, false, [safe, clipId] { if (safe != nullptr && safe->onConvertToMidi != nullptr) safe->onConvertToMidi (clipId, false); });
    menu.addItem ("Convert to MIDI (Drums)", true, false, [safe, clipId] { if (safe != nullptr && safe->onConvertToMidi != nullptr) safe->onConvertToMidi (clipId, true); });
    menu.addItem ("Combine to New Sound", true, false, [safe] { if (safe != nullptr && safe->onCombineClips != nullptr) safe->onCombineClips (safe->getSelectedClips()); });
    menu.addItem ("Add to Library...", true, false, [safe, clipId] { if (safe != nullptr && safe->onAddToLibrary != nullptr) safe->onAddToLibrary (clipId); });
    menu.addSeparator();

    if (clip.takes.size() > 1)
    {
        for (int i = 0; i < (int) clip.takes.size(); ++i)
            menu.addItem ("Take " + torq::String (i + 1), ! clip.locked, clip.comp.empty() && i == clip.activeTake,
                          [safe, clipId, i] { if (safe != nullptr) safe->playTakeThroughout (clipId, i); });

        const auto trackId = shown().tracks[(size_t) where->first].id;
        menu.addItem ("Show Takes", true, areTakeLanesShown (trackId),
                      [safe, trackId] { if (safe != nullptr) safe->setTakeLanesShown (trackId, ! safe->areTakeLanesShown (trackId)); });
        menu.addItem ("Flatten Comp", ! clip.locked && ! clip.comp.empty(), false,
                      [safe, clipId] { if (safe != nullptr && safe->onFlattenComp != nullptr) safe->onFlattenComp (clipId); });
        menu.addSeparator();
    }

    if (clip.takes.empty())
    {
        menu.addSubMenu ("Tempo", tempoMenu (clip));
        menu.addSeparator();
    }

    torq::PopupMenu colours;
    colours.addItem ("Track's", true, clip.colour < 0, [safe] { if (safe != nullptr) safe->setSelectedClipsColour (-1); });

    for (int c = 0; c < (int) TrackColours::palette.size(); ++c)
    {
        torq::PopupMenu::Item item (TrackColours::palette[(size_t) c].name);
        item.setTicked (clip.colour == c);
        item.setColour (torq::Colour (TrackColours::palette[(size_t) c].argb));
        item.setAction ([safe, c] { if (safe != nullptr) safe->setSelectedClipsColour (c); });
        colours.addItem (std::move (item));
    }

    menu.addSubMenu ("Colour", colours);

    for (auto fadeOut : { false, true })
    {
        torq::PopupMenu shapes;
        const auto current = fadeOut ? clip.fadeOutShape : clip.fadeInShape;

        for (auto shape : FadeShapes::all)
            shapes.addItem (FadeShapes::displayName (shape), ! clip.locked, shape == current,
                            [safe, fadeOut, shape] { if (safe != nullptr) safe->setSelectedClipsFadeShape (fadeOut, shape); });

        menu.addSubMenu (fadeOut ? "Fade Out Shape" : "Fade In Shape", shapes);
    }

    menu.addItem ("Loop This Clip", true, false, [safe, pos = clip.position, end = clip.getEnd()]
    {
        if (safe != nullptr)
            safe->setLoopRange ({ pos, end }, true);
    });
    menu.addSeparator();

    menu.addItem ("Lock", true, areSelectedClipsLocked(), [safe] { if (safe != nullptr) safe->setSelectedClipsLocked (! safe->areSelectedClipsLocked()); });
    menu.addItem ("Mute", true, areSelectedClipsMuted(), [safe] { if (safe != nullptr) safe->setSelectedClipsMuted (! safe->areSelectedClipsMuted()); });
    menu.addSeparator();
    menu.addItem ("Bring to Front", true, false, [safe] { if (safe != nullptr) safe->restackSelectedClips (true); });
    menu.addItem ("Send to Back", true, false, [safe] { if (safe != nullptr) safe->restackSelectedClips (false); });
    menu.addSeparator();
    menu.addItem ("Group", canGroupSelectedClips(), false, [safe] { if (safe != nullptr) safe->groupSelectedClips(); });
    menu.addItem ("Ungroup", areSelectedClipsGrouped(), false, [safe] { if (safe != nullptr) safe->ungroupSelectedClips(); });
    menu.showMenuAsync (torq::PopupMenu::Options().withMousePosition());
}

torq::PopupMenu MultitrackView::tempoMenu (const SessionClip& clip)
{
    const torq::Component::SafePointer<MultitrackView> safe (this);
    const auto id = clip.id;
    const auto editable = ! clip.locked && clip.audio != nullptr;
    const auto& tf = clip.tempoFollow;
    const auto rate = shown().sampleRate;
    torq::PopupMenu menu;

    if (tf.follows())
    {
        menu.addItem ("Follows the Tempo at " + torq::String (tf.bpm, 1) + " BPM", false, true, nullptr);
        menu.addItem ("Set Clip Tempo...", editable, false, [safe, id] { if (safe != nullptr) safe->askClipTempo (id); });
        menu.addItem ("Play at Its Own Speed", editable, false, [safe, id]
        {
            if (safe != nullptr)
                safe->editSession ("Play at Its Own Speed", [id] (SessionState& n) { return SessionEdits::setClipTempo (n, id, 0.0); });
        });
        menu.addSeparator();

        // Markers where its attacks are, each on the beat it plays on now (nothing heard changes).
        menu.addItem ("Warp Markers at Transients", editable, false, [safe, id, rate]
        {
            if (safe == nullptr)
                return;

            safe->editSession ("Warp Markers at Transients", [id, rate] (SessionState& n)
            {
                const auto where = n.findClip (id);

                if (! where.has_value())
                    return false;

                const auto& c = n.tracks[(size_t) where->first].clips[(size_t) where->second];
                const auto span = TempoFollow::spanOf (n, c);
                auto warps = c.tempoFollow.warps;
                const auto apart = (torq::int64) (0.01 * rate);

                for (const auto f : TempoFollow::transients (*c.tempoFollow.original, (torq::int64) span.start, (torq::int64) span.end, rate))
                    if (f > apart && std::none_of (warps.begin(), warps.end(), [&] (auto& w) { return std::abs (w.frame - f) < apart; }))
                        warps.push_back ({ f, TempoFollow::beatOf (c.tempoFollow, (double) f, rate) });

                std::sort (warps.begin(), warps.end(), [] (auto& x, auto& y) { return x.frame < y.frame; });
                return SessionEdits::setWarpMarkers (n, id, warps);
            });
        });

        // Each marker onto the nearest line of the grid: the performance tightened to it.
        menu.addItem ("Quantize Warp Markers", editable && ! tf.warps.empty(), false, [safe, id]
        {
            if (safe == nullptr)
                return;

            const auto map = safe->shown().tempoMap();
            safe->editSession ("Quantize Warp Markers", [safe, id, map] (SessionState& n)
            {
                const auto where = n.findClip (id);

                if (! where.has_value())
                    return false;

                const auto& c = n.tracks[(size_t) where->first].clips[(size_t) where->second];
                const auto anchor = TempoFollow::anchorBeat (n, c);
                std::vector<SessionClip::WarpMarker> warps;

                for (auto w : c.tempoFollow.warps)
                {
                    const auto line = safe->timeWithBars ? safe->snappedToGrid (map.frameAtBeatPosition (anchor + w.beat))
                                                         : map.beatFrame (std::llround (anchor + w.beat));
                    w.beat = map.beatPosition (line) - anchor;

                    if (w.beat > (warps.empty() ? 0.0 : warps.back().beat) + 1.0e-6)
                        warps.push_back (w);
                }

                return SessionEdits::setWarpMarkers (n, id, warps);
            });
        });

        menu.addItem ("Add Warp Marker at Cursor", editable && cursor > clip.position && cursor < clip.getEnd(), false, [safe, id, rate]
        {
            if (safe == nullptr)
                return;

            const auto at = safe->cursor;
            safe->editSession ("Add Warp Marker", [id, rate, at] (SessionState& n)
            {
                const auto where = n.findClip (id);

                if (! where.has_value())
                    return false;

                const auto& c = n.tracks[(size_t) where->first].clips[(size_t) where->second];
                const auto beat = n.tempoMap().beatPosition (at) - TempoFollow::anchorBeat (n, c);
                const auto frame = (torq::int64) std::llround (TempoFollow::frameOf (c.tempoFollow, beat, rate));
                auto warps = c.tempoFollow.warps;
                warps.push_back ({ frame, beat });
                std::sort (warps.begin(), warps.end(), [] (auto& x, auto& y) { return x.frame < y.frame; });
                return SessionEdits::setWarpMarkers (n, id, warps);
            });
        });

        menu.addItem ("Clear Warp Markers", editable && ! tf.warps.empty(), false, [safe, id]
        {
            if (safe != nullptr)
                safe->editSession ("Clear Warp Markers", [id] (SessionState& n) { return SessionEdits::setWarpMarkers (n, id, {}); });
        });
    }
    else
    {
        if (const auto named = TempoFollow::tempoFromName (clip.source.getFileNameWithoutExtension()))
            menu.addItem ("Follow Tempo at " + torq::String (*named, 1) + " BPM (from its name)", editable, false, [safe, id, bpm = *named]
            {
                if (safe != nullptr)
                    safe->editSession ("Follow Tempo", [id, bpm] (SessionState& n) { return SessionEdits::setClipTempo (n, id, bpm); });
            });

        menu.addItem ("Follow Tempo...", editable, false, [safe, id] { if (safe != nullptr) safe->askClipTempo (id); });
    }

    menu.addSeparator();
    menu.addItem ("Slice at Transients", editable, false, [safe, id, rate]
    {
        if (safe == nullptr)
            return;

        safe->editSession ("Slice at Transients", [id, rate] (SessionState& n)
        {
            const auto where = n.findClip (id);

            if (! where.has_value())
                return false;

            const auto& c = n.tracks[(size_t) where->first].clips[(size_t) where->second];
            const auto span = TempoFollow::spanOf (n, c);
            const auto& audio = c.tempoFollow.follows() ? *c.tempoFollow.original : *c.audio;
            const auto anchor = TempoFollow::anchorBeat (n, c);
            const auto map = n.tempoMap();
            std::vector<torq::int64> cuts;

            for (const auto f : TempoFollow::transients (audio, (torq::int64) span.start, (torq::int64) span.end, rate))
                cuts.push_back (c.tempoFollow.follows() ? map.frameAtBeatPosition (anchor + TempoFollow::beatOf (c.tempoFollow, (double) f, rate))
                                                        : c.position + (f - c.offset));

            return SessionEdits::sliceClip (n, id, cuts) > 0;
        });
    });

    // The clip as an instrument: Torqwave Sampler playing its file.
    menu.addItem ("New Sampler Track from Clip", clip.source != torq::File() && onSamplerFromClip != nullptr, false, [safe, id]
    {
        if (safe != nullptr && safe->onSamplerFromClip != nullptr)
            safe->onSamplerFromClip (id, false);
    });
    menu.addItem ("Slice to Sampler Track", editable && clip.source != torq::File() && onSamplerFromClip != nullptr, false, [safe, id]
    {
        if (safe != nullptr && safe->onSamplerFromClip != nullptr)
            safe->onSamplerFromClip (id, true);
    });

    return menu;
}

void MultitrackView::askClipTempo (torq::uint32 clipId)
{
    const auto where = shown().findClip (clipId);

    if (! where.has_value())
        return;

    const auto& c = shown().tracks[(size_t) where->first].clips[(size_t) where->second];
    const auto& audio = c.tempoFollow.follows() ? c.tempoFollow.original : c.audio;

    if (audio == nullptr)
        return;

    // What it might be: its own tempo set before, its name's, what its attacks keep to (in the
    // first minute it plays), else the session's.
    const auto rate = shown().sampleRate;
    const auto span = TempoFollow::spanOf (shown(), c);
    const auto named = TempoFollow::tempoFromName (c.source.getFileNameWithoutExtension());
    const auto detected = TempoFollow::detectTempo (*audio, (torq::int64) span.start, torq::jmin ((torq::int64) span.end, (torq::int64) span.start + (torq::int64) (60.0 * rate)), rate);
    const auto guess = c.tempoFollow.follows() ? c.tempoFollow.bpm : named.has_value() ? *named : detected.has_value() ? *detected : shown().tempo;

    torq::String message ("The clip's own tempo, in beats a minute (20 to 400). It is then stretched to the session's tempo, and follows it.");

    if (named.has_value())
        message << "\nFrom its name: " << torq::String (*named, 1) << ".";

    message << (detected.has_value() ? "\nDetected in the audio: " + torq::String (*detected, 1) + "." : torq::String ("\nNo steady beat was detected in the audio."));

    auto* window = new torq::AlertWindow ("Clip Tempo", message, torq::MessageBoxIconType::NoIcon);
    window->addTextEditor ("bpm", torq::String (guess, 1), "Tempo (BPM)");
    window->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    window->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    const torq::Component::SafePointer<MultitrackView> safe (this);
    window->enterModalState (true, torq::ModalCallbackFunction::create ([safe, window, clipId] (int result)
    {
        if (result != 1 || safe == nullptr)
            return;

        const auto bpm = window->getTextEditorContents ("bpm").trim().getDoubleValue();

        if (bpm < 20.0 || bpm > 400.0)
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Clip Tempo", "A clip's tempo is from 20 to 400 BPM.");
            return;
        }

        safe->editSession ("Follow Tempo", [clipId, bpm] (SessionState& n) { return SessionEdits::setClipTempo (n, clipId, bpm); });
    }), true);
}

torq::int64 MultitrackView::warpMarkerFrame (const SessionClip& c, const SessionClip::WarpMarker& w) const
{
    return shown().tempoMap().frameAtBeatPosition (TempoFollow::anchorBeat (shown(), c) + w.beat);
}

std::optional<std::pair<torq::uint32, int>> MultitrackView::warpMarkerAt (torq::Point<int> p) const
{
    for (size_t t = 0; t < shown().tracks.size(); ++t)
        for (auto& c : shown().tracks[t].clips)
        {
            if (! c.tempoFollow.follows() || c.tempoFollow.warps.empty())
                continue;

            const auto r = clipBounds ((int) t, c);

            if (! r.contains (p) || p.y < r.getY() + 16 || p.y > r.getY() + 30)
                continue;

            for (size_t i = 0; i < c.tempoFollow.warps.size(); ++i)
                if (std::abs ((float) p.x - xForFrame (warpMarkerFrame (c, c.tempoFollow.warps[i]))) <= 5.0f)
                    return std::pair<torq::uint32, int> { c.id, (int) i };
        }

    return std::nullopt;
}

void MultitrackView::setTakeLanesShown (torq::uint32 trackId, bool show)
{
    if (show)
        takeLanesShown.insert (trackId);
    else
        takeLanesShown.erase (trackId);

    updateScrollBars();   // lays the headers out too
    repaint();
}

void MultitrackView::compTake (torq::uint32 clipId, int index, torq::int64 start, torq::int64 end)
{
    auto next = *engine.session.getState();

    if (SessionEdits::compTake (next, clipId, index, start, end))
        engine.session.apply (std::move (next), "Comp Take " + torq::String (index + 1));
}

void MultitrackView::playTakeThroughout (torq::uint32 clipId, int index)
{
    auto next = *engine.session.getState();

    if (SessionEdits::playTakeThroughout (next, clipId, index))
        engine.session.apply (std::move (next), "Choose Take " + torq::String (index + 1));
}

void MultitrackView::chooseTake (torq::uint32 clipId, int index)
{
    auto next = *engine.session.getState();

    if (SessionEdits::chooseTake (next, clipId, index))
        engine.session.apply (std::move (next), "Choose Take " + torq::String (index + 1));
}

std::optional<AutomationTarget> MultitrackView::getShownEnvelope (torq::uint32 trackId) const
{
    if (const auto found = shownEnvelopes.find (trackId); found != shownEnvelopes.end())
        return found->second;

    if (hiddenEnvelopes.count (trackId) > 0)
        return std::nullopt;

    // A track with automation shows it until its envelope is hidden: volume, then pan, then the
    // surround pan, then its first effect parameter.
    const auto* track = shown().findTrack (trackId);

    if (track == nullptr || ! hasLiveAutomation (*track))
        return std::nullopt;

    if (! track->volumeEnvelope.isEmpty())
        return AutomationTarget (AutomationParameter::volume);

    if (! track->panEnvelope.isEmpty())
        return AutomationTarget (AutomationParameter::pan);

    for (size_t i = 0; i < surroundParameters.size(); ++i)
        if (! track->surroundEnvelopes[i].isEmpty())
            return AutomationTarget (surroundParameters[i]);

    for (const auto& e : track->effectEnvelopes)
        if (engine.getTrackEffects().findSlot (trackId, e.slotId) != nullptr)
            return AutomationTarget::effect (e.slotId, e.parameterId);

    return std::nullopt;
}

bool MultitrackView::hasLiveAutomation (const SessionTrack& track) const
{
    // An effect's envelopes outlive it in the session (a removed effect, a swapped instrument):
    // they drive nothing, so they don't count.
    if (! track.volumeEnvelope.isEmpty() || ! track.panEnvelope.isEmpty() || track.hasSurroundAutomation())
        return true;

    const auto& effects = engine.getTrackEffects();
    return std::any_of (track.effectEnvelopes.begin(), track.effectEnvelopes.end(),
                        [&] (const EffectEnvelope& e) { return effects.findSlot (track.id, e.slotId) != nullptr; });
}

void MultitrackView::showEnvelope (torq::uint32 trackId, std::optional<AutomationTarget> parameter)
{
    // Hiding is remembered, so a track's automation doesn't show itself again.
    if (parameter.has_value())
    {
        shownEnvelopes[trackId] = *parameter;
        hiddenEnvelopes.erase (trackId);
    }
    else
    {
        shownEnvelopes.erase (trackId);
        hiddenEnvelopes.insert (trackId);
    }

    repaint();
}

void MultitrackView::showEffectsMenu (torq::uint32 trackId, torq::Component& target)
{
    if (activeSendsBox != nullptr)
    {
        activeSendsBox->dismiss();
        activeSendsBox = nullptr;
    }
    if (activeEffectsBox != nullptr)
    {
        activeEffectsBox->dismiss();
        activeEffectsBox = nullptr;
    }
    activeEffectsBox = &torq::CallOutBox::launchAsynchronously (createEffectsPanel (trackId), target.getScreenBounds(), nullptr);
}

torq::PopupMenu MultitrackView::instrumentMenuFor (torq::uint32 trackId)
{
    torq::PopupMenu menu;
    const auto* current = engine.getTrackEffects().getInstrument (trackId);
    const torq::Component::SafePointer<MultitrackView> safe (this);

    if (current != nullptr)
    {
        menu.addItem ("Instrument Window (" + current->getName() + ")", [safe, trackId] { if (safe != nullptr) safe->showInstrumentWindow (trackId); });
        menu.addItem ("Remove Instrument", [safe, trackId] { if (safe != nullptr) safe->removeTrackInstrument (trackId); });
        menu.addSeparator();
    }

    const auto instruments = Instrument::known (engine.knownPlugins);

    if (instruments.isEmpty())
        menu.addItem ("No instruments: scan with Plug-ins... first", false, false, nullptr);

    const auto ticked = current != nullptr ? current->getPluginDescription() : torq::PluginDescription();
    Instrument::addMenu (menu, instruments, [safe, trackId] (const torq::PluginDescription& d) { if (safe != nullptr) safe->setTrackInstrument (trackId, d); },
                         current != nullptr ? &ticked : nullptr);

    // An external instrument: the notes go out of a MIDI port, to a hardware synth.
    const auto now = engine.session.getState();

    if (const auto* t = now->findTrack (trackId); t != nullptr && ! t->isBus && ! t->isControl() && ! t->isPattern)
    {
        menu.addSeparator();
        torq::PopupMenu out;
        out.addItem ("None", true, ! t->playsMidiOut(), [safe, trackId] { if (safe != nullptr) safe->setTrackMidiOut (trackId, {}, {}); });
        auto listed = false;

        for (auto& d : torq::MidiOutput::getAvailableDevices())
        {
            out.addItem (d.name, true, t->midiOutPort == d.identifier, [safe, trackId, d] { if (safe != nullptr) safe->setTrackMidiOut (trackId, d.identifier, d.name); });
            listed = listed || t->midiOutPort == d.identifier;
        }

        if (t->playsMidiOut() && ! listed)
            out.addItem ((t->midiOutName.isNotEmpty() ? t->midiOutName : t->midiOutPort) + " (not connected)", false, true, nullptr);

        if (t->playsMidiOut())
        {
            out.addSeparator();
            torq::PopupMenu channel;
            channel.addItem ("Each Clip's Own", true, t->midiOutChannel == 0, [safe, trackId] { if (safe != nullptr) safe->setTrackMidiOutChannel (trackId, 0); });

            for (int c = 1; c <= 16; ++c)
                channel.addItem ("Channel " + torq::String (c), true, t->midiOutChannel == c, [safe, trackId, c] { if (safe != nullptr) safe->setTrackMidiOutChannel (trackId, c); });

            out.addSubMenu ("Channel", channel);
            out.addItem ("Offset (" + torq::String (t->midiOutOffsetMs, 1) + " ms)...", [safe, trackId] { if (safe != nullptr) safe->askMidiOutOffset (trackId); });
        }

        menu.addSubMenu ("MIDI Out", out);

        // MIDI from another track's plug-ins (an arpeggiator or chord plug-in there).
        torq::PopupMenu from;
        from.addItem ("None", true, t->midiFromTrackId == 0, [safe, trackId] { if (safe != nullptr) safe->setTrackMidiFrom (trackId, 0); });

        for (auto& other : now->tracks)
            if (other.id != trackId && ! other.isBus && ! other.isControl() && other.isInstrument)
                from.addItem (other.name, true, t->midiFromTrackId == other.id, [safe, trackId, id = other.id] { if (safe != nullptr) safe->setTrackMidiFrom (trackId, id); });

        menu.addSubMenu ("MIDI From", from);
    }

    return menu;
}

void MultitrackView::setTrackMidiOut (torq::uint32 trackId, const torq::String& port, const torq::String& name)
{
    auto next = *engine.session.getState();
    const auto* t = next.findTrack (trackId);

    if (t != nullptr && SessionEdits::setMidiOut (next, trackId, port, name, t->midiOutChannel, t->midiOutOffsetMs))
        engine.session.apply (std::move (next), port.isNotEmpty() ? "MIDI Out" : "No MIDI Out");
}

void MultitrackView::setTrackMidiOutChannel (torq::uint32 trackId, int channel)
{
    auto next = *engine.session.getState();
    const auto* t = next.findTrack (trackId);

    if (t != nullptr && SessionEdits::setMidiOut (next, trackId, t->midiOutPort, t->midiOutName, channel, t->midiOutOffsetMs))
        engine.session.apply (std::move (next), "MIDI Out Channel");
}

void MultitrackView::setTrackMidiOutOffset (torq::uint32 trackId, double offsetMs)
{
    auto next = *engine.session.getState();
    const auto* t = next.findTrack (trackId);

    if (t != nullptr && SessionEdits::setMidiOut (next, trackId, t->midiOutPort, t->midiOutName, t->midiOutChannel, offsetMs))
        engine.session.apply (std::move (next), "MIDI Out Offset");
}

void MultitrackView::askMidiOutOffset (torq::uint32 trackId)
{
    const auto* t = engine.session.getState()->findTrack (trackId);

    if (t == nullptr)
        return;

    auto* window = new torq::AlertWindow ("MIDI Out Offset",
                                          "Milliseconds to send the notes earlier (negative) or later than the audio, so the synth lines up "
                                          "with the session. From -" + torq::String (SessionTrack::maxMidiOutOffsetMs, 0) + " to "
                                          + torq::String (SessionTrack::maxMidiOutOffsetMs, 0) + ".", torq::MessageBoxIconType::NoIcon);
    window->addTextEditor ("ms", torq::String (t->midiOutOffsetMs, 1), "Offset (ms)");
    window->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    window->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
    const torq::Component::SafePointer<MultitrackView> safe (this);
    window->enterModalState (true, torq::ModalCallbackFunction::create ([safe, window, trackId] (int result)
    {
        if (result == 1 && safe != nullptr)
            safe->setTrackMidiOutOffset (trackId, window->getTextEditorContents ("ms").trim().getDoubleValue());
    }), true);
}

void MultitrackView::setTrackMidiFrom (torq::uint32 trackId, torq::uint32 fromId)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setMidiFrom (next, trackId, fromId))
        engine.session.apply (std::move (next), fromId != 0 ? "MIDI From Track" : "No MIDI From Track");
}

void MultitrackView::showInstrumentMenu (torq::uint32 trackId, torq::Component& target)
{
    instrumentMenuFor (trackId).showMenuAsync (torq::PopupMenu::Options().withTargetComponent (target));
}

void MultitrackView::setTrackInstrument (torq::uint32 trackId, const torq::PluginDescription& description)
{
    auto& effects = engine.getTrackEffects();
    for (int i = effects.getNumSlots (trackId) - 1; i >= 0; --i)
        if (auto* p = effects.getPlugin (trackId, i); p != nullptr && TrackEffects::isInstrument (*p))
            engine.removeTrackPlugin (trackId, i);

    addTrackEffect (trackId, description);
}

void MultitrackView::removeTrackInstrument (torq::uint32 trackId)
{
    auto& effects = engine.getTrackEffects();
    for (int i = effects.getNumSlots (trackId) - 1; i >= 0; --i)
        if (auto* p = effects.getPlugin (trackId, i); p != nullptr && TrackEffects::isInstrument (*p))
            engine.removeTrackPlugin (trackId, i);
}

void MultitrackView::setTrackKind (torq::uint32 trackId, bool instrument)
{
    auto next = *engine.session.getState();

    if (! SessionEdits::setTrackKind (next, trackId, instrument))
        return;

    if (! instrument)
        removeTrackInstrument (trackId);

    engine.session.apply (std::move (next), instrument ? "Instrument Track" : "Audio Track");
}

void MultitrackView::setTrackMusical (torq::uint32 trackId, bool musical)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackMusical (next, trackId, musical))
        engine.session.apply (std::move (next), musical ? "Musical Timebase" : "Linear Timebase");
}

void MultitrackView::showInstrumentWindow (torq::uint32 trackId)
{
    if (auto* instrument = engine.getTrackEffects().getInstrument (trackId); instrument != nullptr && onEditPlugin != nullptr)
        onEditPlugin (*instrument);
}

void MultitrackView::addTrackItems (torq::PopupMenu& menu, torq::uint32 trackId)
{
    const torq::Component::SafePointer<MultitrackView> safe (this);
    menu.addItem ("Add Track", [safe]
    {
        if (safe == nullptr)
            return;

        auto next = *safe->engine.session.getState();
        next.addTrack();
        safe->engine.session.apply (std::move (next), "Add Track");
    });

    torq::PopupMenu instruments;
    const auto known = Instrument::known (engine.knownPlugins);

    if (known.isEmpty())
        instruments.addItem ("No instruments: scan with Plug-ins... first", false, false, nullptr);

    Instrument::addMenu (instruments, known, [safe] (const torq::PluginDescription& d) { if (safe != nullptr) safe->addInstrumentTrack (d); });
    menu.addSubMenu ("Add Instrument Track", instruments);
    menu.addItem ("Add Pattern Track", [safe]
    {
        if (safe == nullptr)
            return;

        auto next = *safe->engine.session.getState();
        const auto id = next.addPatternTrack().id;
        safe->engine.session.apply (std::move (next), "Add Pattern Track");
        safe->selectTrackWithId (id);
    });
    menu.addItem ("Add Bus", [safe]
    {
        if (safe == nullptr)
            return;

        auto next = *safe->engine.session.getState();
        next.addBus();
        safe->engine.session.apply (std::move (next), "Add Bus");
    });

    // Around the track the menu was opened on, as Multitrack > Add Folder does the selected one.
    const auto* track = engine.session.getState()->findTrack (trackId);
    const auto around = track != nullptr && ! track->isFolder ? trackId : 0u;
    menu.addItem (around != 0 ? "Add Folder Around " + track->name : torq::String ("Add Folder"),
                  [safe, around] { if (safe != nullptr) safe->addFolderAround (around); });
    menu.addItem ("Add VCA Fader", [safe, joining = track != nullptr && ! track->isControl() && ! track->isPattern ? trackId : 0u]
                  { if (safe != nullptr) safe->addVca (joining); });
}

torq::PopupMenu MultitrackView::laneMenuAt (torq::Point<int> p)
{
    const torq::Component::SafePointer<MultitrackView> safe (this);
    const auto frame = torq::jmax ((torq::int64) 0, snapped (frameForX ((float) p.x), 0, false));
    const auto t = trackAt (p.y);
    const auto* track = torq::isPositiveAndBelow (t, (int) shown().tracks.size()) ? &shown().tracks[(size_t) t] : nullptr;
    const auto trackId = track != nullptr ? track->id : 0u;

    // Moves the cursor to where the menu was opened, the track there selected, before an item that works there.
    const auto here = [safe, frame, t, trackId]
    {
        if (safe == nullptr)
            return false;

        if (trackId != 0)
            safe->selectTrack (t);

        safe->setCursor (frame);
        return true;
    };

    torq::PopupMenu menu;
    if (track != nullptr && ! track->isFolder && ! track->isPattern)
    {
        menu.addSubMenu ("Automation", automationMenuFor (trackId));
        if (! track->isMaster && ! track->isControl())
            menu.addSubMenu ("3D Spatial", spatialMenuFor (trackId));
        menu.addSeparator();
    }

    addTrackItems (menu, trackId);

    if (track != nullptr && track->takesNoteClips())
    {
        menu.addSeparator();
        menu.addItem ("Add Notes Here...", ! track->isFrozen() && onEditNotes != nullptr, false,
                      [safe, here, trackId] { if (here() && safe->onEditNotes != nullptr) safe->onEditNotes (trackId, 0); });
        menu.addItem ("Add Trigger Here", ! track->isFrozen(), false, [safe, here, trackId] { if (here()) safe->addTrigger (trackId); });
    }

    menu.addSeparator();
    menu.addItem ("Paste Here", canPaste(), false, [safe, here] { if (here()) safe->pasteClip(); });
    menu.addItem ("Select All Clips", [safe] { if (safe != nullptr) safe->selectAllClips(); });
    return menu;
}

void MultitrackView::addInstrumentTrack (const torq::PluginDescription& description)
{
    auto next = *engine.session.getState();
    auto& track = next.addInstrumentTrack();
    track.name = description.name;
    const auto id = track.id;
    engine.session.apply (std::move (next), "Add Instrument Track");
    chooseTrack (id);
    setTrackInstrument (id, description);
}

void MultitrackView::chooseTrack (torq::uint32 trackId)
{
    selectedTrackId = trackId;
    rebuildHeaders();
    repaint();

    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

void MultitrackView::addTrackEffect (torq::uint32 trackId, const torq::PluginDescription& description)
{
    const auto name = description.name;
    const auto instrument = description.isInstrument;
    torq::String prevInstName;
    if (instrument)
        if (auto* prev = engine.getTrackEffects().getInstrument (trackId))
            prevInstName = prev->getName();

    engine.addTrackPlugin (trackId, description, [this, trackId, name, prevInstName, instrument, safe = torq::Component::SafePointer<MultitrackView> (this)] (const torq::String& error)
    {
        if (error.isNotEmpty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
            return;
        }

        if (safe == nullptr)
            return;

        if (instrument)
        {
            if (const auto* t = engine.session.getState()->findTrack (trackId))
            {
                const bool genericName = t->name.isEmpty() || t->name.startsWith ("Instrument ")
                                      || t->name.startsWith ("Track ")
                                      || (prevInstName.isNotEmpty() && t->name == prevInstName);
                if (genericName && t->name != name)
                    editTrack (trackId, "Rename Track", true, [name] (SessionTrack& tr) { tr.name = name; });
            }
        }

        if (onEditPlugin == nullptr)
            return;

        const auto& effects = engine.getTrackEffects();
        const auto added = instrument ? 0 : effects.getNumSlots (trackId) - 1;

        if (auto* plugin = effects.getPlugin (trackId, added))
            onEditPlugin (*plugin);
    });
}

void MultitrackView::replaceTrackEffect (torq::uint32 trackId, int slot, const torq::PluginDescription& description)
{
    const auto name = description.name;
    engine.replaceTrackPlugin (trackId, slot, description, [this, trackId, slot, name, safe = torq::Component::SafePointer<MultitrackView> (this)] (const torq::String& error)
    {
        if (error.isNotEmpty())
        {
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Could not load " + name, error);
            return;
        }

        if (safe == nullptr || onEditPlugin == nullptr)
            return;

        const auto& effects = engine.getTrackEffects();
        if (auto* plugin = effects.getPlugin (trackId, slot))
            onEditPlugin (*plugin);
    });
}

void MultitrackView::changeListenerCallback (torq::ChangeBroadcaster*)
{
    state = engine.session.getState();

    // Clips that went, or whose track was hidden or folded away, leave the selection.
    for (auto it = selectedClips.begin(); it != selectedClips.end();)
    {
        const auto where = state->findClip (*it);
        it = where.has_value() && state->isShown (state->tracks[(size_t) where->first]) ? std::next (it) : selectedClips.erase (it);
    }

    if (const auto* t = state->findTrack (selectedTrackId);
        t != nullptr && ! state->isShown (*t) && ! state->isPatternCollapsedChannel (*t))
        selectedTrackId = 0;

    if (const auto where = state->findClip (selectedClip); ! where.has_value() || ! state->isShown (state->tracks[(size_t) where->first]))
        selectedClip = selectedClips.empty() ? 0 : *selectedClips.begin();

    for (auto it = selectedNoteClips.begin(); it != selectedNoteClips.end();)
    {
        const auto where = state->findNoteClip (*it);
        it = where.has_value() && state->isShown (state->tracks[(size_t) where->first]) ? std::next (it) : selectedNoteClips.erase (it);
    }

    if (! isNoteClipSelected (selectedNoteClip))
        selectedNoteClip = selectedNoteClips.empty() ? 0 : *selectedNoteClips.begin();

    for (auto it = armed.begin(); it != armed.end();)
        it = state->findTrack (*it) == nullptr ? armed.erase (it) : std::next (it);

    for (auto it = shownEnvelopes.begin(); it != shownEnvelopes.end();)
        it = state->findTrack (it->first) == nullptr ? shownEnvelopes.erase (it) : std::next (it);

    for (auto it = hiddenEnvelopes.begin(); it != hiddenEnvelopes.end();)
        it = state->findTrack (*it) == nullptr ? hiddenEnvelopes.erase (it) : std::next (it);

    for (auto it = trackHeights.begin(); it != trackHeights.end();)
        it = state->findTrack (it->first) == nullptr ? trackHeights.erase (it) : std::next (it);

    rebuildHeaders();
    updateScrollBars();
    repaint();
}

void MultitrackView::timerCallback()
{
    engine.session.releaseUnusedStates();
    updateHeaderMeters();

    if (engine.getPlayer().isPlaying() && engine.getPlayer().getMode() == DocumentPlayerProcessor::Mode::session)
    {
        // Keep the play position in view.
        const auto x = xForFrame (engine.getPlayer().getPositionFrames());
        const auto area = timelineArea();

        if (x > (float) area.getRight() - 20.0f)
            setView ((double) engine.getPlayer().getPositionFrames() - 20.0 * framesPerPixel, framesPerPixel);

        // Passes hold their controls' values on as the play position moves, and Write starts.
        followPlay (engine.getPlayer().getPositionFrames(),
                    std::exchange (wasPlaying, true) ? std::nullopt : std::optional<torq::int64> (engine.getPlayer().getStartFrame()));

        // Automated controls show their envelope's value as it plays.
        controlsFollowPlay = std::any_of (shown().tracks.begin(), shown().tracks.end(),
                                          [] (auto& t) { return ! t.volumeEnvelope.isEmpty() || ! t.panEnvelope.isEmpty(); });

        if (controlsFollowPlay)
            rebuildHeaders();

        repaint();
    }
    else
    {
        wasPlaying = false;
        finishAutomationPasses();

        if (std::exchange (controlsFollowPlay, false))
            rebuildHeaders();   // back to the cursor's values
    }
}

torq::int64 MultitrackView::controlFrame() const
{
    auto& player = engine.getPlayer();
    return player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session ? player.getHeardFrame() : cursor;
}

bool MultitrackView::isWritingAutomation() const
{
    const auto now = engine.session.getState();
    return std::any_of (now->tracks.begin(), now->tracks.end(), [] (auto& t) { return t.writesAutomation(); });
}

bool MultitrackView::isWritingAutomation (torq::uint32 trackId) const
{
    const auto now = engine.session.getState();
    const auto* t = now->findTrack (trackId);
    return t != nullptr && t->writesAutomation();
}

void MultitrackView::setWritingAutomation (bool on)
{
    const auto now = engine.session.getState();

    for (auto& t : now->tracks)
        if (t.writesAutomation() != on)
            setAutomationMode (t.id, on ? AutomationMode::touch : AutomationMode::read);
}

void MultitrackView::setAutomationMode (torq::uint32 trackId, AutomationMode mode)
{
    // A pass on a track that stops writing ends.
    for (size_t i = passes.size(); i-- > 0;)
        if ((trackId == 0 || passes[i].trackId == trackId) && mode < AutomationMode::touch)
            endPass (i);

    engine.session.setAutomationMode (trackId, mode);
    rebuildHeaders();
}

const MultitrackView::AutomationPass* MultitrackView::findPass (torq::uint32 trackId, const AutomationTarget& p) const noexcept
{
    for (auto& pass : passes)
        if (pass.trackId == trackId && std::find (pass.parameters.begin(), pass.parameters.end(), p) != pass.parameters.end())
            return &pass;

    return nullptr;
}

void MultitrackView::startAutomationPass (torq::uint32 trackId, const AutomationTarget& p, torq::int64 frame, float value)
{
    startAutomationPass (trackId, std::vector<AutomationTarget> { p }, frame, { value });
}

void MultitrackView::startAutomationPass (torq::uint32 trackId, const std::vector<AutomationTarget>& parameters, torq::int64 frame,
                                          const std::vector<float>& values)
{
    const auto current = engine.session.getState();
    const auto* track = current->findTrack (trackId);

    if (track == nullptr || ! track->writesAutomation() || parameters.empty() || parameters.size() != values.size())
        return;

    // A parameter already being written goes on in its pass (Write's, say) rather than in a new one.
    if (std::any_of (parameters.begin(), parameters.end(), [&] (auto& p) { return findPass (trackId, p) != nullptr; }))
    {
        continueAutomationPass (trackId, parameters, frame, values);
        return;
    }

    AutomationPass pass { trackId, track->automationMode, parameters, {}, {} };

    for (size_t i = 0; i < parameters.size(); ++i)
    {
        pass.before.push_back (track->envelope (parameters[i]));
        pass.points.push_back ({ { torq::jmax ((torq::int64) 0, frame), values[i] } });
    }

    const auto& p = parameters.front();

    // An effect parameter being written is held off its envelope, and its envelope shown.
    if (p.parameter == AutomationParameter::effect)
    {
        engine.setTrackEffectTouched (trackId, p.slotId, p.parameterId, true);
        showEnvelope (trackId, p);
    }

    passes.push_back (std::move (pass));
    applyAutomationPasses (p.parameter == AutomationParameter::volume ? "Write Volume Automation"
                           : p.parameter == AutomationParameter::pan ? "Write Pan Automation"
                           : p.parameter == AutomationParameter::effect ? "Write Effect Automation" : "Write Surround Automation");
}

void MultitrackView::effectParameterTouched (const TrackEffects::ParameterTouch& touch, std::optional<torq::int64> playFrame)
{
    using Kind = TrackEffects::ParameterTouch::Kind;
    const auto target = AutomationTarget::effect (touch.slotId, touch.parameterId);
    const auto underWay = isAutomationPassUnderWay (touch.trackId, target);

    if (touch.kind == Kind::begin && ! underWay && isWritingAutomation (touch.trackId) && playFrame.has_value())
        startAutomationPass (touch.trackId, target, *playFrame, touch.value);
    else if ((touch.kind == Kind::change || touch.kind == Kind::begin) && underWay && playFrame.has_value())
        continueAutomationPass (touch.trackId, target, *playFrame, touch.value);
    else if (touch.kind == Kind::end && underWay)
        releaseAutomationPass (touch.trackId, target);
}

void MultitrackView::continueAutomationPass (torq::uint32 trackId, const AutomationTarget& p, torq::int64 frame, float value)
{
    continueAutomationPass (trackId, std::vector<AutomationTarget> { p }, frame, { value });
}

void MultitrackView::continueAutomationPass (torq::uint32 trackId, const std::vector<AutomationTarget>& parameters, torq::int64 frame,
                                             const std::vector<float>& values)
{
    if (parameters.size() != values.size())
        return;

    const auto found = std::find_if (passes.begin(), passes.end(), [&] (auto& pass)
    {
        return pass.trackId == trackId && std::find (pass.parameters.begin(), pass.parameters.end(), parameters.front()) != pass.parameters.end();
    });

    if (found == passes.end())
        return;

    auto& pass = *found;

    if (frame < pass.points.front().back().frame)
    {
        endPass ((size_t) (found - passes.begin()));
        return;
    }

    auto changed = false;

    // The moved parameters take their new values; the pass's others hold theirs.
    for (size_t i = 0; i < pass.parameters.size(); ++i)
    {
        auto& points = pass.points[i];
        const auto moved = std::find (parameters.begin(), parameters.end(), pass.parameters[i]);
        const auto value = moved != parameters.end() ? values[(size_t) (moved - parameters.begin())] : points.back().value;
        const auto held = points.size() >= 2 && torq::exactlyEqual (points[points.size() - 2].value, points.back().value)
                          && torq::exactlyEqual (points.back().value, value);

        // A new value where a held one ends steps there, keeping the hold.
        const auto endsHold = points.size() >= 2 && points[points.size() - 2].frame < points.back().frame
                              && torq::exactlyEqual (points[points.size() - 2].value, points.back().value);

        if (frame == points.back().frame && endsHold && ! torq::exactlyEqual (points.back().value, value))
        {
            points.push_back ({ frame, value });
        }
        else if (frame == points.back().frame || held)
        {
            // The same frame, or a value held still: the last point moves rather than adding one.
            if (frame == points.back().frame && torq::exactlyEqual (points.back().value, value))
                continue;

            points.back() = { frame, value };
        }
        else
        {
            points.push_back ({ frame, value });
        }

        changed = true;
    }

    if (changed)
        applyAutomationPasses ({});
}

void MultitrackView::releaseAutomationPass (torq::uint32 trackId, const AutomationTarget& p)
{
    for (size_t i = 0; i < passes.size(); ++i)
    {
        auto& pass = passes[i];

        if (pass.trackId != trackId || std::find (pass.parameters.begin(), pass.parameters.end(), p) == pass.parameters.end())
            continue;

        if (pass.mode == AutomationMode::touch)
            endPass (i);

        return;
    }
}

void MultitrackView::finishAutomationPasses()
{
    while (! passes.empty())
        endPass (passes.size() - 1);

    passStep.clear();
}

void MultitrackView::endPass (size_t index)
{
    const auto& pass = passes[index];

    if (pass.parameters.front().parameter == AutomationParameter::effect)
    {
        const auto& p = pass.parameters.front();
        engine.setTrackEffectTouched (pass.trackId, p.slotId, p.parameterId, false);
    }

    passes.erase (passes.begin() + (std::ptrdiff_t) index);
}

void MultitrackView::holdPasses (torq::int64 frame)
{
    // A control held still keeps writing its value as the play position moves on.
    for (size_t i = passes.size(); i-- > 0;)
    {
        if (i >= passes.size())
            continue;

        std::vector<float> held;

        for (auto& points : passes[i].points)
            held.push_back (points.back().value);

        continueAutomationPass (passes[i].trackId, passes[i].parameters, frame, held);
    }
}

void MultitrackView::followPlay (torq::int64 frame, std::optional<torq::int64> startedAt)
{
    holdPasses (frame);

    // Tracks in Write write their volume (and pan) from play to stop, as their controls stand.
    const auto now = engine.session.getState();

    for (auto& t : now->tracks)
    {
        if (t.automationMode != AutomationMode::write || t.isFolder || isAutomationPassUnderWay (t.id, AutomationParameter::volume))
            continue;

        const auto from = startedAt.value_or (frame);
        std::vector<AutomationTarget> parameters { AutomationParameter::volume };
        std::vector<float> values { t.valueAt (AutomationParameter::volume, from) };

        if (! t.isVca && ! t.isWide())
        {
            parameters.push_back (AutomationParameter::pan);
            values.push_back (t.valueAt (AutomationParameter::pan, from));
        }

        startAutomationPass (t.id, parameters, from, values);

        if (frame > from)
            continueAutomationPass (t.id, parameters, frame, values);
    }
}

void MultitrackView::applyAutomationPasses (const torq::String& newStep)
{
    auto next = *engine.session.getState();
    const auto returnFrames = (torq::int64) std::llround (returnSeconds * next.sampleRate);

    // Each pass writes over its envelopes as they were when it began.
    for (auto& pass : passes)
        for (size_t i = 0; i < pass.parameters.size(); ++i)
        {
            SessionEdits::setEnvelope (next, pass.trackId, pass.parameters[i], pass.before[i]);
            SessionEdits::writeAutomation (next, pass.trackId, pass.parameters[i], pass.points[i], returnFrames);
        }

    // A pass that starts is an undo step of its own; the rest merge into the latest.
    if (newStep.isNotEmpty())
        passStep = newStep;

    engine.session.apply (std::move (next), passStep, newStep.isEmpty());
}

void MultitrackView::rebuildHeaders()
{
    const auto& tracks = shown().tracks;
    auto same = headers.size() == tracks.size();

    for (size_t i = 0; same && i < tracks.size(); ++i)
        same = headers[i]->trackId == tracks[i].id;

    if (! same)
    {
        headers.clear();

        for (auto& t : tracks)
            headerArea.addAndMakeVisible (*headers.emplace_back (std::make_unique<TrackHeader> (*this, t.id)));

        layoutHeaders();
    }

    for (size_t i = 0; i < tracks.size(); ++i)
        headers[i]->update (tracks[i], (int) i, tracks[i].id == selectedTrackId);
}

void MultitrackView::layoutHeaders()
{
    const auto& tracks = shown().tracks;

    for (size_t i = 0; i < headers.size(); ++i)
    {
        const auto hidden = i < tracks.size() && ! shown().isShown (tracks[i]);
        headers[i]->setVisible (! hidden);
        headers[i]->setBounds (0, trackY ((int) i) - scrollY, headerArea.getWidth(), hidden ? 0 : laneHeightOf ((int) i));
    }
}

void MultitrackView::resized()
{
    auto r = getLocalBounds();
   #if TORQ_IOS
    if (r.getWidth() > 0 && r.getWidth() < 520)
        listWidth = torq::jmin (preferredListWidth, torq::jmax (156, r.getWidth() * 38 / 100));
    else
        listWidth = preferredListWidth;
   #endif
    hScroll.setBounds (r.removeFromBottom (12).withTrimmedLeft (listWidth));
    vScroll.setBounds (r.removeFromRight (12).withTrimmedTop (rulerHeight));
    headerArea.setBounds (r.removeFromLeft (listWidth).withTrimmedTop (rulerHeight));
    layoutHeaders();
    updateScrollBars();
}

//==============================================================================
torq::Rectangle<int> MultitrackView::timelineArea() const
{
    return getLocalBounds().withTrimmedLeft (listWidth).withTrimmedRight (12).withTrimmedBottom (12).withTrimmedTop (rulerHeight);
}

int MultitrackView::rowOf (int track) const
{
    // Past the last track, rows go on as they would for new tracks.
    const auto& tracks = shown().tracks;
    auto row = 0;

    for (int t = 0; t < torq::jmin (track, (int) tracks.size()); ++t)
        row += shown().isShown (tracks[(size_t) t]) ? 1 : 0;

    return row + torq::jmax (0, track - (int) tracks.size());
}

int MultitrackView::laneHeightOf (int track) const noexcept
{
    const auto& tracks = shown().tracks;

    if (torq::isPositiveAndBelow (track, (int) tracks.size()))
        if (const auto it = trackHeights.find (tracks[(size_t) track].id); it != trackHeights.end())
            return torq::jlimit (minLaneHeight, maxLaneHeight, it->second);

    return laneHeight;
}

int MultitrackView::getTrackHeight (torq::uint32 trackId) const noexcept
{
    if (const auto it = trackHeights.find (trackId); it != trackHeights.end())
        return torq::jlimit (minLaneHeight, maxLaneHeight, it->second);

    return laneHeight;
}

void MultitrackView::setTrackHeight (torq::uint32 trackId, int height)
{
    if (trackId == 0)
        return;

    const auto limited = torq::jlimit (minLaneHeight, maxLaneHeight, height);
    const auto current = getTrackHeight (trackId);

    if (limited == current)
        return;

    trackHeights[trackId] = limited;
    layoutHeaders();
    updateScrollBars();
    repaint();
}

void MultitrackView::resetTrackHeight (torq::uint32 trackId)
{
    if (trackHeights.erase (trackId) > 0)
    {
        layoutHeaders();
        updateScrollBars();
        repaint();
    }
}

int MultitrackView::trackY (int track) const
{
    // Past the last track, lanes go on as they would for new tracks.
    const auto& tracks = shown().tracks;
    auto y = 0;

    for (int t = 0; t < torq::jmin (track, (int) tracks.size()); ++t)
        if (shown().isShown (tracks[(size_t) t]))
            y += laneHeightOf (t) + takeLaneCount (t) * takeLaneHeight();

    return y + torq::jmax (0, track - (int) tracks.size()) * laneHeight;
}

int MultitrackView::takeLaneCount (int track) const
{
    const auto& tracks = shown().tracks;

    if (! torq::isPositiveAndBelow (track, (int) tracks.size()) || takeLanesShown.count (tracks[(size_t) track].id) == 0)
        return 0;

    size_t most = 0;

    for (auto& c : tracks[(size_t) track].clips)
        most = torq::jmax (most, c.takes.size());

    return most > 1 ? (int) most : 0;
}

torq::Rectangle<int> MultitrackView::takeLaneBounds (int track, int take, const SessionClip& c) const
{
    const auto x0 = xForFrame (c.position), x1 = xForFrame (c.getEnd());
    const auto top = laneTop (track) + laneHeightOf (track) + take * takeLaneHeight();
    return torq::Rectangle<float> (x0, (float) top + 2.0f, torq::jmax (2.0f, x1 - x0), (float) takeLaneHeight() - 4.0f).toNearestInt();
}

torq::Rectangle<int> MultitrackView::takeNameBounds (int track, int take, const SessionClip& c) const
{
    const auto lane = takeLaneBounds (track, take, c);
    const auto left = torq::jmax (lane.getX(), listWidth);
    return torq::Rectangle<int> (left + 2, lane.getY() + 2, torq::jmin (56, torq::jmax (0, lane.getRight() - left - 4)), 15);
}

std::optional<std::pair<std::pair<int, int>, int>> MultitrackView::takeLaneAt (torq::Point<int> p) const
{
    const auto t = trackAt (p.y);
    const auto lanes = takeLaneCount (t);
    const auto h = laneHeightOf (t);

    if (lanes == 0 || p.y < laneTop (t) + h)
        return std::nullopt;

    const auto take = (p.y - laneTop (t) - h) / takeLaneHeight();
    const auto& clips = shown().tracks[(size_t) t].clips;

    // The topmost clip there (later clips are drawn over earlier ones) that has the take.
    for (auto c = (int) clips.size(); --c >= 0;)
        if (take < (int) clips[(size_t) c].takes.size() && takeLaneBounds (t, take, clips[(size_t) c]).contains (p))
            return std::make_pair (std::make_pair (t, c), take);

    return std::nullopt;
}

int MultitrackView::laneTop (int track) const
{
    return rulerHeight + trackY (track) - scrollY;
}

int MultitrackView::trackAt (int y) const
{
    if (y < rulerHeight)
        return -1;

    // The track shown there, its take lanes included; past the shown ones, the places new
    // tracks would take.
    const auto& tracks = shown().tracks;
    auto below = y - rulerHeight + scrollY;

    for (int t = 0; t < (int) tracks.size(); ++t)
    {
        if (! shown().isShown (tracks[(size_t) t]))
            continue;

        const auto span = laneHeightOf (t) + takeLaneCount (t) * takeLaneHeight();

        if (below < span)
            return t;

        below -= span;
    }

    return (int) tracks.size() + below / laneHeight;
}

float MultitrackView::xForFrame (torq::int64 frame) const
{
    return (float) listWidth + (float) (((double) frame - viewStart) / framesPerPixel);
}

torq::int64 MultitrackView::frameForX (float x) const
{
    return torq::jmax ((torq::int64) 0, (torq::int64) std::llround (viewStart + (double) (x - (float) listWidth) * framesPerPixel));
}

torq::Rectangle<int> MultitrackView::clipBounds (int track, const SessionClip& c) const
{
    const auto x0 = xForFrame (c.position), x1 = xForFrame (c.getEnd());
    return torq::Rectangle<float> (x0, (float) laneTop (track) + 3.0f, torq::jmax (2.0f, x1 - x0), (float) laneHeightOf (track) - 6.0f).toNearestInt();
}

std::optional<std::pair<int, int>> MultitrackView::clipAt (torq::Point<int> p) const
{
    const auto& tracks = shown().tracks;
    const auto t = trackAt (p.y);

    if (! torq::isPositiveAndBelow (t, (int) tracks.size()) || p.x < listWidth)
        return std::nullopt;

    // The topmost (last drawn) clip wins.
    for (auto c = (int) tracks[(size_t) t].clips.size() - 1; c >= 0; --c)
        if (clipBounds (t, tracks[(size_t) t].clips[(size_t) c]).expanded (2, 0).contains (p))
            return std::pair<int, int> { t, c };

    return std::nullopt;
}

torq::Rectangle<int> MultitrackView::noteClipBounds (int track, const NoteClip& c) const
{
    const auto x0 = xForFrame (c.position), x1 = xForFrame (c.getEnd());
    return torq::Rectangle<float> (x0, (float) laneTop (track) + 3.0f, torq::jmax (2.0f, x1 - x0), (float) laneHeightOf (track) - 6.0f).toNearestInt();
}

std::optional<std::pair<int, int>> MultitrackView::noteClipAt (torq::Point<int> p) const
{
    const auto& tracks = shown().tracks;
    const auto t = trackAt (p.y);

    if (! torq::isPositiveAndBelow (t, (int) tracks.size()) || p.x < listWidth)
        return std::nullopt;

    for (auto c = (int) tracks[(size_t) t].noteClips.size() - 1; c >= 0; --c)
        if (noteClipBounds (t, tracks[(size_t) t].noteClips[(size_t) c]).expanded (2, 0).contains (p))
            return std::pair<int, int> { t, c };

    return std::nullopt;
}

void MultitrackView::drawNoteClip (torq::Graphics& g, int track, const NoteClip& c) const
{
    const auto r = noteClipBounds (track, c);
    const auto& t = shown().tracks[(size_t) track];
    const auto own = torq::isPositiveAndBelow (c.colour, (int) TrackColours::palette.size()) ? torq::Colour (TrackColours::palette[(size_t) c.colour].argb)
                                                                                              : TrackColours::of (t, track);
    const auto trackMuted = shown().isMuted (t);
    const auto colour = c.muted ? Theme::faintText : (trackMuted ? own.interpolatedWith (Theme::faintText, 0.72f) : own);
    const auto selected = isNoteClipSelected (c.id);
    const auto* linkedPattern = c.isPattern() ? shown().findPattern (c.patternId) : nullptr;
    const auto playable = linkedPattern != nullptr || engine.getTrackEffects().getInstrument (t.id) != nullptr;

    const auto light = Theme::current().light;
    const auto rf = r.toFloat();
    g.setGradientFill (torq::ColourGradient (colour.withAlpha (light ? 0.16f : 0.20f), 0.0f, rf.getY(),
                                             colour.withAlpha (light ? 0.07f : 0.09f), 0.0f, rf.getBottom(), false));
    g.fillRoundedRectangle (rf, 4.0f);

    auto body = r.reduced (1);
    auto title = body.removeFromTop (16);
    g.setGradientFill (torq::ColourGradient (colour.withAlpha (light ? 0.72f : 0.58f), 0.0f, (float) title.getY(),
                                             colour.withAlpha (light ? 0.56f : 0.42f), 0.0f, (float) title.getBottom(), false));
    g.fillRoundedRectangle (title.toFloat(), 3.0f);
    g.fillRect (title.withTrimmedTop (8));
    g.setColour (torq::Colours::white.withAlpha (light ? 0.30f : 0.18f));
    g.drawHorizontalLine (title.getY(), (float) title.getX() + 3.0f, (float) title.getRight() - 3.0f);
    g.setColour (torq::Colours::black.withAlpha (light ? 0.12f : 0.25f));
    g.drawHorizontalLine (title.getBottom() - 1, (float) title.getX(), (float) title.getRight());

    auto titleText = title.withTrimmedLeft (6).withTrimmedRight (6);

    if (linkedPattern != nullptr && titleText.getWidth() >= 76)
    {
        const auto badge = titleText.removeFromLeft (28).reduced (0, 2);
        g.setColour (Theme::brandOrange());
        g.fillRoundedRectangle (badge.toFloat(), 2.5f);
        g.setColour (torq::Colours::white);
        g.setFont (torq::FontOptions (9.5f, torq::Font::bold));
        g.drawText ("PAT", badge, torq::Justification::centred, false);
        titleText.removeFromLeft (4);
    }

    g.setColour (torq::Colours::white);
    g.setFont (12.0f);
    auto name = linkedPattern != nullptr ? linkedPattern->name : c.name;

    if (c.loopLength > 0 && c.loopLength < c.length)
        name << "  (repeats)";

    if (c.muted)
        name << "  (muted)";
    else if (! playable)
        name << "  (no instrument)";

    g.drawText (name, titleText, torq::Justification::centredLeft, true);

    // The notes as bars, the pitch up the body over the notes' own range (a lone pitch in the
    // middle), each pass of a repeating clip drawn where it plays, with a line at each repeat.
    const auto left = torq::jmax (body.getX(), listWidth), right = torq::jmin (body.getRight(), timelineArea().getRight());

    if (linkedPattern != nullptr)
    {
        if (body.getHeight() >= 6 && right > left)
        {
            std::vector<const PatternChannel*> activeChs;
            for (const auto& ch : linkedPattern->channels)
                if (! ch.muted && ! ch.notes.empty())
                    activeChs.push_back (&ch);

            if (! activeChs.empty())
            {
                const auto period = torq::jmax ((torq::int64) 1, c.getPeriod());
                const auto clipBounds = g.getClipBounds();
                const float bandH = (float) body.getHeight() / (float) activeChs.size();

                for (auto passStart = c.getOrigin(); passStart < c.getEnd(); passStart += period)
                {
                    if (passStart > c.position)
                    {
                        const auto x = xForFrame (passStart);
                        if (x >= (float) left && x <= (float) right)
                        {
                            g.setColour (colour.withAlpha (0.35f));
                            g.drawVerticalLine ((int) x, (float) body.getY(), (float) body.getBottom());
                        }
                    }

                    for (size_t ci = 0; ci < activeChs.size(); ++ci)
                    {
                        const auto& ch = *activeChs[ci];
                        const float bandTop = (float) body.getY() + bandH * (float) ci + 1.0f;
                        const float bandInnerH = torq::jmax (2.0f, bandH - 2.0f);

                        if (ci > 0 && bandH >= 10.0f)
                        {
                            g.setColour (Theme::line.withAlpha (0.35f));
                            g.drawHorizontalLine ((int) (bandTop - 1.0f), (float) left, (float) right);
                        }

                        int low = 127, high = 0;
                        for (const auto& n : ch.notes)
                        {
                            low = torq::jmin (low, n.pitch);
                            high = torq::jmax (high, n.pitch);
                        }
                        const int rows = torq::jmax (1, high - low + 1);
                        const float rowH = torq::jmin (5.0f, bandInnerH / (float) rows);
                        const float notesTop = bandTop + (bandInnerH - rowH * (float) rows) * 0.5f;

                        const auto* chTrack = shown().findTrack (ch.trackId);
                        int chIdx = 0;
                        if (chTrack != nullptr)
                            for (size_t ti = 0; ti < shown().tracks.size(); ++ti)
                                if (shown().tracks[ti].id == chTrack->id) { chIdx = (int) ti; break; }
                        const auto chCol = chTrack != nullptr ? TrackColours::of (*chTrack, chIdx) : colour;
                        g.setColour (chCol.withAlpha (c.muted ? 0.35f : 0.92f));

                        for (const auto& n : ch.notes)
                        {
                            const auto start = passStart + n.start, end = torq::jmin (c.getEnd(), start + n.length);
                            if (n.start >= period || start < c.position || start >= c.getEnd())
                                continue;

                            const auto x0 = torq::jmax ((float) left, xForFrame (start)), x1 = torq::jmin ((float) right, xForFrame (end));
                            const auto y = notesTop + rowH * (float) (high - n.pitch);
                            if (x1 > x0 && (int) y <= clipBounds.getBottom())
                                g.fillRect (torq::Rectangle<float> (x0, y + 0.3f, torq::jmax (2.0f, x1 - x0), torq::jmax (1.8f, rowH - 0.6f)));
                        }
                    }
                }
            }
        }

        g.setColour (selected ? torq::Colours::white : colour.withAlpha (0.60f));
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f, selected ? 2.0f : 1.0f);
        return;
    }

    if (body.getHeight() < 6 || right <= left || c.notes.empty())
    {
        g.setColour (selected ? torq::Colours::white : colour.withAlpha (0.60f));
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f, selected ? 2.0f : 1.0f);
        return;
    }

    int low = 127, high = 0;

    for (auto& n : c.notes)
    {
        low = torq::jmin (low, n.pitch);
        high = torq::jmax (high, n.pitch);
    }

    const auto rows = torq::jmax (1, high - low + 1);
    const auto rowHeight = torq::jmin (6.0f, (float) (body.getHeight() - 2) / (float) rows);
    const auto top = (float) body.getCentreY() - rowHeight * (float) rows * 0.5f;
    const auto period = torq::jmax ((torq::int64) 1, c.getPeriod());
    const auto clip = g.getClipBounds();

    for (auto passStart = c.getOrigin(); passStart < c.getEnd(); passStart += period)
    {
        if (passStart > c.position)
        {
            const auto x = xForFrame (passStart);

            if (x >= (float) left && x <= (float) right)
            {
                g.setColour (colour.withAlpha (0.35f));
                g.drawVerticalLine ((int) x, (float) body.getY(), (float) body.getBottom());
            }
        }

        g.setColour (colour.withAlpha (playable && ! c.muted ? 0.95f : 0.5f));

        for (auto& n : c.notes)
        {
            const auto start = passStart + n.start, end = torq::jmin (c.getEnd(), start + n.length);

            if (n.start >= period || start < c.position || start >= c.getEnd())
                continue;

            const auto x0 = torq::jmax ((float) left, xForFrame (start)), x1 = torq::jmin ((float) right, xForFrame (end));
            const auto y = top + rowHeight * (float) (high - n.pitch);

            if (x1 > x0 && (int) y <= clip.getBottom())
                g.fillRect (torq::Rectangle<float> (x0, y + 0.5f, torq::jmax (1.0f, x1 - x0), torq::jmax (1.0f, rowHeight - 1.0f)));
        }
    }

    g.setColour (selected ? torq::Colours::white : colour.withAlpha (0.60f));
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f, selected ? 2.0f : 1.0f);
}

//==============================================================================
void MultitrackView::setView (double start, double fpp)
{
    const auto width = (double) torq::jmax (1, timelineArea().getWidth());
    framesPerPixel = torq::jlimit (0.05, 1.0e6, fpp);
    // As far as the session, a minute, or a screen past the cursor, whichever is furthest.
    const auto length = torq::jmax ((double) torq::jmax (shown().getLength(), (torq::int64) (shown().sampleRate * 60.0)),
                                    (double) cursor + width * framesPerPixel);
    viewStart = torq::jlimit (0.0, torq::jmax (0.0, length - width * framesPerPixel * 0.5), start);
    updateScrollBars();
    repaint();
}

void MultitrackView::scrollTo (double startFrame)
{
    setView (startFrame, framesPerPixel);
}

SessionPlace MultitrackView::getPlace() const
{
    return { cursor, timeSelection, viewStart, framesPerPixel, scrollY, getSelectedTrack() };
}

void MultitrackView::setPlace (const SessionPlace& place)
{
    setCursor (place.cursor);
    setTimeSelection (place.selection);

    if (torq::isPositiveAndBelow (place.selectedTrack, (int) shown().tracks.size()))
        selectTrack (place.selectedTrack);

    if (place.framesPerPixel > 0.0)
    {
        scrollY = torq::jmax (0, place.scrollY);
        setView (place.viewStart, place.framesPerPixel);   // limits the scroll to the lanes there are
    }
}

void MultitrackView::zoomAround (float x, double factor)
{
    const auto anchor = viewStart + (double) (x - (float) listWidth) * framesPerPixel;
    const auto fpp = framesPerPixel * factor;
    setView (anchor - (double) (x - (float) listWidth) * fpp, fpp);
}

void MultitrackView::zoomIn()     { zoomAround ((float) xForFrame (cursor), 0.5); }
void MultitrackView::zoomOut()    { zoomAround ((float) xForFrame (cursor), 2.0); }

void MultitrackView::zoomToFit()
{
    const auto length = (double) torq::jmax (shown().getLength(), (torq::int64) (shown().sampleRate * 10.0));
    setView (0.0, length * 1.05 / torq::jmax (1, timelineArea().getWidth()));
}

void MultitrackView::setListWidth (int width)
{
    const auto limited = torq::jlimit (headerWidth, maxListWidth, width);
    preferredListWidth = limited;

    if (limited == listWidth)
        return;

    listWidth = limited;
    resized();
    repaint();
}

void MultitrackView::setLaneHeight (int height)
{
    const auto limited = torq::jlimit (minLaneHeight, maxLaneHeight, height);

    if (limited == laneHeight && trackHeights.empty())
        return;

    laneHeight = limited;
    trackHeights.clear();
    layoutHeaders();
    updateScrollBars();
    repaint();
}

void MultitrackView::zoomToRange (torq::Range<torq::int64> range)
{
    if (range.isEmpty())
        return;

    const auto margin = (double) range.getLength() * 0.025;
    setView ((double) range.getStart() - margin, ((double) range.getLength() + 2.0 * margin) / torq::jmax (1, timelineArea().getWidth()));
}

void MultitrackView::showFrames (torq::Range<double> frames)
{
    if (frames.getLength() > 0.0)
        setView (frames.getStart(), frames.getLength() / torq::jmax (1, timelineArea().getWidth()));
}

torq::Range<double> MultitrackView::getVisibleFrames() const
{
    return { viewStart, viewStart + framesPerPixel * timelineArea().getWidth() };
}

void MultitrackView::updateScrollBars()
{
    const auto width = (double) torq::jmax (1, timelineArea().getWidth());
    const auto length = (double) torq::jmax (shown().getLength(), (torq::int64) (shown().sampleRate * 60.0));
    hScroll.setRangeLimits (0.0, torq::jmax (length, viewStart + width * framesPerPixel), torq::dontSendNotification);
    hScroll.setCurrentRange (viewStart, width * framesPerPixel, torq::dontSendNotification);

    const auto visible = torq::jmax (1, timelineArea().getHeight());
    const auto total = trackY ((int) shown().tracks.size()) + laneHeight;
    scrollY = torq::jlimit (0, torq::jmax (0, total - visible), scrollY);
    vScroll.setRangeLimits (0.0, (double) torq::jmax (total, visible), torq::dontSendNotification);
    vScroll.setCurrentRange ((double) scrollY, (double) visible, torq::dontSendNotification);
    layoutHeaders();
}

void MultitrackView::scrollBarMoved (torq::ScrollBar* bar, double newRangeStart)
{
    if (bar == &hScroll)
    {
        setView (newRangeStart, framesPerPixel);
    }
    else
    {
        scrollY = (int) newRangeStart;
        layoutHeaders();
        repaint();
    }
}

//==============================================================================
torq::Rectangle<float> MultitrackView::fadeHandle (int track, const SessionClip& c, bool fadeOut) const
{
    const auto r = clipBounds (track, c).toFloat();
    const auto x = fadeOut ? xForFrame (c.getEnd() - c.fadeOut) : xForFrame (c.position + c.fadeIn);
    return torq::Rectangle<float> (8.0f, 8.0f).withCentre ({ torq::jlimit (r.getX() + 4.0f, r.getRight() - 4.0f, x), r.getY() + 8.0f });
}

MultitrackView::Drag MultitrackView::fadeHandleAt (torq::Point<int> p, int track, const SessionClip& c) const
{
    if (clipBounds (track, c).getWidth() <= 3 * edgeGrab)
        return Drag::none;

    const auto in = fadeHandle (track, c, false), out = fadeHandle (track, c, true);
    const auto point = p.toFloat();
    const auto onIn = in.expanded (3.0f).contains (point), onOut = out.expanded (3.0f).contains (point);

    // Where the handles meet, the nearer one.
    if (onIn && onOut)
        return point.getDistanceFrom (in.getCentre()) <= point.getDistanceFrom (out.getCentre()) ? Drag::fadeIn : Drag::fadeOut;

    return onIn ? Drag::fadeIn : onOut ? Drag::fadeOut : Drag::none;
}

namespace
{
    /** Volume is laid out like the track's fader, with -12 dB half way up. */
    torq::NormalisableRange<float> envelopeScale (AutomationParameter p)
    {
        const auto range = automationRange (p);
        torq::NormalisableRange<float> scale (range.getStart(), range.getEnd());

        if (p == AutomationParameter::volume)
            scale.setSkewForCentre (-12.0f);

        return scale;
    }

    // Envelope lines stay this far inside their lane.
    constexpr float envelopeMargin = 8.0f;
}

float MultitrackView::yForValue (int track, const AutomationTarget& p, float value) const
{
    const auto top = (float) laneTop (track) + envelopeMargin, bottom = (float) (laneTop (track) + laneHeightOf (track)) - envelopeMargin;
    auto proportion = envelopeScale (p.parameter).convertTo0to1 (automationRange (p.parameter).clipValue (value));

    // Pan, and the surround pan's left and right: left at the top.
    if (p.parameter == AutomationParameter::pan || p.parameter == AutomationParameter::surroundX)
        proportion = 1.0f - proportion;

    return bottom - proportion * (bottom - top);
}

float MultitrackView::valueForY (int track, const AutomationTarget& p, float y) const
{
    const auto top = (float) laneTop (track) + envelopeMargin, bottom = (float) (laneTop (track) + laneHeightOf (track)) - envelopeMargin;
    auto proportion = torq::jlimit (0.0f, 1.0f, (bottom - y) / (bottom - top));

    if (p.parameter == AutomationParameter::pan || p.parameter == AutomationParameter::surroundX)
        proportion = 1.0f - proportion;

    return envelopeScale (p.parameter).convertFrom0to1 (proportion);
}

std::optional<MultitrackView::EnvelopeHit> MultitrackView::envelopeAt (torq::Point<int> p) const
{
    const auto& tracks = shown().tracks;
    const auto t = trackAt (p.y);

    if (! torq::isPositiveAndBelow (t, (int) tracks.size()) || p.x < listWidth)
        return std::nullopt;

    const auto& track = tracks[(size_t) t];
    const auto parameter = getShownEnvelope (track.id);

    if (! parameter.has_value())
        return std::nullopt;

    const auto& points = track.envelope (*parameter).points;
    EnvelopeHit hit { t, *parameter, -1 };
    auto nearest = 7.0f;

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto distance = p.toFloat().getDistanceFrom ({ xForFrame (points[i].frame), yForValue (t, *parameter, points[i].value) });

        if (distance < nearest)
        {
            nearest = distance;
            hit.point = (int) i;
        }
    }

    if (hit.point >= 0)
        return hit;

    const auto lineY = yForValue (t, *parameter, lineValueAt (track, *parameter, frameForX ((float) p.x)));
    return std::abs ((float) p.y - lineY) <= 5.0f ? std::optional<EnvelopeHit> (hit) : std::nullopt;
}

namespace
{
    // A clip's gain line: its whole range, 0 dB half way up.
    torq::NormalisableRange<float> clipGainScale()
    {
        torq::NormalisableRange<float> scale (SessionClip::minGainDb, SessionClip::maxGainDb);
        scale.setSkewForCentre (0.0f);
        return scale;
    }

    float yForClipGain (torq::Rectangle<float> area, float db)
    {
        return area.getBottom() - clipGainScale().convertTo0to1 (torq::jlimit (SessionClip::minGainDb, SessionClip::maxGainDb, db)) * area.getHeight();
    }

    float clipGainForY (torq::Rectangle<float> area, float y)
    {
        return clipGainScale().convertFrom0to1 (torq::jlimit (0.0f, 1.0f, (area.getBottom() - y) / area.getHeight()));
    }
}

torq::Rectangle<float> MultitrackView::clipGainArea (int track, const SessionClip& c) const
{
    // The body below the title bar, a little in from its top and bottom.
    return clipBounds (track, c).toFloat().withTrimmedTop (17.0f).reduced (0.0f, 4.0f);
}

torq::int64 MultitrackView::clipAudioFrameForX (const SessionClip& c, float x) const
{
    const auto frame = torq::jlimit (c.position, torq::jmax (c.position, c.getEnd() - 1), frameForX (x));
    return c.offset + (frame - c.position);
}

std::optional<MultitrackView::ClipGainHit> MultitrackView::clipGainAt (torq::Point<int> p) const
{
    if (! showClipGain)
        return std::nullopt;

    const auto hit = clipAt (p);

    if (! hit.has_value())
        return std::nullopt;

    const auto& track = shown().tracks[(size_t) hit->first];
    const auto& clip = track.clips[(size_t) hit->second];
    const auto area = clipGainArea (hit->first, clip);

    if (clip.locked || track.isFrozen() || area.getHeight() < 8.0f)
        return std::nullopt;

    ClipGainHit found { hit->first, hit->second, -1 };
    auto nearest = 7.0f;
    const auto& points = clip.gainEnvelope.points;

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto x = xForFrame (clip.position + points[i].frame - clip.offset);
        const auto distance = p.toFloat().getDistanceFrom ({ x, yForClipGain (area, points[i].value) });

        if (distance < nearest)
        {
            nearest = distance;
            found.point = (int) i;
        }
    }

    if (found.point >= 0)
        return found;

    const auto lineY = yForClipGain (area, clip.gainEnvelope.valueAt (clipAudioFrameForX (clip, (float) p.x)));
    return std::abs ((float) p.y - lineY) <= 5.0f ? std::optional<ClipGainHit> (found) : std::nullopt;
}

void MultitrackView::drawClipGain (torq::Graphics& g, int track, const SessionClip& c) const
{
    if (! showClipGain && c.gainEnvelope.isEmpty())
        return;

    const auto area = clipGainArea (track, c);
    const auto left = torq::jmax (area.getX(), (float) listWidth), right = torq::jmin (area.getRight(), (float) timelineArea().getRight());

    if (area.getHeight() < 8.0f || right <= left)
        return;

    // Sampled every other pixel: the line is straight in dB, and dB aren't spaced evenly here.
    torq::Path line;

    for (auto x = left; ; x = torq::jmin (right, x + 2.0f))
    {
        const auto y = yForClipGain (area, c.gainEnvelope.valueAt (clipAudioFrameForX (c, x)));

        if (line.isEmpty())
            line.startNewSubPath (x, y);
        else
            line.lineTo (x, y);

        if (x >= right)
            break;
    }

    const auto colour = torq::Colour (0xffffb35c).withAlpha (showClipGain ? 1.0f : 0.5f);
    g.setColour (colour);
    g.strokePath (line, torq::PathStrokeType (1.5f));

    if (! showClipGain)
        return;

    for (auto& p : c.gainEnvelope.points)
    {
        const auto x = xForFrame (c.position + p.frame - c.offset);

        if (x < left - 4.0f || x > right + 4.0f)
            continue;

        // A selected point is larger, white with the line's colour round it.
        const auto selected = isPointSelected (shown().tracks[(size_t) track].id, {}, c.id, p);
        const auto dot = torq::Rectangle<float> (selected ? 9.0f : 7.0f, selected ? 9.0f : 7.0f).withCentre ({ x, yForClipGain (area, p.value) });
        g.setColour (selected ? torq::Colours::white : colour);
        g.fillEllipse (dot);

        if (selected)
        {
            g.setColour (colour);
            g.drawEllipse (dot, 2.0f);
        }
    }
}

torq::AudioProcessorParameter* MultitrackView::findEffectParameter (torq::uint32 trackId, const AutomationTarget& target) const
{
    if (target.parameter != AutomationParameter::effect)
        return nullptr;

    auto* plugin = engine.getTrackEffects().findSlot (trackId, target.slotId);

    if (plugin == nullptr)
        return nullptr;

    const auto parameters = TrackEffects::parametersById (*plugin);
    const auto found = parameters.find (target.parameterId);
    return found != parameters.end() ? found->second : nullptr;
}

float MultitrackView::lineValueAt (const SessionTrack& track, const AutomationTarget& target, torq::int64 frame) const
{
    if (target.parameter == AutomationParameter::effect && track.envelope (target).isEmpty())
    {
        const auto* parameter = findEffectParameter (track.id, target);
        return parameter != nullptr ? parameter->getValue() : 0.0f;
    }

    return track.valueAt (target, frame);
}

void MultitrackView::drawEnvelope (torq::Graphics& g, int track, const AutomationTarget& p) const
{
    const auto& t = shown().tracks[(size_t) track];
    const auto& points = t.envelope (p).points;
    const auto area = timelineArea();
    const auto colour = p.parameter == AutomationParameter::volume ? torq::Colour (0xff7ee0ff)
                      : p.parameter == AutomationParameter::pan ? torq::Colour (0xffff9de0)
                      : isSurroundParameter (p.parameter) ? torq::Colour (0xffffc46b) : torq::Colour (0xffb8f07a);
    const auto left = (float) area.getX(), right = (float) area.getRight();
    torq::String label = p.parameter == AutomationParameter::volume ? "Volume" : "Pan (left at the top)";

    if (isSurroundParameter (p.parameter))
    {
        const auto value = lineValueAt (t, p, controlFrame());
        const auto text = (p.parameter == AutomationParameter::surroundWidth || p.parameter == AutomationParameter::surroundSize)
                              ? torq::String (torq::roundToInt (value * 100.0f)) + "%"
                        : p.parameter == AutomationParameter::lfe ? (value <= -60.0f ? torq::String ("off") : torq::String (value, 1) + " dB")
                        : torq::String (value, 2);
        label = (shown().spatial ? "Spatial " : "Surround ") + surroundEnvelopeName (p.parameter) + " " + text
              + ((shown().surround || shown().spatial) ? "" : " (in a surround or spatial master)");
    }

    if (p.parameter == AutomationParameter::effect)
    {
        const auto* plugin = engine.getTrackEffects().findSlot (t.id, p.slotId);
        const auto* parameter = findEffectParameter (t.id, p);
        label = plugin == nullptr || parameter == nullptr ? torq::String ("An effect no longer on this track")
              : plugin->getName() + ": " + parameter->getName (40) + " "
                    + parameter->getText (lineValueAt (t, p, controlFrame()), 40) + parameter->getLabel();
    }

    g.setColour (colour.withAlpha (0.8f));
    g.setFont (11.0f);
    g.drawText (label + (points.empty() ? ": click the line to add a point" : ""),
                torq::Rectangle<float> (left + 6.0f, (float) laneTop (track) + (float) laneHeightOf (track) - 20.0f, 400.0f, 16.0f),
                torq::Justification::centredLeft, false);

    if (points.empty())
    {
        const auto y = yForValue (track, p, lineValueAt (t, p, 0));
        const float dashes[] = { 4.0f, 4.0f };
        g.drawDashedLine ({ left, y, right, y }, dashes, 2, 1.5f);
        return;
    }

    torq::Path line;
    line.startNewSubPath (left, yForValue (track, p, points.front().value));

    for (auto& point : points)
        line.lineTo (xForFrame (point.frame), yForValue (track, p, point.value));

    line.lineTo (right, yForValue (track, p, points.back().value));
    g.setColour (colour);
    g.strokePath (line, torq::PathStrokeType (1.5f));

    for (auto& point : points)
    {
        const auto x = xForFrame (point.frame);

        if (x < left - 5.0f || x > right + 5.0f)
            continue;

        const auto selected = isPointSelected (t.id, p, 0, point);
        const auto dot = torq::Rectangle<float> (selected ? 9.0f : 7.0f, selected ? 9.0f : 7.0f).withCentre ({ x, yForValue (track, p, point.value) });
        g.setColour (selected ? torq::Colours::white : colour);
        g.fillEllipse (dot);
        g.setColour (selected ? colour : torq::Colours::black);
        g.drawEllipse (dot, selected ? 2.0f : 1.0f);
        g.setColour (colour);
    }
}

double MultitrackView::rulerTick() const
{
    // The finest spacing that leaves at least 100 pixels between marks, in the steps the time
    // format counts in.
    const auto rate = shown().sampleRate;
    return TimeFormat::rulerTick (framesPerPixel / rate, rate, shown().timecode);
}

SessionSnap::Targets MultitrackView::snapTargets (torq::uint32 ignoreClip, bool toCursorAndRange) const
{
    SessionSnap::Targets targets;
    targets.ignoreClip = ignoreClip;

    if (isShowingBars())
        targets.beatGrid = snapGrid();
    else
        targets.gridStep = (torq::int64) std::llround (rulerTick() * shown().sampleRate);

    if (toCursorAndRange)
    {
        targets.extra.push_back (cursor);

        if (! timeSelection.isEmpty())
        {
            targets.extra.push_back (timeSelection.getStart());
            targets.extra.push_back (timeSelection.getEnd());
        }
    }

    return targets;
}

torq::int64 MultitrackView::snappedToGrid (torq::int64 frame) const
{
    if (! snapping || ! isShowingBars())
        return snapped (frame, 0, false);

    auto targets = snapTargets (0, false);
    targets.toGrid = true;
    return SessionSnap::snap (*state, frame, snapTolerance(), targets);
}

torq::int64 MultitrackView::snapTolerance() const
{
    return (torq::int64) std::llround (8.0 * framesPerPixel);
}

torq::int64 MultitrackView::snapped (torq::int64 frame, torq::uint32 ignoreClip, bool toCursorAndRange) const
{
    if (! snapping)
        return frame;

    // Snap against the session as it was before the drag, so a dragged clip can't snap to itself.
    return SessionSnap::snap (*state, frame, snapTolerance(), snapTargets (ignoreClip, toCursorAndRange));
}

torq::StringArray MultitrackView::gridSizeNames()
{
    return { "Auto", "Bar", "1/4", "1/8", "1/16", "1/32", "1/8 Triplet", "1/16 Triplet" };
}

void MultitrackView::setGridSize (GridSize g)
{
    gridSize = g;
    repaint();
}

Metronome::Grid MultitrackView::snapGrid() const
{
    switch (gridSize)
    {
        case GridSize::automatic:         return rulerBeats().second;
        case GridSize::bar:               return { 1, 1 };
        case GridSize::beat:              return { 0, 1 };
        case GridSize::eighth:            return { 0, 2 };
        case GridSize::sixteenth:         return { 0, 4 };
        case GridSize::thirtySecond:      return { 0, 8 };
        case GridSize::eighthTriplet:     return { 0, 3 };
        case GridSize::sixteenthTriplet:  return { 0, 6 };
    }

    return rulerBeats().second;
}

std::vector<std::pair<float, MultitrackView::GridLine>> MultitrackView::laneGrid() const
{
    std::vector<std::pair<float, GridLine>> lines;
    const auto& s = shown();
    const auto area = timelineArea();
    const auto first = torq::jmax ((torq::int64) 0, frameForX ((float) area.getX())), last = frameForX ((float) area.getRight());

    if (isShowingBars())
    {
        // The snap grid while its lines are 6 pixels apart or more, else the ruler's marks.
        const auto map = s.tempoMap();
        auto grid = snapGrid();

        if ((grid.bars > 0 ? map.shortestBar() * grid.bars : map.shortestBeat() / torq::jmax (1, grid.division)) / framesPerPixel < 6.0)
            grid = rulerBeats().second;

        map.forEachLine (first, last, grid, [&] (torq::int64 frame, torq::int64 beat)
        {
            const auto onBeat = frame == map.beatFrame (beat);
            lines.emplace_back (xForFrame (frame), onBeat && map.barAndBeat (beat).second == 0 ? GridLine::bar : onBeat ? GridLine::beat : GridLine::division);
        });

        return lines;
    }

    // In time, the ruler's ticks, so the lanes are never bare.
    const auto rate = s.sampleRate, tick = rulerTick();

    for (auto i = (torq::int64) std::floor ((double) first / rate / tick); (double) i * tick * rate <= (double) last; ++i)
        lines.emplace_back (xForFrame ((torq::int64) std::llround ((double) i * tick * rate)), GridLine::time);

    return lines;
}

float MultitrackView::gridAlpha (GridLine line) noexcept
{
    // A bar's line strongest, then a beat's, then the lines between beats; the ruler's ticks in
    // time a little fainter than a beat's.
    switch (line)
    {
        case GridLine::bar:       return 0.30f;
        case GridLine::beat:      return 0.15f;
        case GridLine::division:  return 0.07f;
        case GridLine::time:      return 0.12f;
    }

    return 0.0f;
}

std::pair<Metronome::Grid, Metronome::Grid> MultitrackView::rulerBeats() const
{
    // Labels at least 50 pixels apart: every beat, or every 1, 2, 4... bars. Marks (and the snap
    // grid) every beat while beats are 8 pixels apart, else on the labels. The shortest beat and
    // bar anywhere in the tempo map decide, so the spacing holds at every tempo.
    const auto map = shown().tempoMap();
    const auto beatPixels = map.shortestBeat() / framesPerPixel, barPixels = map.shortestBar() / framesPerPixel;
    Metronome::Grid label;

    if (beatPixels < 50.0)
        for (label.bars = 1; label.bars * barPixels < 50.0 && label.bars < (1 << 24);)
            label.bars *= 2;

    return { label, beatPixels >= 8.0 ? Metronome::Grid {} : label };
}

void MultitrackView::drawBarsRuler (torq::Graphics& g, torq::Rectangle<int> area) const
{
    const auto& s = shown();
    const auto map = s.tempoMap();
    const auto [label, mark] = rulerBeats();
    const auto first = torq::jmax ((torq::int64) 0, frameForX ((float) area.getX())), last = frameForX ((float) area.getRight());
    const auto changeAt = [&s] (torq::int64 bar)
    {
        return std::find_if (s.tempoChanges.begin(), s.tempoChanges.end(), [bar] (auto& c) { return c.bar == bar; });
    };
    const auto full = area.getHeight() >= 20;   // the ruler to itself, or the row above the time
    g.setFont (full ? 11.0f : 9.5f);

    map.forEachLine (first, last, mark, [&] (torq::int64 frame, torq::int64 beat)
    {
        const auto x = xForFrame (frame);
        const auto [bar, inBar] = map.barAndBeat (beat);
        const auto labelled = label.bars == 0 || (inBar == 0 && bar % label.bars == 0);
        const auto change = inBar == 0 ? changeAt (bar) : s.tempoChanges.end();
        g.setColour (change != s.tempoChanges.end() ? torq::Colour (0xfff2cc60) : Theme::dimText);
        g.drawVerticalLine ((int) x, change != s.tempoChanges.end() ? (float) area.getY() : (float) area.getBottom() - (labelled ? (full ? 8.0f : 5.0f) : (full ? 4.0f : 3.0f)),
                            (float) area.getBottom());

        if (! labelled && change == s.tempoChanges.end())
            return;

        // Bars count from 1, and a beat within a bar from 1: "5" is bar 5, "5.3" its third beat.
        // A bar where the tempo changes shows the new tempo and time signature after its number.
        const auto text = inBar == 0 ? torq::String (bar + 1) : torq::String (bar + 1) + "." + torq::String (inBar + 1);
        const auto box = torq::Rectangle<float> (x + 3.0f, (float) area.getY(), 120.0f, (float) area.getHeight() - (full ? 4.0f : 1.0f));
        g.setColour (Theme::text);
        g.drawText (text, box, torq::Justification::centredLeft, false);

        if (change != s.tempoChanges.end())
        {
            g.setColour (torq::Colour (0xfff2cc60));
            g.drawText (torq::String (change->tempo, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " bpm, " + torq::String (change->beatsPerBar) + " beats",
                        box.withTrimmedLeft (torq::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 5.0f),
                        torq::Justification::centredLeft, false);
        }
    });

    // Changes between the marks still show where they are.
    for (auto& c : s.tempoChanges)
        if (const auto frame = map.barFrame (c.bar); frame >= first && frame <= last && label.bars > 1 && c.bar % label.bars != 0)
        {
            g.setColour (torq::Colour (0xfff2cc60));
            g.drawVerticalLine ((int) xForFrame (frame), (float) area.getY(), (float) area.getBottom());
        }
}

void MultitrackView::drawRuler (torq::Graphics& g, torq::Rectangle<int> area) const
{
    auto loopBand = area.removeFromTop (loopStripHeight);
    const auto rulerBand = area;

    // 1. Dedicated Loop Strip along the very top of the timeline (y = 0..loopStripHeight).
    g.setColour (Theme::base.interpolatedWith (Theme::surface, 0.42f));
    g.fillRect (loopBand);

    // Light bar ticks across the Loop Strip so bar boundaries are visible before you drag.
    {
        const auto map = shown().tempoMap();
        const auto first = torq::jmax ((torq::int64) 0, (torq::int64) std::floor (viewStart));
        const auto last = (torq::int64) std::ceil (viewStart + (double) loopBand.getWidth() * framesPerPixel);
        const auto startBar = torq::jmax ((torq::int64) 0, map.barAt (first));
        const auto endBar = map.barAt (last) + 1;
        g.setColour (Theme::line.withAlpha (0.5f));
        for (torq::int64 b = startBar; b <= endBar; ++b)
        {
            const auto x = xForFrame (map.barFrame (b));
            if (x >= (float) loopBand.getX() && x <= (float) loopBand.getRight())
                g.drawVerticalLine ((int) x, (float) loopBand.getY() + 3.0f, (float) loopBand.getBottom() - 2.0f);
        }
    }

    // Soft hover affordance over an empty bar in the Loop Strip.
    if (loopHoverRange.has_value() && ! loopHoverRange->isEmpty() && drag == Drag::none)
    {
        const auto hx0 = torq::jmax ((float) loopBand.getX(), xForFrame (loopHoverRange->getStart()));
        const auto hx1 = torq::jmin ((float) loopBand.getRight(), xForFrame (loopHoverRange->getEnd()));
        if (hx1 > hx0 + 2.0f)
        {
            const auto hr = torq::Rectangle<float> (hx0, (float) loopBand.getY() + 2.0f, hx1 - hx0, (float) loopBand.getHeight() - 4.0f);
            g.setColour (Theme::brandOrange().withAlpha (0.18f));
            g.fillRoundedRectangle (hr, 3.0f);
            g.setColour (Theme::brandOrange().withAlpha (0.48f));
            g.drawRoundedRectangle (hr.reduced (0.5f), 3.0f, 1.0f);
        }
    }

    // Active loop bar with clear left/right bracket caps and length readout.
    if (const auto loop = getLoop(); ! loop.isEmpty())
    {
        const auto on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
        const auto x0 = torq::jmax ((float) loopBand.getX(), xForFrame (loop.getStart()));
        const auto x1 = torq::jmin ((float) loopBand.getRight(), xForFrame (loop.getEnd()));

        if (x1 > x0)
        {
            const auto bar = torq::Rectangle<float> (x0, (float) loopBand.getY() + 2.0f, torq::jmax (4.0f, x1 - x0), (float) loopBand.getHeight() - 4.0f);
            g.setColour (Theme::brandOrange().withAlpha (on ? 0.88f : 0.24f));
            g.fillRoundedRectangle (bar, 3.5f);
            g.setColour (Theme::brandOrange().withAlpha (on ? 1.0f : 0.72f));
            g.drawRoundedRectangle (bar.reduced (0.5f), 3.5f, 1.1f);

            // Crisp left/right bracket handles so resizing edges is obvious.
            if (bar.getWidth() >= 14.0f)
            {
                g.setColour (on ? torq::Colours::white.withAlpha (0.90f) : Theme::brandOrange().withAlpha (0.95f));
                g.fillRoundedRectangle (bar.getX() + 1.5f, bar.getY() + 2.0f, 3.0f, bar.getHeight() - 4.0f, 1.2f);
                g.fillRoundedRectangle (bar.getRight() - 4.5f, bar.getY() + 2.0f, 3.0f, bar.getHeight() - 4.0f, 1.2f);
            }

            // Concise bar/time label inside the loop bar when there is room.
            if (bar.getWidth() >= 48.0f)
            {
                const auto map = shown().tempoMap();
                const auto beats = map.beatPosition (loop.getEnd()) - map.beatPosition (loop.getStart());
                const auto bars = beats / (double) torq::jmax (1, shown().beatsPerBar);
                const auto roundedBars = std::round (bars * 4.0) / 4.0;
                torq::String label;
                if (bar.getWidth() >= 108.0f)
                    label << (on ? "LOOP  ·  " : "LOOP (OFF)  ·  ");
                if (std::abs (roundedBars - std::round (roundedBars)) < 0.01)
                {
                    const int nb = torq::jmax (1, (int) std::round (roundedBars));
                    label << nb << (nb == 1 ? " bar" : " bars");
                }
                else
                {
                    label << torq::String (roundedBars, 2) << " bars";
                }
                g.setColour (on ? torq::Colours::white : Theme::text.withAlpha (0.9f));
                g.setFont (torq::FontOptions (10.5f, torq::Font::bold));
                g.drawText (label, bar.reduced (8.0f, 0.0f).toNearestInt(), torq::Justification::centred, true);
            }
        }
    }

    g.setColour (Theme::line);
    g.drawHorizontalLine (loopBand.getBottom() - 1, (float) loopBand.getX(), (float) loopBand.getRight());

    // 2. Bar / Time Ruler directly underneath the Loop Strip (y = loopStripHeight..timeRulerHeight).
    g.setColour (Theme::surface);
    g.fillRect (rulerBand);

    if (const auto loop = getLoop(); ! loop.isEmpty())
    {
        const auto on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
        const auto x0 = torq::jmax ((float) rulerBand.getX(), xForFrame (loop.getStart()));
        const auto x1 = torq::jmin ((float) rulerBand.getRight(), xForFrame (loop.getEnd()));
        if (x1 > x0)
        {
            g.setColour (Theme::brandOrange().withAlpha (on ? 0.14f : 0.06f));
            g.fillRect (torq::Rectangle<float> (x0, (float) rulerBand.getY(), x1 - x0, (float) rulerBand.getHeight()));
        }
    }

    // Bars and beats; with the time too, in a second, smaller row under them.
    auto r = rulerBand;
    if (isShowingBars() && timeWithBars)
    {
        drawBarsRuler (g, r.removeFromTop (r.getHeight() * 7 / 12));
        drawTimeRuler (g, r);
        return;
    }

    if (isShowingBars())
    {
        drawBarsRuler (g, r);
        return;
    }

    drawTimeRuler (g, r);
}

void MultitrackView::drawTimeRuler (torq::Graphics& g, torq::Rectangle<int> area) const
{
    const auto rate = shown().sampleRate;
    const auto secondsPerPixel = framesPerPixel / rate;
    const auto tick = rulerTick();
    const auto full = area.getHeight() >= 20;   // the ruler to itself, or a row under the bars

    g.setFont (full ? 11.0f : 9.0f);
    const auto startSeconds = viewStart / rate;
    const auto endSeconds = startSeconds + area.getWidth() * secondsPerPixel;

    for (auto t = std::floor (startSeconds / tick) * tick; t <= endSeconds; t += tick)
    {
        const auto x = xForFrame ((torq::int64) std::llround (t * rate));
        g.setColour (Theme::dimText);
        g.drawVerticalLine ((int) x, (float) area.getBottom() - (full ? 6.0f : 3.0f), (float) area.getBottom());
        g.setColour (Theme::text);
        g.drawText (TimeFormat::rulerLabel (t, tick, rate, shown().timecode), torq::Rectangle<float> (x + 3.0f, (float) area.getY(), 96.0f, (float) area.getHeight() - (full ? 4.0f : 1.0f)),
                    torq::Justification::centredLeft, false);
    }
}

void MultitrackView::drawClip (torq::Graphics& g, int track, const SessionClip& c) const
{
    const auto r = clipBounds (track, c);
    const auto& tr = shown().tracks[(size_t) track];
    const auto own = TrackColours::of (c, tr, track);
    const auto trackMuted = shown().isMuted (tr);
    const auto colour = c.muted ? Theme::faintText : (trackMuted ? own.interpolatedWith (Theme::faintText, 0.72f) : own);
    const auto selected = isClipSelected (c.id);

    const auto light = Theme::current().light;
    const auto rf = r.toFloat();
    g.setGradientFill (torq::ColourGradient (colour.withAlpha (light ? 0.18f : 0.24f), 0.0f, rf.getY(),
                                             colour.withAlpha (light ? 0.08f : 0.11f), 0.0f, rf.getBottom(), false));
    g.fillRoundedRectangle (rf, 4.0f);

    auto body = r.reduced (1);
    auto title = body.removeFromTop (16);
    g.setGradientFill (torq::ColourGradient (colour.withAlpha (light ? 0.72f : 0.60f), 0.0f, (float) title.getY(),
                                             colour.withAlpha (light ? 0.56f : 0.42f), 0.0f, (float) title.getBottom(), false));
    g.fillRoundedRectangle (title.toFloat(), 3.0f);
    g.fillRect (title.withTrimmedTop (8));
    g.setColour (torq::Colours::white.withAlpha (light ? 0.30f : 0.18f));
    g.drawHorizontalLine (title.getY(), (float) title.getX() + 3.0f, (float) title.getRight() - 3.0f);
    g.setColour (torq::Colours::black.withAlpha (light ? 0.12f : 0.25f));
    g.drawHorizontalLine (title.getBottom() - 1, (float) title.getX(), (float) title.getRight());
    g.setColour (torq::Colours::white);
    g.setFont (12.0f);
    auto name = c.takes.size() > 1 && ! c.comp.empty() ? c.name + "  (comp of " + torq::String ((int) c.takes.size()) + " takes)"
              : c.takes.size() > 1 ? c.name + "  (take " + torq::String (c.activeTake + 1) + " of " + torq::String ((int) c.takes.size()) + ")"
                                   : c.name;

    if (! torq::exactlyEqual (c.gainDb, 0.0f))
        name << "  " << (c.gainDb > 0.0f ? "+" : "") << torq::String (c.gainDb, 1) << " dB";

    if (c.muted)
        name << "  (muted)";

    if (c.tempoFollow.follows())
        name << "  " << torq::String (c.tempoFollow.bpm, 1) << " BPM" << (TempoFollow::isStale (shown(), c) ? " (stretching...)" : "");

    if (c.effects.isOn())
        name << "  FX: " << ClipEffects::describe (c.effects) << (ClipEffects::isStale (shown(), c) ? " (rendering...)" : "");

    const auto badges = (c.locked ? 20 : 0) + (c.groupId != 0 ? 20 : 0);
    g.drawText (name, title.withTrimmedLeft (12).withTrimmedRight (badges > 0 ? badges + 4 : 10), torq::Justification::centredLeft, true);   // clear of the fade handles

    if (c.locked && title.getWidth() > 40)
    {
        // A padlock at the right of the title bar.
        const auto box = title.removeFromRight (20).withSizeKeepingCentre (8, 10).toFloat();
        const auto lockBody = box.withTrimmedTop (4.0f);
        torq::Path shackle;
        shackle.addCentredArc (box.getCentreX(), lockBody.getY(), 2.6f, 3.2f, 0.0f, -torq::MathConstants<float>::halfPi,
                               torq::MathConstants<float>::halfPi, true);
        g.strokePath (shackle, torq::PathStrokeType (1.3f));
        g.fillRect (lockBody);
    }

    if (c.groupId != 0 && title.getWidth() > 40)
    {
        // Two chain links: the clip is in a group.
        const auto box = title.removeFromRight (20).withSizeKeepingCentre (14, 8).toFloat();
        g.drawRoundedRectangle (box.withWidth (8.0f), 3.0f, 1.3f);
        g.drawRoundedRectangle (box.withTrimmedLeft (6.0f), 3.0f, 1.3f);
    }

    if (body.getHeight() >= 18)
    {
        g.setColour (Theme::overlay.withAlpha (0.07f));
        g.drawHorizontalLine (body.getCentreY(), (float) body.getX(), (float) body.getRight());
    }

    drawWaveform (g, body, track, c, -1, colour);

    // Warp markers: a handle under the title bar and a faint line down, where each plays.
    if (c.tempoFollow.follows())
    {
        for (size_t i = 0; i < c.tempoFollow.warps.size(); ++i)
        {
            const auto at = warpMarkerFrame (c, c.tempoFollow.warps[i]);

            if (at <= c.position || at >= c.getEnd())
                continue;

            const auto x = xForFrame (at);
            const auto active = drag == Drag::warpMarker && dragWarpClip == c.id && dragWarp == (int) i;
            g.setColour (Theme::accent.withAlpha (active ? 0.9f : 0.45f));
            g.drawVerticalLine (torq::roundToInt (x), (float) body.getY(), (float) body.getBottom());
            torq::Path handle;
            handle.addTriangle (x - 5.0f, (float) body.getY(), x + 5.0f, (float) body.getY(), x, (float) body.getY() + 9.0f);
            g.setColour (Theme::accent.withAlpha (active ? 1.0f : 0.85f));
            g.fillPath (handle);
        }
    }

    // A comp's joins: a tick down from the title bar at each one.
    if (c.comp.size() > 1)
    {
        g.setColour (torq::Colours::white.withAlpha (0.7f));
        const auto base = c.takeZeroFrame (c.position);

        for (size_t i = 1; i < c.comp.size(); ++i)
            if (const auto at = c.position + (c.comp[i].from - base); at > c.position && at < c.getEnd())
                g.drawVerticalLine (torq::roundToInt (xForFrame (at)), (float) body.getY(), (float) body.getBottom());
    }

    // Fades as the curves they play, from silence up to full level.
    const auto drawFade = [&] (FadeShape shape, float silentX, float fullX)
    {
        const auto top = (float) r.getY() + 16.0f, bottom = (float) r.getBottom();
        const auto curve = fadeCurve (shape, silentX, fullX, top, bottom);
        auto shade = curve;
        shade.lineTo (silentX, top);
        shade.closeSubPath();
        g.setColour (torq::Colours::black.withAlpha (0.25f));
        g.fillPath (shade);
        g.setColour (torq::Colours::white.withAlpha (0.6f));
        g.strokePath (curve, torq::PathStrokeType (1.0f));
    };

    if (c.note.isNotEmpty() && body.getHeight() > 40)
    {
        g.setColour (torq::Colours::white.withAlpha (0.75f));
        g.setFont (11.0f);
        g.drawText (c.note, body.removeFromBottom (14).withTrimmedLeft (6).withTrimmedRight (6), torq::Justification::centredLeft, true);
    }

    if (c.fadeIn > 0)
        drawFade (c.fadeInShape, (float) r.getX(), xForFrame (c.position + c.fadeIn));

    if (c.fadeOut > 0)
        drawFade (c.fadeOutShape, (float) r.getRight(), xForFrame (c.getEnd() - c.fadeOut));

    if (r.getWidth() > 3 * edgeGrab && ! c.locked)
    {
        g.setColour (torq::Colours::white.withAlpha (selected ? 0.95f : 0.6f));

        for (auto fadeOut : { false, true })
            g.fillRect (fadeHandle (track, c, fadeOut));
    }

    g.setColour (selected ? cursorColour : colour.withAlpha (0.72f));
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 4.0f, selected ? 2.0f : 1.0f);
}

void MultitrackView::drawWaveform (torq::Graphics& g, torq::Rectangle<int> body, int track, const SessionClip& c, int take, torq::Colour colour) const
{
    // One peak per pixel column, each channel in its own band; the channels that play (the
    // first two, or up to six or eight on a 5.1 or 7.1 track, a 5.1 or 7.1 clip's named down the
    // left). A take's audio, or with take -1 what the clip plays: its comp's take in each part.
    if (c.audio == nullptr || body.getHeight() <= 4)
        return;

    const auto wideChannels = shown().tracks[(size_t) track].wideChannels();
    const auto channels = torq::jmin (wideChannels > 0 ? wideChannels : 2, c.audio->getNumChannels());
    const auto clipGain = torq::Decibels::decibelsToGain (c.gainDb);
    const auto left = torq::jmax (body.getX(), listWidth);
    const auto right = torq::jmin (body.getRight(), timelineArea().getRight());
    const auto bandHeight = (float) body.getHeight() / (float) channels;
    g.setColour (colour.withAlpha (0.9f));

    // Where session frame f is in the audio drawn there: (audio, its frame).
    const auto source = [&c, take] (torq::int64 f) -> std::pair<const AudioSnapshot*, torq::int64>
    {
        if (c.takes.empty() || (take < 0 && c.comp.empty()))
            return { c.audio.get(), c.offset + (f - c.position) };

        const auto zero = c.takeZeroFrame (f);
        const auto& t = c.takes[(size_t) (take >= 0 ? take : c.takeAt (zero))];
        return { t.audio.get(), zero + t.shift };
    };

    for (int x = left; x < right; ++x)
    {
        const auto f0 = torq::jlimit (c.position, c.getEnd(), frameForX ((float) x));
        const auto f1 = torq::jlimit (c.position, c.getEnd(), frameForX ((float) x + 1.0f));
        const auto [audio, a0] = source (f0);

        if (audio == nullptr)
            continue;

        const auto start = torq::jmax ((torq::int64) 0, a0);
        const auto end = torq::jmin (torq::jmax (a0 + 1, a0 + (f1 - f0)), audio->getNumFrames());

        if (end <= start)
            continue;

        for (int ch = 0; ch < torq::jmin (channels, audio->getNumChannels()); ++ch)
        {
            const auto mid = (float) body.getY() + bandHeight * ((float) ch + 0.5f);
            const auto peak = audio->getPeak (ch, start, end);
            const auto top = mid - torq::jlimit (0.0f, 1.0f, peak.getEnd() * clipGain) * bandHeight * 0.5f;
            const auto bottom = mid - torq::jlimit (-1.0f, 0.0f, peak.getStart() * clipGain) * bandHeight * 0.5f;
            g.drawVerticalLine (x, top, torq::jmax (top + 1.0f, bottom));
        }
    }

    if (Surround::isSurround (channels) && bandHeight >= 10.0f)
    {
        g.setColour (torq::Colours::white.withAlpha (0.6f));
        g.setFont (9.0f);

        for (int ch = 0; ch < channels; ++ch)
        {
            const auto mid = (float) body.getY() + bandHeight * ((float) ch + 0.5f);
            g.drawText (Surround::channelName (channels, ch),
                        torq::Rectangle<float> ((float) left + 3.0f, mid - bandHeight * 0.5f, 24.0f, bandHeight), torq::Justification::centredLeft, false);
        }
    }
}

void MultitrackView::drawTakeLanes (torq::Graphics& g, int track) const
{
    const auto lanes = takeLaneCount (track);

    if (lanes == 0)
        return;

    const auto& t = shown().tracks[(size_t) track];
    const auto area = timelineArea();

    for (int k = 0; k < lanes; ++k)
    {
        const auto top = laneTop (track) + laneHeightOf (track) + k * takeLaneHeight();
        g.setColour (laneAlternate.darker (0.15f));
        g.fillRect (area.getX(), top, area.getWidth(), takeLaneHeight());
        g.setColour (laneLine);
        g.drawHorizontalLine (top + takeLaneHeight() - 1, (float) area.getX(), (float) area.getRight());
    }

    for (auto& c : t.clips)
    {
        const auto colour = c.muted ? Theme::faintText : TrackColours::of (c, t, track);
        const auto base = c.takeZeroFrame (c.position);

        for (int k = 0; k < (int) c.takes.size() && c.takes.size() > 1; ++k)
        {
            const auto r = takeLaneBounds (track, k, c);
            g.setColour (colour.withAlpha (0.1f));
            g.fillRoundedRectangle (r.toFloat(), 3.0f);

            // The parts the clip plays of this take, lit.
            const auto playing = [&] (torq::int64 from, torq::int64 to)
            {
                const auto x0 = torq::jmax ((float) r.getX(), xForFrame (from)), x1 = torq::jmin ((float) r.getRight(), xForFrame (to));

                if (x1 > x0)
                {
                    g.setColour (colour.withAlpha (0.3f));
                    g.fillRect (torq::Rectangle<float> (x0, (float) r.getY(), x1 - x0, (float) r.getHeight()));
                }
            };

            if (c.comp.empty())
            {
                if (k == c.activeTake)
                    playing (c.position, c.getEnd());
            }
            else
            {
                for (size_t i = 0; i < c.comp.size(); ++i)
                    if (c.comp[i].take == k)
                        playing (i == 0 ? c.position : c.position + (c.comp[i].from - base),
                                 i + 1 < c.comp.size() ? c.position + (c.comp[i + 1].from - base) : c.getEnd());
            }

            drawWaveform (g, r.reduced (0, 1), track, c, k, colour);

            const auto name = takeNameBounds (track, k, c);
            g.setColour (colour.withAlpha (0.6f));
            g.fillRoundedRectangle (name.toFloat(), 3.0f);
            g.setColour (torq::Colours::white);
            g.setFont (11.0f);
            g.drawText ("Take " + torq::String (k + 1), name, torq::Justification::centred, true);
            g.setColour (colour.withAlpha (0.5f));
            g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);
        }
    }
}

void MultitrackView::paint (torq::Graphics& g)
{
    g.fillAll (background);
    const auto area = timelineArea();
    const auto& s = shown();

    {
        torq::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area);

        const auto grid = laneGrid();

        for (int t = 0; t < (int) s.tracks.size(); ++t)
        {
            if (! s.isShown (s.tracks[(size_t) t]))
                continue;

            const auto lane = torq::Rectangle<int> (area.getX(), laneTop (t), area.getWidth(), laneHeightOf (t));
            g.setColour (s.tracks[(size_t) t].id == selectedTrackId ? Theme::hover : (rowOf (t) % 2 == 0 ? laneColour : laneAlternate));
            g.fillRect (lane);

            // The grid, behind the clips.
            for (auto [x, line] : grid)
            {
                g.setColour (Theme::overlay.withAlpha (gridAlpha (line)));
                g.drawVerticalLine ((int) x, (float) lane.getY(), (float) lane.getBottom() - 1.0f);
            }

            g.setColour (laneLine);
            g.drawHorizontalLine (lane.getBottom() - 1, (float) lane.getX(), (float) lane.getRight());

            const auto& track = s.tracks[(size_t) t];

            if (track.isBus)
            {
                torq::StringArray feeders;

                for (auto& other : s.tracks)
                    if (other.findSend (track.id) != nullptr)
                        feeders.add (other.name);
                    else if (other.outputBusId == track.id && &other != &track)
                        feeders.add (other.name + " (output)");

                g.setColour (Theme::overlay.withAlpha (0.04f));
                g.fillRect (lane.reduced (0, 3));
                g.setColour (Theme::dimText);
                g.setFont (13.0f);
                const auto* into = s.outputBusOf (track);

                const auto text = track.isMaster ? torq::String ("Master: the whole mix plays through its effects, then its volume.")
                                : (feeders.isEmpty() ? torq::String ("Bus: nothing plays here yet. Use a track's Sends button.")
                                                     : "Bus: from " + feeders.joinIntoString (", "))
                                      + (into != nullptr ? "; plays into " + into->name
                                         : track.deviceOutput >= 0 ? "; plays out of interface outputs " + torq::String (track.deviceOutput + 1) + "/" + torq::String (track.deviceOutput + 2)
                                                                   : torq::String());
                g.drawText (text, lane.reduced (12, 0), torq::Justification::centredLeft);
            }

            // A folder's lane: where its members have clips, one thin bar per member.
            if (track.isFolder)
            {
                std::vector<int> members;

                for (int m = 0; m < (int) s.tracks.size(); ++m)
                    if (s.tracks[(size_t) m].folderId == track.id)
                        members.push_back (m);

                const auto band = lane.reduced (0, 6).toFloat();
                const auto barHeight = members.empty() ? 0.0f : torq::jmin (8.0f, band.getHeight() / (float) members.size());

                for (size_t i = 0; i < members.size(); ++i)
                {
                    const auto& member = s.tracks[(size_t) members[i]];
                    const auto y = band.getY() + barHeight * (float) i;

                    for (auto& c : member.clips)
                    {
                        const auto x0 = torq::jmax ((float) lane.getX(), xForFrame (c.position)), x1 = torq::jmin ((float) lane.getRight(), xForFrame (c.getEnd()));

                        if (x1 > x0)
                        {
                            g.setColour (TrackColours::of (c, member, members[i]).withAlpha (c.muted ? 0.25f : 0.6f));
                            g.fillRect (torq::Rectangle<float> (x0, y + 1.0f, x1 - x0, torq::jmax (1.0f, barHeight - 2.0f)));
                        }
                    }
                }

                if (members.empty())
                {
                    g.setColour (Theme::dimText);
                    g.setFont (13.0f);
                    g.drawText ("Folder: empty. Right-click a track's header to put it in.", lane.reduced (12, 0), torq::Justification::centredLeft);
                }
            }

            for (auto& c : track.clips)
                drawClip (g, t, c);

            for (auto& c : track.noteClips)
                drawNoteClip (g, t, c);

            // Live mirrored pattern MIDI preview on expanded instrument lanes: shows each
            // instrument's real MIDI notes from placed Pattern Track clips (never a blank lane!).
            if (track.isInstrument && ! track.isPattern)
            {
                for (const auto& pt : s.tracks)
                {
                    if (! pt.isPattern)
                        continue;
                    for (const auto& pc : pt.noteClips)
                    {
                        if (! pc.isPattern())
                            continue;
                        if (const auto* pat = s.findPattern (pc.patternId))
                            if (const auto* ch = pat->findChannel (track.id); ch != nullptr && ! ch->notes.empty())
                                drawPatternChannelPreview (g, t, track, pc, *pat, *ch);
                    }
                }
            }

            drawTakeLanes (g, t);

            // Where clips overlap, a later clip covers the fade out under it: draw the fade outs
            // again on top, so a crossfade shows both its curves.
            for (auto& c : track.clips)
            {
                if (c.fadeOut <= 0)
                    continue;

                const auto r = clipBounds (t, c);
                g.setColour (torq::Colours::white.withAlpha (0.6f));
                g.strokePath (fadeCurve (c.fadeOutShape, (float) r.getRight(), xForFrame (c.getEnd() - c.fadeOut), (float) r.getY() + 16.0f, (float) r.getBottom()),
                              torq::PathStrokeType (1.0f));
            }

            // Crossfades: their area across the overlap, and while one is dragged, its length.
            for (const auto& x : SessionEdits::crossfadesOn (shown(), t))
            {
                auto b = crossfadeBounds (x).toFloat();

                if (b.getHeight() <= 0.0f)
                    continue;

                const auto dragged = (drag == Drag::crossfadeLength || drag == Drag::crossfadeMove) && x.in == dragCrossfade.in;
                g.setColour (Theme::accent.withAlpha (dragged ? 0.22f : 0.10f));
                g.fillRect (b);
                g.setColour (Theme::accent.withAlpha (0.7f));
                g.drawRect (b, 1.0f);

                if (dragged && b.getWidth() >= 44.0f)
                {
                    const auto ms = (double) x.length() * 1000.0 / shown().sampleRate;
                    g.setColour (torq::Colours::white);
                    g.setFont (11.0f);
                    g.drawText (torq::String (ms, ms < 10.0 ? 1 : 0) + " ms", b.removeFromBottom (14.0f), torq::Justification::centred, false);
                }
            }

            // A frozen track plays its rendered audio: an icy wash over the frames it covers, so
            // it is clear its clips can't be changed until it is unfrozen.
            if (track.isFrozen())
            {
                const auto x0 = torq::jmax ((float) lane.getX(), xForFrame (0));
                const auto x1 = torq::jmin ((float) lane.getRight(), xForFrame (track.frozenAudio->getNumFrames()));

                if (x1 > x0)
                {
                    g.setColour (frozenColour.withAlpha (0.18f));
                    g.fillRect (torq::Rectangle<float> (x0, (float) lane.getY(), x1 - x0, (float) lane.getHeight() - 1.0f));
                }

                g.setColour (frozenColour);
                g.setFont (12.0f);
                g.drawText ("Frozen", lane.withTrimmedLeft (6).withTrimmedBottom (3).withHeight (lane.getHeight() - 3),
                            torq::Justification::bottomLeft);
            }

            for (auto& c : track.clips)
                drawClipGain (g, t, c);

            if (const auto parameter = getShownEnvelope (track.id))
                drawEnvelope (g, t, *parameter);
        }

        if (s.tracks.empty())
        {
            g.setColour (Theme::dimText);
            g.setFont (15.0f);
            g.drawText ("Drop audio files here, or choose Multitrack > Import Audio", area, torq::Justification::centred);
        }

        // Live ghost preview when dragging a Pattern from the Pattern Picker onto the timeline.
        if (patternDropId != 0)
        {
            if (const auto* pat = s.findPattern (patternDropId))
            {
                // Resolve the exact Pattern Track where the drop will land (matching SessionEdits::placePattern).
                int targetLane = -1;
                if (torq::isPositiveAndBelow (patternDropTrack, (int) s.tracks.size()) && s.tracks[(size_t) patternDropTrack].takesPatternClips())
                {
                    targetLane = patternDropTrack;
                }
                else if (patternDropTrack < (int) s.tracks.size())
                {
                    for (size_t i = 0; i < s.tracks.size(); ++i)
                        if (s.tracks[i].takesPatternClips())
                        {
                            targetLane = (int) i;
                            break;
                        }
                }

                const bool createsLane = ! torq::isPositiveAndBelow (targetLane, (int) s.tracks.size());
                const auto patLen = pat->lengthFrames (s.tempoMap());
                const auto x0 = torq::jmax ((float) listWidth, xForFrame (patternDropFrame));
                const auto x1 = torq::jmin ((float) area.getRight(), xForFrame (patternDropFrame + patLen));
                const int laneY = ! createsLane
                                    ? laneTop (targetLane)
                                    : (s.tracks.empty() ? rulerHeight : laneTop ((int) s.tracks.size() - 1) + laneHeightOf ((int) s.tracks.size() - 1));
                const int laneH = ! createsLane ? laneHeightOf (targetLane) : trackHeight;

                if (x1 > x0)
                {
                    const auto ghost = torq::Rectangle<float> (x0, (float) laneY + 2.0f, x1 - x0, (float) laneH - 4.0f);
                    const auto col = torq::isPositiveAndBelow (pat->colour, (int) TrackColours::palette.size())
                                       ? torq::Colour (TrackColours::palette[(size_t) pat->colour].argb)
                                       : Theme::brandOrange();
                    g.setColour (col.withAlpha (0.28f));
                    g.fillRoundedRectangle (ghost, 4.0f);
                    g.setColour (Theme::brandOrange());
                    g.drawRoundedRectangle (ghost, 4.0f, 1.8f);
                    g.setColour (torq::Colours::white);
                    g.setFont (torq::FontOptions (12.0f, torq::Font::bold));
                    g.drawText ((createsLane ? "+ Pattern Track  " : "PAT  ") + pat->name, ghost.reduced (8.0f, 4.0f).withHeight (18.0f), torq::Justification::centredLeft, true);
                }
            }
        }

        // The loop, lit down the lanes as in the ruler (brighter while Loop Playback is on), so what
        // will go round shows on every track.
        if (const auto loop = getLoop(); ! loop.isEmpty())
        {
            const auto on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
            const auto x0 = torq::jmax ((float) area.getX(), xForFrame (loop.getStart())), x1 = torq::jmin ((float) area.getRight(), xForFrame (loop.getEnd()));

            if (x1 > x0)
            {
                g.setColour (Theme::brandOrange().withAlpha (on ? 0.09f : 0.03f));
                g.fillRect (torq::Rectangle<float> (x0, (float) area.getY(), x1 - x0, (float) area.getHeight()));
                g.setColour (Theme::brandOrange().withAlpha (on ? 0.55f : 0.25f));
                g.drawVerticalLine ((int) x0, (float) area.getY(), (float) area.getBottom());
                g.drawVerticalLine ((int) x1, (float) area.getY(), (float) area.getBottom());
            }
        }

        if (! timeSelection.isEmpty())
        {
            const auto x0 = xForFrame (timeSelection.getStart()), x1 = xForFrame (timeSelection.getEnd());
            g.setColour (Theme::overlay.withAlpha (0.08f));
            g.fillRect (torq::Rectangle<float> (x0, (float) area.getY(), x1 - x0, (float) area.getHeight()));
        }

        if (! recording.isEmpty())
        {
            std::vector<int> lanes;

            for (int t = 0; t < (int) s.tracks.size(); ++t)
                if (isArmed (s.tracks[(size_t) t].id) && s.isShown (s.tracks[(size_t) t]))
                    lanes.push_back (t);

            if (lanes.empty())
                lanes.push_back ((int) s.tracks.size());

            const auto x0 = xForFrame (recording.getStart()), x1 = xForFrame (recording.getEnd());

            for (auto lane : lanes)
            {
                const auto r = torq::Rectangle<float> (x0, (float) laneTop (lane) + 2.0f, torq::jmax (1.0f, x1 - x0), (float) laneHeightOf (lane) - 4.0f);
                g.setColour (Theme::danger.withAlpha (0.3f));
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (Theme::danger);
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            }
        }

        // A track being moved: a line where it would land, above or below the track there, or
        // the folder it would go into, outlined.
        if (trackDropIndex >= 0)
        {
            const auto from = getSelectedTrack();
            g.setColour (cursorColour);

            if (dropsIntoFolder (from, trackDropIndex))
            {
                g.drawRect (torq::Rectangle<int> (0, laneTop (trackDropIndex), getWidth(), laneHeightOf (trackDropIndex)), 3);
            }
            else
            {
                const auto y = trackDropIndex > from ? laneTop (trackDropIndex + 1) : laneTop (trackDropIndex);
                g.fillRect (0, y - 1, getWidth(), 3);
            }
        }

        g.setColour (cursorColour);
        g.drawVerticalLine ((int) xForFrame (cursor), (float) area.getY(), (float) area.getBottom());

        auto& player = engine.getPlayer();

        if (player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session)
        {
            g.setColour (playColour);
            g.drawVerticalLine ((int) xForFrame (player.getHeardFrame()), (float) area.getY(), (float) area.getBottom());
        }
    }

    drawRuler (g, { area.getX(), 0, area.getWidth(), timeRulerHeight });
    drawMarkers (g, area);
    drawArranger (g, area);

    if (! timeSelection.isEmpty())
    {
        const auto x0 = torq::jmax ((float) area.getX(), xForFrame (timeSelection.getStart()));
        const auto x1 = torq::jmin ((float) area.getRight(), xForFrame (timeSelection.getEnd()));
        g.setColour (cursorColour.withAlpha (0.35f));

        if (x1 > x0)
            g.fillRect (torq::Rectangle<float> (x0, (float) timeRulerHeight - 5.0f, x1 - x0, 5.0f));
    }
    // A rubber band, over what it has crossed.
    if (drag == Drag::rubberBand && ! rubberBand.isEmpty())
    {
        g.setColour (Theme::accent.withAlpha (0.15f));
        g.fillRect (rubberBand);
        g.setColour (Theme::accent);
        g.drawRect (rubberBand, 1);
    }

    // A note clip being drawn: where it would go, outlined.
    if (drag == Drag::drawNotes && drawEnd != drawStart && drawTrack >= 0 && ! s.tracks.empty())
    {
        const auto last = torq::jmin (drawTrack, (int) s.tracks.size() - 1);
        const auto top = drawTrack < (int) s.tracks.size() ? laneTop (drawTrack) : laneTop (last) + laneHeightOf (last) + (drawTrack - last - 1) * laneHeight;
        const auto h = laneHeightOf (drawTrack);
        const auto x0 = xForFrame (torq::jmin (drawStart, drawEnd)), x1 = xForFrame (torq::jmax (drawStart, drawEnd));
        const auto r = torq::Rectangle<float> (x0, (float) top + 3.0f, torq::jmax (2.0f, x1 - x0), (float) h - 6.0f);
        g.setColour (Theme::accent.withAlpha (0.25f));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (r, 3.0f, 1.5f);
    }

    // A note clip being stretched: where it would play, outlined, with the ratio.
    if (! stretchTo.isEmpty() && (drag == Drag::stretchNotesStart || drag == Drag::stretchNotesEnd) && dragTrack >= 0 && dragTrack < (int) s.tracks.size())
    {
        auto stretched = dragNoteClip;
        stretched.position = stretchTo.getStart();
        stretched.length = stretchTo.getLength();
        const auto r = noteClipBounds (dragTrack, stretched).toFloat();
        g.setColour (Theme::accent);
        g.drawRoundedRectangle (r, 3.0f, 1.5f);
        g.setFont (torq::FontOptions (11.0f));
        g.drawText (torq::String (100.0 * (double) stretchTo.getLength() / (double) torq::jmax ((torq::int64) 1, dragNoteClip.length), 1) + "%",
                    r.reduced (4.0f, 2.0f).toNearestInt(), torq::Justification::topLeft, false);
    }

    // A clip being stretched: where it would play, outlined, with the ratio.
    if (! stretchTo.isEmpty() && (drag == Drag::stretchStart || drag == Drag::stretchEnd) && dragTrack >= 0 && dragTrack < (int) s.tracks.size())
    {
        auto stretched = dragClip;
        stretched.position = stretchTo.getStart();
        stretched.length = stretchTo.getLength();
        const auto r = clipBounds (dragTrack, stretched).toFloat();
        g.setColour (cursorColour);
        g.drawRect (r, 2.0f);
        g.setFont (11.0f);
        g.drawText (torq::String (100.0 * (double) stretchTo.getLength() / (double) torq::jmax ((torq::int64) 1, dragClip.length), 1) + "%",
                    r.reduced (6.0f, 2.0f), torq::Justification::topRight, false);
    }

    g.setColour (Theme::surface);
    g.fillRect (0, 0, listWidth, rulerHeight);

    // Loop strip header label (y = 0..loopStripHeight): click to toggle Loop Playback.
    {
        const auto loop = getLoop();
        const auto on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
        g.setColour (Theme::base.interpolatedWith (Theme::surface, 0.42f));
        g.fillRect (0, 0, listWidth, loopStripHeight);
        g.setColour (on ? Theme::brandOrange() : Theme::dimText.withAlpha (0.55f));
        g.fillEllipse (9.0f, (float) loopStripHeight * 0.5f - 3.5f, 7.0f, 7.0f);
        g.setColour (on ? Theme::text : Theme::dimText);
        g.setFont (torq::FontOptions (11.0f, on ? torq::Font::bold : torq::Font::plain));
        const torq::String loopHdr = loop.isEmpty() ? "Loop  (drag timeline)" : (on ? "Loop  (ON)" : "Loop  (OFF)");
        g.drawText (loopHdr, torq::Rectangle<int> (21, 0, listWidth - 25, loopStripHeight), torq::Justification::centredLeft, true);
        g.setColour (Theme::line);
        g.drawHorizontalLine (loopStripHeight - 1, 0.0f, (float) listWidth);
    }

    g.setColour (Theme::text);
    g.setFont (11.5f);
    g.drawText (torq::String (s.sampleRate / 1000.0, 1) + " kHz session",
                torq::Rectangle<int> (8, loopStripHeight, listWidth - 8, timeRulerHeight - loopStripHeight),
                torq::Justification::centredLeft);

    // The Arranger strip's label: its chain, when there is one.
    torq::StringArray chain;

    for (auto id : s.arrangement)
        if (const auto* sec = s.findSection (id))
            chain.add (sec->name);

    g.setColour (s.playArrangement ? Theme::accentLight : Theme::dimText);
    g.setFont (11.0f);
    g.drawText (chain.isEmpty() ? torq::String ("Arranger") : (s.playArrangement ? "Playing: " : "Chain: ") + chain.joinIntoString (", "),
                torq::Rectangle<int> (8, arrangerTop, listWidth - 12, arrangerHeight), torq::Justification::centredLeft, true);
}

//==============================================================================
torq::uint32 MultitrackView::sectionAt (torq::Point<int> p) const
{
    if (p.x < listWidth || p.y < arrangerTop || p.y >= rulerHeight)
        return 0;

    for (auto& sec : shown().sections)
        if ((float) p.x >= xForFrame (sec.start) && (float) p.x < xForFrame (sec.getEnd()))
            return sec.id;

    return 0;
}

void MultitrackView::drawArranger (torq::Graphics& g, torq::Rectangle<int> area) const
{
    const auto strip = torq::Rectangle<int> (area.getX(), arrangerTop, area.getWidth(), arrangerHeight);
    g.setColour (Theme::surface);
    g.fillRect (strip);

    torq::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (strip);
    g.setFont (11.0f);

    for (auto& sec : shown().sections)
    {
        const auto r = torq::Rectangle<float> (xForFrame (sec.start), (float) strip.getY() + 1.0f,
                                               torq::jmax (2.0f, xForFrame (sec.getEnd()) - xForFrame (sec.start)), (float) strip.getHeight() - 2.0f);
        const auto colour = sec.colour >= 0 ? torq::Colour (TrackColours::palette[(size_t) sec.colour].argb) : Theme::accent;
        const auto moving = drag == Drag::sectionMove && dragSection == sec.id;
        g.setColour (colour.withAlpha (moving ? 0.25f : 0.55f));
        g.fillRoundedRectangle (r.reduced (0.5f, 0.0f), 3.0f);
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (0.5f, 0.0f), 3.0f, 1.0f);
        g.setColour (torq::Colours::white);
        g.drawText (sec.name, r.reduced (5.0f, 0.0f), torq::Justification::centredLeft, true);
    }

    // A section being drawn, sized, or moved (where it would land).
    if (sectionPreview.has_value() && ! sectionPreview->isEmpty())
    {
        const auto r = torq::Rectangle<float> (xForFrame (sectionPreview->getStart()), (float) strip.getY() + 1.0f,
                                               torq::jmax (2.0f, xForFrame (sectionPreview->getEnd()) - xForFrame (sectionPreview->getStart())),
                                               (float) strip.getHeight() - 2.0f);
        g.setColour (cursorColour);
        g.drawRoundedRectangle (r, 3.0f, 2.0f);
    }
}

void MultitrackView::renameSection (torq::uint32 id)
{
    const auto* sec = engine.session.getState()->findSection (id);

    if (sec == nullptr)
        return;

    auto* box = new torq::AlertWindow ("Rename Section", {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", sec->name);
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, id] (int result)
    {
        const auto name = box->getTextEditorContents ("name");

        if (result == 1)
            editSession ("Rename Section", [&] (SessionState& next) { return SessionEdits::renameSection (next, id, name); });
    }), true);
}

void MultitrackView::askToInsertBars (torq::uint32 id)
{
    auto* box = new torq::AlertWindow ("Insert Bars", "Empty bars to put in before the section, at the tempo there.", torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("bars", "4", "Bars");
    box->getTextEditor ("bars")->setInputRestrictions (3, "0123456789");
    box->addButton ("Insert", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, id] (int result)
    {
        const auto bars = box->getTextEditorContents ("bars").getIntValue();

        if (result == 1)
            editSession ("Insert Bars", [&] (SessionState& next) { return SessionEdits::insertBarsBefore (next, id, bars); });
    }), true);
}

bool MultitrackView::editSession (const torq::String& description, const std::function<bool (SessionState&)>& edit)
{
    auto next = *engine.session.getState();

    if (! edit (next))
        return false;

    engine.session.apply (std::move (next), description);
    return true;
}

void MultitrackView::addSectionFromRange()
{
    const auto range = timeSelection;

    if (! range.isEmpty())
        editSession ("Add Section", [range] (SessionState& next) { return SessionEdits::addSection (next, range.getStart(), range.getEnd()) != 0; });
}

void MultitrackView::setPlayArrangement (bool on)
{
    editSession (on ? "Play Arrangement" : "Stop Playing Arrangement", [on] (SessionState& next) { return SessionEdits::setPlayArrangement (next, on); });
}

bool MultitrackView::flattenArrangement()
{
    return editSession ("Flatten Arrangement", [] (SessionState& next) { return SessionEdits::flattenArrangement (next); });
}

void MultitrackView::showSectionMenu (torq::uint32 id)
{
    const auto* found = shown().findSection (id);

    if (found == nullptr)
        return;

    const auto sec = *found;
    const torq::Component::SafePointer<MultitrackView> safe (this);
    torq::PopupMenu menu;
    menu.addItem ("Rename...", [safe, id] { if (safe != nullptr) safe->renameSection (id); });

    torq::PopupMenu colours;
    colours.addItem ("Default", true, sec.colour < 0, [safe, id]
                     { if (safe != nullptr) safe->editSession ("Colour Section", [id] (SessionState& n) { return SessionEdits::setSectionColour (n, id, -1); }); });

    for (int c = 0; c < (int) TrackColours::palette.size(); ++c)
    {
        torq::PopupMenu::Item item (TrackColours::palette[(size_t) c].name);
        item.setTicked (sec.colour == c);
        item.setColour (torq::Colour (TrackColours::palette[(size_t) c].argb));
        item.setAction ([safe, id, c]
                        { if (safe != nullptr) safe->editSession ("Colour Section", [id, c] (SessionState& n) { return SessionEdits::setSectionColour (n, id, c); }); });
        colours.addItem (std::move (item));
    }

    menu.addSubMenu ("Colour", colours);
    menu.addSeparator();
    menu.addItem ("Duplicate", [safe, id, end = sec.getEnd()]
                  { if (safe != nullptr) safe->editSession ("Duplicate Section", [id, end] (SessionState& n) { return SessionEdits::moveSection (n, id, end, true); }); });
    menu.addItem ("Insert Bars Before...", [safe, id] { if (safe != nullptr) safe->askToInsertBars (id); });
    menu.addItem ("Delete Section and Its Time", [safe, id]
                  { if (safe != nullptr) safe->editSession ("Delete Section", [id] (SessionState& n) { return SessionEdits::deleteSection (n, id); }); });
    menu.addItem ("Remove from Arranger", [safe, id]
                  { if (safe != nullptr) safe->editSession ("Remove Section", [id] (SessionState& n) { return SessionEdits::removeSection (n, id); }); });
    menu.addSeparator();
    menu.addItem ("Add to Chain", [safe, id]
                  {
                      if (safe != nullptr)
                          safe->editSession ("Add to Chain", [id] (SessionState& n)
                          {
                              auto chain = n.arrangement;
                              chain.push_back (id);
                              return SessionEdits::setArrangement (n, std::move (chain));
                          });
                  });
    menu.addSubMenu ("Arrangement", arrangerMenu());
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

torq::PopupMenu MultitrackView::arrangerMenu()
{
    const auto& s = shown();
    const torq::Component::SafePointer<MultitrackView> safe (this);
    torq::PopupMenu menu;
    menu.addItem ("Add Section from Range", ! timeSelection.isEmpty(), false, [safe] { if (safe != nullptr) safe->addSectionFromRange(); });
    menu.addSeparator();
    menu.addItem ("Play Arrangement", ! s.arrangement.empty(), s.playArrangement,
                  [safe, on = ! s.playArrangement] { if (safe != nullptr) safe->setPlayArrangement (on); });

    // The chain, each entry with a click to take it out.
    torq::PopupMenu chain;

    for (size_t i = 0; i < s.arrangement.size(); ++i)
        if (const auto* sec = s.findSection (s.arrangement[i]))
            chain.addItem (torq::String ((int) i + 1) + ". " + sec->name + ": Remove", [safe, i]
            {
                if (safe != nullptr)
                    safe->editSession ("Remove from Chain", [i] (SessionState& n)
                    {
                        auto entries = n.arrangement;

                        if (i >= entries.size())
                            return false;

                        entries.erase (entries.begin() + (std::ptrdiff_t) i);
                        return SessionEdits::setArrangement (n, std::move (entries));
                    });
            });

    chain.addSeparator();
    chain.addItem ("Clear Chain", ! s.arrangement.empty(), false,
                   [safe] { if (safe != nullptr) safe->editSession ("Clear Chain", [] (SessionState& n) { n.playArrangement = false; return SessionEdits::setArrangement (n, {}); }); });
    menu.addSubMenu ("Chain", chain, true);
    menu.addItem ("Flatten Arrangement", ! s.arrangement.empty(), false, [safe] { if (safe != nullptr) safe->flattenArrangement(); });
    return menu;
}

//==============================================================================
int MultitrackView::markerAt (torq::Point<int> p) const
{
    if (p.x < listWidth || p.y < timeRulerHeight || p.y >= arrangerTop)
        return -1;

    const auto& markers = shown().markers;
    int best = -1;
    auto bestDistance = 7.0f;

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto d = std::abs (xForFrame (markers[i].start) - (float) p.x);

        if (! markers[i].isRegion() && d < bestDistance)
        {
            best = (int) i;
            bestDistance = d;
        }
    }

    if (best >= 0)
        return best;

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];

        if (m.isRegion() && (float) p.x >= xForFrame (m.start) - 3.0f && (float) p.x <= xForFrame (m.getEnd()) + 3.0f
            && (best < 0 || m.length < markers[(size_t) best].length))
            best = (int) i;
    }

    return best;
}

void MultitrackView::drawMarkers (torq::Graphics& g, torq::Rectangle<int> area) const
{
    const auto lane = torq::Rectangle<int> (area.getX(), timeRulerHeight, area.getWidth(), markerLaneHeight).toFloat();
    g.setColour (Theme::raised);
    g.fillRect (lane);

    g.saveState();
    g.reduceClipRegion (area.getX(), 0, area.getWidth(), area.getBottom());
    g.setFont (11.0f);
    const auto& markers = shown().markers;
    const auto top = lane.getBottom(), bottom = (float) area.getBottom();

    for (size_t i = 0; i < markers.size(); ++i)
    {
        const auto& m = markers[i];
        const auto x1 = xForFrame (m.start);
        const auto active = drag == Drag::marker && (int) i == dragMarker;
        const auto colour = TrackColours::of (m);

        if (m.isRegion())
        {
            const auto x2 = xForFrame (m.getEnd());

            if (x2 < (float) area.getX() || x1 > (float) area.getRight())
                continue;

            const auto bar = torq::Rectangle<float> (x1, lane.getY() + 2.0f, torq::jmax (2.0f, x2 - x1), lane.getHeight() - 4.0f);
            g.setColour (colour.withAlpha (active ? 0.75f : 0.45f));
            g.fillRoundedRectangle (bar, 2.0f);
            g.setColour (colour.withAlpha (0.45f));
            g.drawVerticalLine ((int) x1, top, bottom);
            g.drawVerticalLine ((int) x2, top, bottom);
            g.setColour (Theme::textStrong);
            g.drawText (m.name, bar.reduced (4.0f, 0.0f), torq::Justification::centredLeft, true);
        }
        else
        {
            if (x1 < (float) area.getX() - 100.0f || x1 > (float) area.getRight())
                continue;

            torq::Path flag;
            flag.addTriangle (x1, lane.getY() + 2.0f, x1 + 7.0f, lane.getCentreY(), x1, lane.getBottom() - 2.0f);
            g.setColour (active ? colour.brighter (0.4f) : colour);
            g.fillPath (flag);
            g.setColour (colour.withAlpha (0.55f));
            g.drawVerticalLine ((int) x1, top, bottom);
            g.setColour (Theme::textStrong);
            g.drawText (m.name, torq::Rectangle<float> (x1 + 9.0f, lane.getY(), 120.0f, lane.getHeight()), torq::Justification::centredLeft, true);
        }
    }

    g.restoreState();
}

void MultitrackView::addMarker()
{
    auto next = *engine.session.getState();
    auto& player = engine.getPlayer();
    Marker m;

    // While the session plays (or records), what is playing; otherwise the time range or the cursor.
    if (player.isPlaying() && player.getMode() == DocumentPlayerProcessor::Mode::session)
        m.start = torq::jmax ((torq::int64) 0, player.getHeardFrame());
    else if (! timeSelection.isEmpty())
        m = { timeSelection.getStart(), timeSelection.getLength(), {} };
    else
        m.start = cursor;

    m.name = MarkerEdits::nextName (next.markers, m.isRegion());
    next.markers.push_back (m);
    MarkerEdits::sort (next.markers);
    engine.session.apply (std::move (next), "Add " + m.name);
}

bool MultitrackView::addRegionFromSelectedClips()
{
    const auto ids = getSelectedClips();
    auto next = *engine.session.getState();

    if (ids.empty())
        return false;

    auto start = std::numeric_limits<torq::int64>::max();
    torq::int64 end = 0;
    torq::String name;

    for (auto id : ids)
    {
        const auto where = next.findClip (id);
        const auto& c = next.tracks[(size_t) where->first].clips[(size_t) where->second];
        start = torq::jmin (start, c.position);
        end = torq::jmax (end, c.getEnd());
        name = c.name;
    }

    Marker m { start, end - start, ids.size() == 1 && name.isNotEmpty() ? name : MarkerEdits::nextName (next.markers, true) };
    next.markers.push_back (m);
    MarkerEdits::sort (next.markers);
    engine.session.apply (std::move (next), "Add " + m.name);
    return true;
}

void MultitrackView::addMarkerAt (torq::int64 frame)
{
    auto next = *engine.session.getState();
    Marker m;
    m.start = torq::jmax ((torq::int64) 0, frame);
    m.name = MarkerEdits::nextName (next.markers, false);
    next.markers.push_back (m);
    MarkerEdits::sort (next.markers);
    engine.session.apply (std::move (next), "Add " + m.name);
}

bool MultitrackView::goToMarker (bool forwards)
{
    const auto target = MarkerEdits::nextStop (engine.session.getState()->markers, cursor, forwards);

    if (target)
        setCursor (*target);

    return target.has_value();
}

bool MultitrackView::selectBetweenMarkers()
{
    const auto& s = *engine.session.getState();
    const auto span = MarkerEdits::spanAround (s.markers, cursor, s.getLength());

    if (span)
        setTimeSelection (*span);

    return span.has_value();
}

int MultitrackView::addMarkersAtIntervals (torq::int64 step)
{
    auto next = *engine.session.getState();
    const auto range = timeSelection.isEmpty() ? torq::Range<torq::int64> (0, next.getLength()) : timeSelection;
    const auto added = MarkerEdits::addAtIntervals (next.markers, range, step);

    if (added > 0)
        engine.session.apply (std::move (next), "Add " + torq::String (added) + (added == 1 ? " Marker" : " Markers"));

    return added;
}

bool MultitrackView::renameMarkersInSequence (const torq::String& base)
{
    auto next = *engine.session.getState();

    if (! MarkerEdits::renameInSequence (next.markers, base) || next.markers == engine.session.getState()->markers)
        return false;

    engine.session.apply (std::move (next), "Rename Markers");
    return true;
}

int MultitrackView::regionsFromMarkers()
{
    auto next = *engine.session.getState();
    const auto turned = MarkerEdits::regionsFromPoints (next.markers, next.getLength());

    if (turned > 0)
        engine.session.apply (std::move (next), "Regions from Markers");

    return turned;
}

bool MultitrackView::selectAdjacentRegion (bool forwards)
{
    const auto from = timeSelection.isEmpty() ? cursor : timeSelection.getStart();
    const auto region = MarkerEdits::adjacentRegion (engine.session.getState()->markers, from, forwards);

    if (! region)
        return false;

    setTimeSelection (*region);
    showFrame (region->getStart());
    return true;
}

bool MultitrackView::selectRegionAtCursor()
{
    const auto region = MarkerEdits::regionAt (engine.session.getState()->markers, cursor);

    if (region)
        setTimeSelection (*region);

    return region.has_value();
}

void MultitrackView::renameMarker (int index)
{
    const auto& markers = engine.session.getState()->markers;

    if (! torq::isPositiveAndBelow (index, (int) markers.size()))
        return;

    const auto old = markers[(size_t) index];
    auto* box = new torq::AlertWindow ("Rename", {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("name", old.name);
    box->addButton ("Rename", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, old] (int result)
    {
        const auto name = box->getTextEditorContents ("name").trim();

        if (result != 1 || name.isEmpty() || name == old.name)
            return;

        // Found again by value: the markers may have changed while the box was open.
        auto next = *engine.session.getState();

        if (auto it = std::find (next.markers.begin(), next.markers.end(), old); it != next.markers.end())
        {
            it->name = name;
            engine.session.apply (std::move (next), "Rename " + old.name);
        }
    }), true);
}

bool MultitrackView::setMarkerColour (const Marker& marker, int colour)
{
    // Found again by value: the markers may have changed while the menu was open.
    auto next = *engine.session.getState();
    const auto it = std::find (next.markers.begin(), next.markers.end(), marker);
    colour = torq::isPositiveAndBelow (colour, (int) TrackColours::palette.size()) ? colour : -1;

    if (it == next.markers.end() || it->colour == colour)
        return false;

    it->colour = colour;
    engine.session.apply (std::move (next), "Colour " + marker.name);
    return true;
}

void MultitrackView::askForTrackNote (torq::uint32 trackId)
{
    const auto* track = shown().findTrack (trackId);

    if (track == nullptr)
        return;

    auto* box = new torq::AlertWindow ("Note for " + track->name, {}, torq::MessageBoxIconType::NoIcon, this);
    box->addTextEditor ("note", track->note);
    box->addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
    box->addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));

    box->enterModalState (true, torq::ModalCallbackFunction::create ([this, box, trackId] (int result)
    {
        if (result == 1)
            setTrackNote (trackId, box->getTextEditorContents ("note"));
    }), true);
}

void MultitrackView::setTrackNote (torq::uint32 trackId, const torq::String& note)
{
    const auto* track = engine.session.getState()->findTrack (trackId);

    if (track != nullptr && track->note != note.trim())
        editTrack (trackId, "Track Note", false, [text = note.trim()] (SessionTrack& t) { t.note = text; });
}

void MultitrackView::showMarkerMenu (int index)
{
    const auto old = engine.session.getState()->markers[(size_t) index];
    torq::PopupMenu menu;
    menu.addItem ("Rename...", [this, index] { renameMarker (index); });

    torq::PopupMenu colours;
    colours.addItem ("Default", true, old.colour < 0, [this, old] { setMarkerColour (old, -1); });

    for (int c = 0; c < (int) TrackColours::palette.size(); ++c)
    {
        torq::PopupMenu::Item item (TrackColours::palette[(size_t) c].name);
        item.setTicked (old.colour == c);
        item.setColour (torq::Colour (TrackColours::palette[(size_t) c].argb));
        item.setAction ([this, old, c] { setMarkerColour (old, c); });
        colours.addItem (std::move (item));
    }

    menu.addSubMenu ("Colour", colours);
    menu.addItem ("Delete " + old.name, [this, old]
    {
        // Found again by value: the markers may have changed while the menu was open.
        const auto& markers = engine.session.getState()->markers;

        if (auto it = std::find (markers.begin(), markers.end(), old); it != markers.end())
            deleteMarker ((int) std::distance (markers.begin(), it));
    });
    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

//==============================================================================
void MultitrackView::setCursor (torq::int64 frame)
{
    cursor = torq::jmax ((torq::int64) 0, frame);

    // Automated controls show their envelope's value at the cursor.
    if (std::any_of (headers.begin(), headers.end(), [this] (auto& h)
                     {
                         const auto* t = shown().findTrack (h->trackId);
                         return t != nullptr && (! t->volumeEnvelope.isEmpty() || ! t->panEnvelope.isEmpty());
                     }))
        rebuildHeaders();

    repaint();
}

void MultitrackView::setTimeSelection (torq::Range<torq::int64> range)
{
    timeSelection = range.getStart() < 0 ? range.movedToStartAt (0) : range;
    repaint();

    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

std::vector<torq::uint32> MultitrackView::getArmedTracks() const
{
    std::vector<torq::uint32> ids;

    for (auto& t : shown().tracks)
        if (armed.count (t.id) > 0)
            ids.push_back (t.id);

    return ids;
}

bool MultitrackView::isArmed (torq::uint32 trackId) const
{
    return armed.count (trackId) > 0;
}

void MultitrackView::setArmed (torq::uint32 trackId, bool on)
{
    const auto* t = shown().findTrack (trackId);

    if (on && t != nullptr && ! t->isBus)
        armed.insert (trackId);
    else
        armed.erase (trackId);

    rebuildHeaders();
    repaint();
}

void MultitrackView::setTrackInput (torq::uint32 trackId, TrackInput input)
{
    editTrack (trackId, "Track Input", false, [input] (SessionTrack& t) { t.input = input.isDefault() ? TrackInput() : input; });
}

void MultitrackView::showInputMenu (torq::uint32 trackId, torq::Component& target)
{
    const auto* t = shown().findTrack (trackId);

    if (t == nullptr)
        return;

    constexpr int stereoBase = 1000, monoBase = 2000;
    const auto names = engine.getDeviceInputChannelNames();
    const auto current = t->input;
    torq::PopupMenu menu;
    menu.addItem (1, "Recording Input (chosen at the bottom of the window)", true, current.isDefault());
    menu.addSeparator();

    for (int ch = 0; ch + 1 < names.size(); ch += 2)
        menu.addItem (stereoBase + ch, names[ch] + " / " + names[ch + 1], true, current == TrackInput { ch, 2 });

    menu.addSeparator();

    for (int ch = 0; ch < names.size(); ++ch)
        menu.addItem (monoBase + ch, names[ch] + " (mono)", true, current == TrackInput { ch, 1 });

    if (names.isEmpty())
        menu.addItem (-1, "No inputs on this device", false, false);

    menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (target),
        [this, trackId, safe = torq::Component::SafePointer<MultitrackView> (this)] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;

            setTrackInput (trackId, result >= monoBase ? TrackInput { result - monoBase, 1 }
                                    : result >= stereoBase ? TrackInput { result - stereoBase, 2 } : TrackInput());
        });
}

void MultitrackView::showRecording (torq::Range<torq::int64> range)
{
    if (range != recording)
    {
        recording = range;
        repaint();
    }
}

int MultitrackView::getSelectedTrack() const
{
    const auto& tracks = shown().tracks;

    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].id == selectedTrackId)
            return (int) i;

    return -1;
}

void MultitrackView::selectTrack (int track, bool preserveClipSelection)
{
    const auto& tracks = shown().tracks;
    const auto prevTrackId = selectedTrackId;
    selectedTrackId = torq::isPositiveAndBelow (track, (int) tracks.size()) ? tracks[(size_t) track].id : 0;

    if (! preserveClipSelection && selectedTrackId != prevTrackId && selectedTrackId != 0 && torq::isPositiveAndBelow (track, (int) tracks.size()))
    {
        const auto& chosen = tracks[(size_t) track];
        const auto where = selectedNoteClip != 0 ? shown().findNoteClip (selectedNoteClip) : std::nullopt;
        const bool clipBelongsToChosen = where.has_value() && tracks[(size_t) where->first].id == selectedTrackId;

        if (! clipBelongsToChosen)
        {
            torq::uint32 nextNoteClip = 0;
            if (chosen.isInstrument && ! chosen.noteClips.empty())
            {
                nextNoteClip = chosen.noteClips.front().id;
                for (const auto& c : chosen.noteClips)
                    if (cursor >= c.position && cursor < c.getEnd())
                    {
                        nextNoteClip = c.id;
                        break;
                    }
            }
            selectedNoteClips.clear();
            selectedNoteClip = nextNoteClip;
            if (nextNoteClip != 0)
            {
                selectedNoteClips.insert (nextNoteClip);
                lastPickedNotes = true;
            }
        }
    }

    rebuildHeaders();
    repaint();

    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

void MultitrackView::selectTrackWithId (torq::uint32 trackId)
{
    const auto& tracks = shown().tracks;

    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].id == trackId)
            selectTrack ((int) i);
}

void MultitrackView::setTrackMute (torq::uint32 trackId, bool mute)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackMute (next, trackId, mute))
        engine.session.apply (std::move (next), mute ? "Mute" : "Unmute", false);
}

void MultitrackView::setTrackSolo (torq::uint32 trackId, bool solo, bool exclusive)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackSolo (next, trackId, solo, exclusive))
        engine.session.apply (std::move (next), solo ? "Solo" : "Unsolo", false);
}

void MultitrackView::editTrack (torq::uint32 trackId, const torq::String& description, bool merge,
                                const std::function<void (SessionTrack&)>& change)
{
    auto next = *engine.session.getState();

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

    engine.session.apply (std::move (next), description, merge);
}

std::vector<torq::uint32> MultitrackView::getSelectedClips() const
{
    std::vector<torq::uint32> ids;

    for (auto& t : shown().tracks)
        for (auto& c : t.clips)
            if (isClipSelected (c.id))
                ids.push_back (c.id);

    return ids;
}

std::vector<torq::uint32> MultitrackView::getSelectedNoteClips() const
{
    std::vector<torq::uint32> ids;

    for (auto& t : shown().tracks)
        for (auto& c : t.noteClips)
            if (isNoteClipSelected (c.id))
                ids.push_back (c.id);

    return ids;
}

void MultitrackView::selectNoteClip (torq::uint32 clipId, bool adding)
{
    selectedPoints.reset();   // clips and points aren't selected together, so Delete has one meaning

    if (! adding)
    {
        // One note clip alone (or none, leaving any audio clips selected).
        if (clipId != 0)
        {
            selectedClips.clear();
            selectedClip = 0;
        }

        selectedNoteClips.clear();
        selectedNoteClip = clipId;
    }
    else if (selectedNoteClips.count (clipId) > 0)
    {
        selectedNoteClips.erase (clipId);

        if (selectedNoteClip == clipId)
            selectedNoteClip = selectedNoteClips.empty() ? 0 : *selectedNoteClips.begin();

        repaint();
        return;
    }
    else
    {
        selectedNoteClip = clipId;
    }

    if (clipId != 0)
    {
        selectedNoteClips.insert (clipId);
        lastPickedNotes = true;
    }

    repaint();
}

void MultitrackView::addTrigger (torq::uint32 trackId)
{
    auto next = *engine.session.getState();
    NoteClip hit;
    hit.name = "Hit";
    hit.position = cursor;
    hit.length = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (0.1 * next.sampleRate));
    hit.notes = { { 60, 0, hit.length, 1.0f } };

    if (const auto id = SessionEdits::addNoteClip (next, trackId, std::move (hit)); id != 0)
    {
        engine.session.apply (std::move (next), "Add Trigger");
        selectNoteClip (id);
    }
}

void MultitrackView::showNoteClipMenu (torq::uint32 clipId)
{
    const auto where = shown().findNoteClip (clipId);

    if (! where.has_value())
        return;

    const auto& clip = shown().tracks[(size_t) where->first].noteClips[(size_t) where->second];
    const auto trackId = shown().tracks[(size_t) where->first].id;
    const torq::Component::SafePointer<MultitrackView> safe (this);
    torq::PopupMenu menu;

    if (clip.isPattern())
    {
        const auto patId = clip.patternId;
        menu.addItem ("Open in Pattern Editor", onOpenPattern != nullptr, false,
                      [safe, patId] { if (safe != nullptr && safe->onOpenPattern != nullptr) safe->onOpenPattern (patId); });
        menu.addItem ("Save Pattern to Pattern Library...", onSavePatternToLibrary != nullptr, false,
                      [safe, patId] { if (safe != nullptr && safe->onSavePatternToLibrary != nullptr) safe->onSavePatternToLibrary (patId); });
        menu.addItem ("Loop This Pattern", true, false, [safe, pos = clip.position, end = clip.getEnd()]
        {
            if (safe != nullptr)
                safe->setLoopRange ({ pos, end }, true);
        });
        menu.addItem ("Make Unique", true, false, [safe, clipId]
        {
            if (safe == nullptr)
                return;

            torq::uint32 newPatId = 0;
            auto next = *safe->engine.session.getState();
            if ((newPatId = SessionEdits::makePatternClipUnique (next, clipId)) != 0)
            {
                safe->engine.session.apply (std::move (next), "Make Pattern Clip Unique");
                if (safe->onOpenPattern != nullptr)
                    safe->onOpenPattern (newPatId);
            }
        });

        // Count selected linked pattern clips for Merge Selected Pattern Clips
        std::vector<torq::uint32> selectedPatClips;
        if (isNoteClipSelected (clipId))
        {
            for (auto cid : selectedNoteClips)
                if (const auto w = shown().findNoteClip (cid); w.has_value()
                    && shown().tracks[(size_t) w->first].noteClips[(size_t) w->second].isPattern())
                    selectedPatClips.push_back (cid);
        }
        const auto nextPatId = [&] () -> torq::uint32
        {
            const auto candidate = nextNoteClip (clipId);
            if (candidate == 0)
                return 0;
            if (const auto w = shown().findNoteClip (candidate); w.has_value()
                && shown().tracks[(size_t) w->first].noteClips[(size_t) w->second].isPattern())
                return candidate;
            return 0;
        }();

        if (selectedPatClips.size() >= 2)
        {
            menu.addItem ("Merge Selected Pattern Clips (" + torq::String ((int) selectedPatClips.size()) + ")", true, false,
                          [safe, ids = std::move (selectedPatClips)]
            {
                if (safe == nullptr)
                    return;

                auto next = *safe->engine.session.getState();
                const auto [newPat, newClip] = SessionEdits::mergePatternClips (next, ids);
                if (newPat != 0 && newClip != 0)
                {
                    safe->engine.session.apply (std::move (next), "Merge Pattern Clips");
                    safe->selectNoteClip (newClip, false);
                }
            });
        }
        else
        {
            menu.addItem ("Merge with Next Pattern Clip", nextPatId != 0, false, [safe, clipId, nextPatId]
            {
                if (safe == nullptr || nextPatId == 0)
                    return;

                auto next = *safe->engine.session.getState();
                const auto [newPat, newClip] = SessionEdits::mergePatternClips (next, { clipId, nextPatId });
                if (newPat != 0 && newClip != 0)
                {
                    safe->engine.session.apply (std::move (next), "Merge Pattern Clips");
                    safe->selectNoteClip (newClip, false);
                }
            });
        }

        menu.addItem ("Split Pattern by Channel", true, false, [safe, patId]
        {
            if (safe == nullptr)
                return;

            auto next = *safe->engine.session.getState();
            if (! SessionEdits::splitPatternByChannel (next, patId, true).empty())
                safe->engine.session.apply (std::move (next), "Split Pattern by Channel");
        });
        menu.addItem ("Unlink to Independent MIDI Clip", true, false, [safe, clipId]
        {
            if (safe == nullptr)
                return;

            auto next = *safe->engine.session.getState();
            if (SessionEdits::unlinkPatternClip (next, clipId))
                safe->engine.session.apply (std::move (next), "Unlink Pattern Clip");
        });
        menu.addItem ("Quick Render as Audio Clip", onQuickRenderPatternClip != nullptr, false,
                      [safe, clipId] { if (safe != nullptr && safe->onQuickRenderPatternClip != nullptr) safe->onQuickRenderPatternClip (clipId); });
        menu.addSeparator();
    }
    else
    {
        menu.addItem ("Piano Roll", onOpenNotes != nullptr, false, [safe, clipId] { if (safe != nullptr && safe->onOpenNotes != nullptr) safe->onOpenNotes (clipId); });
        menu.addItem ("Score / Notation", onOpenScore != nullptr, false, [safe, clipId] { if (safe != nullptr && safe->onOpenScore != nullptr) safe->onOpenScore (clipId); });
        menu.addItem ("Edit Notes...", onEditNotes != nullptr, false, [safe, trackId, clipId] { if (safe != nullptr && safe->onEditNotes != nullptr) safe->onEditNotes (trackId, clipId); });
        menu.addItem ("Merge with Next", nextNoteClip (clipId) != 0, false, [safe, clipId] { if (safe != nullptr) safe->mergeWithNext (clipId); });
        menu.addItem ("Add to Sequence Library...", onAddToSequenceLibrary != nullptr, false,
                      [safe, clipId] { if (safe != nullptr && safe->onAddToSequenceLibrary != nullptr) safe->onAddToSequenceLibrary (clipId); });
        menu.addItem ("Convert to Pattern", true, false, [safe, clipId]
        {
            if (safe == nullptr)
                return;

            std::vector<torq::uint32> ids;
            if (safe->isNoteClipSelected (clipId) && safe->selectedNoteClips.size() > 1)
                ids.assign (safe->selectedNoteClips.begin(), safe->selectedNoteClips.end());
            else
                ids.push_back (clipId);

            auto next = *safe->engine.session.getState();
            const auto [patId, placedId] = SessionEdits::convertNoteClipsToPattern (next, ids);
            if (patId != 0 && placedId != 0)
            {
                safe->engine.session.apply (std::move (next), ids.size() > 1 ? "Convert Clips to Pattern" : "Convert Clip to Pattern");
                safe->selectNoteClip (placedId, false);
                if (safe->onOpenPattern != nullptr)
                    safe->onOpenPattern (patId);
            }
        });
    }
    menu.addItem ("Mute", true, clip.muted, [safe, clipId, muted = clip.muted]
    {
        if (safe == nullptr)
            return;

        auto next = *safe->engine.session.getState();

        if (SessionEdits::setNoteClipMuted (next, clipId, ! muted))
            safe->engine.session.apply (std::move (next), muted ? "Unmute Notes" : "Mute Notes");
    });
    menu.addSeparator();
    menu.addItem ("Remove", [safe, clipId]
    {
        if (safe == nullptr)
            return;

        auto next = *safe->engine.session.getState();

        if (SessionEdits::removeNoteClip (next, clipId))
        {
            safe->selectNoteClip (0);
            safe->engine.session.apply (std::move (next), "Remove Notes");
        }
    });
    menu.showMenuAsync (torq::PopupMenu::Options().withMousePosition());
}

void MultitrackView::gatherDragGroups (torq::uint32 exceptClip, torq::uint32 exceptNoteClip)
{
    dragGroup.clear();
    dragNoteGroup.clear();

    for (auto id : selectedClips)
        if (const auto where = shown().findClip (id); id != exceptClip && where.has_value())
            dragGroup.push_back (shown().tracks[(size_t) where->first].clips[(size_t) where->second]);

    for (auto id : selectedNoteClips)
        if (const auto where = shown().findNoteClip (id); id != exceptNoteClip && where.has_value())
            dragNoteGroup.push_back (shown().tracks[(size_t) where->first].noteClips[(size_t) where->second]);
}

void MultitrackView::selectClip (torq::uint32 clipId, bool adding)
{
    selectedPoints.reset();

    // A clip in a group brings the rest of its group with it, into the selection or out of it.
    const auto group = SessionEdits::clipGroup (shown(), clipId);

    if (clipId != 0)
        lastPickedNotes = false;

    if (! adding)
    {
        // One clip alone (or none, leaving any note clips selected).
        selectedClips.clear();
        selectedClip = clipId;

        if (clipId != 0)
        {
            selectedNoteClips.clear();
            selectedNoteClip = 0;
        }
    }
    else if (selectedClips.count (clipId) > 0)
    {
        selectedClips.erase (clipId);

        for (auto id : group)
            selectedClips.erase (id);

        if (selectedClip == clipId)
            selectedClip = selectedClips.empty() ? 0 : *selectedClips.begin();

        repaint();
        return;
    }
    else
    {
        selectedClip = clipId;
    }

    if (clipId != 0)
        selectedClips.insert (clipId);

    selectedClips.insert (group.begin(), group.end());
    repaint();
}

bool MultitrackView::canGroupSelectedClips() const
{
    // Two or more, unless they already make up exactly one group.
    const auto ids = getSelectedClips();

    if (ids.size() < 2)
        return false;

    const auto group = SessionEdits::clipGroup (shown(), ids.front());
    return std::set<torq::uint32> (group.begin(), group.end()) != std::set<torq::uint32> (ids.begin(), ids.end())
        || ! areSelectedClipsGrouped();
}

bool MultitrackView::areSelectedClipsGrouped() const
{
    const auto& s = shown();

    for (auto id : getSelectedClips())
        if (const auto where = s.findClip (id); where.has_value() && s.tracks[(size_t) where->first].clips[(size_t) where->second].groupId != 0)
            return true;

    return false;
}

void MultitrackView::groupSelectedClips()
{
    auto next = *engine.session.getState();

    if (canGroupSelectedClips() && SessionEdits::groupClips (next, getSelectedClips()) != 0)
        engine.session.apply (std::move (next), "Group Clips");
}

void MultitrackView::ungroupSelectedClips()
{
    auto next = *engine.session.getState();

    if (SessionEdits::ungroupClips (next, getSelectedClips()))
        engine.session.apply (std::move (next), "Ungroup Clips");
}

void MultitrackView::selectAllClips()
{
    selectClipsWhere ([] (const SessionTrack&, const SessionClip&) { return true; }, [] (const SessionTrack&, const NoteClip&) { return true; });
}

bool MultitrackView::selectClipsOnTrack()
{
    const auto* track = engine.session.getState()->findTrack (selectedTrackId);

    if (track == nullptr)
        return false;

    selectClipsWhere ([id = track->id] (const SessionTrack& t, const SessionClip&) { return t.id == id; },
                      [id = track->id] (const SessionTrack& t, const NoteClip&) { return t.id == id; });
    return true;
}

void MultitrackView::selectClipsAfterCursor()
{
    selectClipsWhere ([from = cursor] (const SessionTrack&, const SessionClip& c) { return c.position >= from; },
                      [from = cursor] (const SessionTrack&, const NoteClip& c) { return c.position >= from; });
}

bool MultitrackView::selectClipsInRange()
{
    if (timeSelection.isEmpty())
        return false;

    selectClipsWhere ([range = timeSelection] (const SessionTrack&, const SessionClip& c)
                      { return c.position < range.getEnd() && c.getEnd() > range.getStart(); },
                      [range = timeSelection] (const SessionTrack&, const NoteClip& c)
                      { return c.position < range.getEnd() && c.getEnd() > range.getStart(); });
    return true;
}

bool MultitrackView::selectClipsInRegion()
{
    const auto region = MarkerEdits::regionAt (engine.session.getState()->markers, cursor);

    if (! region)
        return false;

    setTimeSelection (*region);
    return selectClipsInRange();
}

void MultitrackView::selectClipsWhere (const std::function<bool (const SessionTrack&, const SessionClip&)>& wanted,
                                       const std::function<bool (const SessionTrack&, const NoteClip&)>& wantedNotes)
{
    // Never clips on hidden or folded-away tracks, which can't be seen.
    selectedClips.clear();
    selectedNoteClips.clear();
    const auto& s = *engine.session.getState();

    for (auto& t : s.tracks)
    {
        if (! s.isShown (t))
            continue;

        for (auto& c : t.clips)
            if (wanted (t, c))
                selectedClips.insert (c.id);

        for (auto& c : t.noteClips)
            if (wantedNotes (t, c))
                selectedNoteClips.insert (c.id);
    }

    if (! isClipSelected (selectedClip))
        selectedClip = selectedClips.empty() ? 0 : *selectedClips.begin();

    if (! isNoteClipSelected (selectedNoteClip))
        selectedNoteClip = selectedNoteClips.empty() ? 0 : *selectedNoteClips.begin();

    repaint();

    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

void MultitrackView::deleteSelectedClip()
{
    // Every selected clip of either kind goes (locked audio clips stay), the time they leave
    // closed up as the ripple setting has it.
    auto next = *engine.session.getState();
    std::vector<SessionEdits::RemovedSpan> spans;
    auto removed = 0, notesRemoved = 0;

    for (auto id : getSelectedClips())
        removed += removeClipKeepingSpan (next, id, spans) ? 1 : 0;

    for (auto id : getSelectedNoteClips())
        notesRemoved += removeNoteClipKeepingSpan (next, id, spans) ? 1 : 0;

    if (removed + notesRemoved == 0)
        return;

    SessionEdits::rippleRemoved (next, spans, ripple);
    selectClip (0, false);
    selectNoteClip (0);
    engine.session.apply (std::move (next), removed + notesRemoved > 1 ? "Delete " + torq::String (removed + notesRemoved) + " Clips"
                                            : removed == 1 ? torq::String ("Delete Clip") : torq::String ("Remove Notes"));
}

void MultitrackView::selectPoint (PointSelection line, const AutomationPoint& point, bool adding)
{
    if (adding && selectedPoints.has_value() && selectedPoints->isOn (line.trackId, line.parameter, line.clipId))
    {
        auto& points = selectedPoints->points;

        if (const auto found = std::find (points.begin(), points.end(), point); found != points.end())
            points.erase (found);
        else
            points.push_back (point);

        repaint();
        return;
    }

    selectClip (0, false);
    selectNoteClip (0);
    line.points = { point };
    selectedPoints = std::move (line);
    repaint();
}

bool MultitrackView::isPointSelected (torq::uint32 trackId, const AutomationTarget& parameter, torq::uint32 clipId,
                                      const AutomationPoint& point) const
{
    return ! hasSelectedClip() && selectedPoints.has_value() && selectedPoints->isOn (trackId, parameter, clipId)
        && selectedPoints->contains (point);
}

bool MultitrackView::hasSelectedPoints() const
{
    // Selecting clips, by any means, drops the points: Delete then means the clips.
    if (! selectedPoints.has_value() || selectedPoints->points.empty() || hasSelectedClip())
        return false;

    // Only points on a line that is showing: Delete never removes what can't be seen.
    if (selectedPoints->clipId != 0)
        return showClipGain && state->findClip (selectedPoints->clipId).has_value();

    const auto parameter = getShownEnvelope (selectedPoints->trackId);
    return parameter.has_value() && *parameter == selectedPoints->parameter;
}

int MultitrackView::getNumSelectedPoints() const
{
    return hasSelectedPoints() ? (int) selectedPoints->points.size() : 0;
}

bool MultitrackView::deleteSelectedPoints()
{
    if (! hasSelectedPoints())
        return false;

    const auto selection = *std::exchange (selectedPoints, std::nullopt);
    auto next = *engine.session.getState();
    const auto where = selection.clipId != 0 ? next.findClip (selection.clipId) : std::nullopt;
    const auto* track = next.findTrack (selection.trackId);
    auto envelope = where.has_value() ? next.tracks[(size_t) where->first].clips[(size_t) where->second].gainEnvelope
                  : track != nullptr ? track->envelope (selection.parameter) : Envelope();
    auto removed = 0;

    for (auto i = (int) envelope.points.size(); --i >= 0;)
        if (selection.contains (envelope.points[(size_t) i]))
        {
            envelope.remove (i);
            ++removed;
        }

    repaint();

    if (removed == 0)
        return false;

    const auto what = torq::String (selection.clipId != 0 ? "Clip Gain Point" : "Envelope Point");
    const auto description = removed == 1 ? "Delete " + what : "Delete " + torq::String (removed) + " " + what + "s";

    if (selection.clipId != 0)
        SessionEdits::setClipGainEnvelope (next, selection.clipId, std::move (envelope));
    else
        SessionEdits::setEnvelope (next, selection.trackId, selection.parameter, std::move (envelope));

    engine.session.apply (std::move (next), description);
    return true;
}

bool MultitrackView::removeClipKeepingSpan (SessionState& s, torq::uint32 id, std::vector<SessionEdits::RemovedSpan>& spans)
{
    const auto where = s.findClip (id);

    if (! where.has_value())
        return false;

    const auto& c = s.tracks[(size_t) where->first].clips[(size_t) where->second];
    const SessionEdits::RemovedSpan span { where->first, c.position, c.getEnd() };

    if (! SessionEdits::removeClip (s, id))
        return false;

    spans.push_back (span);
    return true;
}

bool MultitrackView::removeNoteClipKeepingSpan (SessionState& s, torq::uint32 id, std::vector<SessionEdits::RemovedSpan>& spans)
{
    const auto where = s.findNoteClip (id);

    if (! where.has_value())
        return false;

    const auto& c = s.tracks[(size_t) where->first].noteClips[(size_t) where->second];
    const SessionEdits::RemovedSpan span { where->first, c.position, c.getEnd() };

    if (! SessionEdits::removeNoteClip (s, id))
        return false;

    spans.push_back (span);
    return true;
}

bool MultitrackView::copySelectedClip()
{
    // Every selected clip of either kind, each with its track counted from the topmost copied.
    const auto current = engine.session.getState();
    std::vector<std::pair<int, SessionClip>> copied;
    std::vector<std::pair<int, NoteClip>> copiedNotes;
    auto topmost = std::numeric_limits<int>::max();

    for (auto id : getSelectedClips())
    {
        const auto where = current->findClip (id);
        copied.emplace_back (where->first, current->tracks[(size_t) where->first].clips[(size_t) where->second]);
        topmost = torq::jmin (topmost, where->first);
    }

    for (auto id : getSelectedNoteClips())
    {
        const auto where = current->findNoteClip (id);
        copiedNotes.emplace_back (where->first, current->tracks[(size_t) where->first].noteClips[(size_t) where->second]);
        topmost = torq::jmin (topmost, where->first);
    }

    if (copied.empty() && copiedNotes.empty())
        return false;

    for (auto& [track, clip] : copied)
        track -= topmost;

    for (auto& [track, clip] : copiedNotes)
        track -= topmost;

    copiedClips = std::move (copied);
    copiedNoteClips = std::move (copiedNotes);
    copiedRate = current->sampleRate;
    return true;
}

bool MultitrackView::cutSelectedClip()
{
    if (! copySelectedClip())
        return false;

    // Locked clips are copied but stay where they are.
    auto next = *engine.session.getState();
    std::vector<SessionEdits::RemovedSpan> spans;
    auto removed = 0, notesRemoved = 0;

    for (auto& copied : copiedClips)
        removed += removeClipKeepingSpan (next, copied.second.id, spans) ? 1 : 0;

    for (auto& copied : copiedNoteClips)
        notesRemoved += removeNoteClipKeepingSpan (next, copied.second.id, spans) ? 1 : 0;

    if (removed + notesRemoved > 0)
    {
        SessionEdits::rippleRemoved (next, spans, ripple);
        selectClip (0, false);
        selectNoteClip (0);
        engine.session.apply (std::move (next), removed + notesRemoved > 1 ? "Cut " + torq::String (removed + notesRemoved) + " Clips"
                                                : removed == 1 ? torq::String ("Cut Clip") : torq::String ("Cut Notes"));
    }

    return true;
}

bool MultitrackView::canPaste() const
{
    return (! copiedClips.empty() || ! copiedNoteClips.empty()) && torq::exactlyEqual (copiedRate, engine.session.getState()->sampleRate);
}

namespace
{
    /** Places clips, keeping their places relative to each other: each moves by shift in time,
        onto the track firstTrack plus its own offset, or onto new tracks past the last (clips in
        the order of their offsets). Returns the new ids. */
    std::vector<torq::uint32> placeClips (SessionState& s, const std::vector<std::pair<int, SessionClip>>& clips,
                                          int firstTrack, torq::int64 shift)
    {
        std::vector<torq::uint32> ids;

        for (auto& [offset, clip] : clips)
        {
            // Past the last track (or onto a bus), placeClip makes a new one.
            ids.push_back (SessionEdits::placeClip (s, firstTrack + offset, clip, clip.position + shift));
        }

        return ids;
    }
}

void MultitrackView::pasteClip()
{
    if (! canPaste())
        return;

    // Everything copied goes from the cursor, the earliest clip of either kind at it, each on the
    // selected track plus its own offset; note clips whose track takes no notes go on a new
    // instrument track (one for each offset), as a note clip alone does without a selected track.
    auto earliest = std::numeric_limits<torq::int64>::max();

    for (auto& c : copiedClips)
        earliest = torq::jmin (earliest, c.second.position);

    for (auto& c : copiedNoteClips)
        earliest = torq::jmin (earliest, c.second.position);

    auto next = *engine.session.getState();
    auto firstTrack = getSelectedTrack();

    if (torq::isPositiveAndBelow (firstTrack, (int) next.tracks.size()) && next.tracks[(size_t) firstTrack].isBus)
        firstTrack = -1;

    // Without a selected track all of them go below the last, still a track apart.
    if (firstTrack < 0)
        firstTrack = (int) next.tracks.size();

    const auto shift = cursor - earliest;
    const auto ids = placeClips (next, copiedClips, firstTrack, shift);
    std::vector<torq::uint32> noteIds;
    std::map<int, int> noteTracks;   // by offset: the track its note clips went on

    for (auto& [offset, clip] : copiedNoteClips)
    {
        if (clip.isPattern())
        {
            const auto target = firstTrack + offset;
            if (const auto id = SessionEdits::placePattern (next, clip.patternId, target, clip.position + shift); id != 0)
            {
                if (const auto w = next.findNoteClip (id))
                {
                    auto& pasted = next.tracks[(size_t) w->first].noteClips[(size_t) w->second];
                    pasted.length = clip.length;
                    pasted.offset = clip.offset;
                    pasted.loopLength = clip.loopLength;
                    pasted.muted = clip.muted;
                }
                noteIds.push_back (id);
            }
            continue;
        }

        auto found = noteTracks.find (offset);

        if (found == noteTracks.end())
        {
            const auto target = firstTrack + offset;

            if (target >= (int) next.tracks.size() || ! next.tracks[(size_t) target].takesNoteClips())
                next.addInstrumentTrack();

            found = noteTracks.emplace (offset, target < (int) next.tracks.size() && next.tracks[(size_t) target].takesNoteClips()
                                                    ? target : (int) next.tracks.size() - 1).first;
        }

        noteIds.push_back (SessionEdits::placeNoteClip (next, found->second, clip, clip.position + shift));
    }

    auto end = cursor;

    for (auto id : ids)
    {
        const auto where = next.findClip (id);
        end = torq::jmax (end, next.tracks[(size_t) where->first].clips[(size_t) where->second].getEnd());
    }

    for (auto id : noteIds)
    {
        const auto where = next.findNoteClip (id);
        end = torq::jmax (end, next.tracks[(size_t) where->first].noteClips[(size_t) where->second].getEnd());
    }

    selectedClips = { ids.begin(), ids.end() };
    selectedClip = ids.empty() ? 0 : ids.front();
    selectedNoteClips = { noteIds.begin(), noteIds.end() };
    selectedNoteClip = noteIds.empty() ? 0 : noteIds.front();
    const auto first = ! ids.empty() ? next.findClip (ids.front())->first : next.findNoteClip (noteIds.front())->first;
    selectedTrackId = next.tracks[(size_t) first].id;
    const auto count = (int) (ids.size() + noteIds.size());
    engine.session.apply (std::move (next), count > 1 ? "Paste " + torq::String (count) + " Clips"
                                            : ids.size() == 1 ? torq::String ("Paste Clip") : torq::String ("Paste Notes"));
    setCursor (end);
}

bool MultitrackView::repeatSelectedClip()
{
    auto next = *engine.session.getState();
    const auto copies = SessionEdits::repeatClip (next, selectedClip, timeSelection.getEnd());

    if (copies == 0)
        return false;

    engine.session.apply (std::move (next), "Repeat Clip (" + torq::String (copies) + (copies == 1 ? " copy)" : " copies)"));
    return true;
}

void MultitrackView::duplicateSelectedClip()
{
    // The copies go right after the selection's end, each on its own track.
    auto next = *engine.session.getState();
    std::vector<std::pair<int, SessionClip>> clips;
    std::vector<std::pair<int, NoteClip>> noteClips;
    torq::int64 start = std::numeric_limits<torq::int64>::max(), end = 0;

    for (auto id : getSelectedClips())
    {
        const auto where = next.findClip (id);
        const auto& c = next.tracks[(size_t) where->first].clips[(size_t) where->second];
        clips.emplace_back (where->first, c);
        start = torq::jmin (start, c.position);
        end = torq::jmax (end, c.getEnd());
    }

    for (auto id : getSelectedNoteClips())
    {
        const auto where = next.findNoteClip (id);
        const auto& c = next.tracks[(size_t) where->first].noteClips[(size_t) where->second];
        noteClips.emplace_back (where->first, c);
        start = torq::jmin (start, c.position);
        end = torq::jmax (end, c.getEnd());
    }

    if (clips.empty() && noteClips.empty())
        return;

    const auto ids = placeClips (next, clips, 0, end - start);
    std::vector<torq::uint32> noteIds;

    for (auto& [track, clip] : noteClips)
        noteIds.push_back (SessionEdits::placeNoteClip (next, track, clip, clip.position + end - start));

    selectedClips = { ids.begin(), ids.end() };
    selectedClip = ids.empty() ? 0 : ids.front();
    selectedNoteClips = { noteIds.begin(), noteIds.end() };
    selectedNoteClip = noteIds.empty() ? 0 : noteIds.front();
    const auto count = (int) (ids.size() + noteIds.size());
    engine.session.apply (std::move (next), count > 1 ? "Duplicate " + torq::String (count) + " Clips"
                                            : ids.size() == 1 ? torq::String ("Duplicate Clip") : torq::String ("Duplicate Notes"));
}

void MultitrackView::splitSelectedClip()
{
    auto next = *engine.session.getState();
    const auto audio = getSelectedClips();
    const auto notes = getSelectedNoteClips();
    auto count = 0;

    for (const auto id : notes)
        count += SessionEdits::splitNoteClip (next, id, cursor) ? 1 : 0;

    for (const auto id : audio)
    {
        const auto where = next.findClip (id);

        if (! where.has_value())
            continue;

        // One clip alone may move its cut to a zero crossing; several are cut together, in line.
        const auto& clip = next.tracks[(size_t) where->first].clips[(size_t) where->second];
        const auto at = audio.size() == 1 && notes.empty() ? toZeroCrossing (clip, cursor) : cursor;
        count += SessionEdits::splitClip (next, id, at) ? 1 : 0;
    }

    if (count > 0)
        engine.session.apply (std::move (next), count > 1 ? "Split Clips" : ! notes.empty() && audio.empty() ? "Split Notes" : "Split Clip");
}

bool MultitrackView::splitAllTracksAt (torq::int64 frame)
{
    auto next = *engine.session.getState();
    std::vector<torq::uint32> audio, notes;

    for (const auto& t : next.tracks)
    {
        if (t.hidden)
            continue;

        for (const auto& c : t.clips)
            if (! c.locked && frame > c.position && frame < c.getEnd())
                audio.push_back (c.id);

        for (const auto& c : t.noteClips)
            if (frame > c.position && frame < c.getEnd())
                notes.push_back (c.id);
    }

    auto count = 0;

    for (const auto id : audio)
        count += SessionEdits::splitClip (next, id, frame) ? 1 : 0;

    for (const auto id : notes)
        count += SessionEdits::splitNoteClip (next, id, frame) ? 1 : 0;

    if (count == 0)
        return false;

    engine.session.apply (std::move (next), "Split All Tracks");
    return true;
}

torq::int64 MultitrackView::toZeroCrossing (const SessionClip& c, torq::int64 frame) const
{
    if (! zeroCrossings)
        return frame;

    return SessionEdits::zeroCrossingNear (c, frame, (torq::int64) std::llround (zeroCrossingReach * shown().sampleRate));
}

namespace
{
    bool allSelected (const SessionState& s, const std::vector<torq::uint32>& ids, bool SessionClip::* flag)
    {
        return ! ids.empty() && std::all_of (ids.begin(), ids.end(), [&s, flag] (auto id)
        {
            const auto where = s.findClip (id);
            return s.tracks[(size_t) where->first].clips[(size_t) where->second].*flag;
        });
    }
}

bool MultitrackView::areSelectedClipsLocked() const   { return allSelected (shown(), getSelectedClips(), &SessionClip::locked); }
void MultitrackView::restackSelectedClips (bool toFront)
{
    auto next = *engine.session.getState();

    if (toFront ? SessionEdits::bringClipsToFront (next, getSelectedClips()) : SessionEdits::sendClipsToBack (next, getSelectedClips()))
        engine.session.apply (std::move (next), toFront ? "Bring Clip to Front" : "Send Clip to Back");
}

void MultitrackView::setLayeringClips (bool on)
{
    if (on == isLayeringClips())
        return;

    auto next = *engine.session.getState();
    next.layerClips = on;
    engine.session.apply (std::move (next), on ? "Layer Overlapping Clips" : "Mix Overlapping Clips");
}

bool MultitrackView::areSelectedClipsMuted() const
{
    const auto ids = getSelectedClips();
    const auto noteIds = getSelectedNoteClips();
    const auto& s = shown();

    if (ids.empty() && noteIds.empty())
        return false;

    return (ids.empty() || allSelected (s, ids, &SessionClip::muted))
        && std::all_of (noteIds.begin(), noteIds.end(), [&s] (auto id)
           {
               const auto where = s.findNoteClip (id);
               return s.tracks[(size_t) where->first].noteClips[(size_t) where->second].muted;
           });
}

void MultitrackView::setSelectedClipsLocked (bool locked)
{
    setSelectedClipsFlag (SessionEdits::setClipLocked, locked, locked ? "Lock " : "Unlock ");
}

void MultitrackView::setSelectedClipsMuted (bool muted)
{
    auto next = *engine.session.getState();
    auto changed = 0;

    for (auto id : getSelectedClips())
        changed += SessionEdits::setClipMuted (next, id, muted) ? 1 : 0;

    for (auto id : getSelectedNoteClips())
        changed += SessionEdits::setNoteClipMuted (next, id, muted) ? 1 : 0;

    if (changed > 0)
        engine.session.apply (std::move (next), torq::String (muted ? "Mute " : "Unmute ") + (changed > 1 ? torq::String (changed) + " Clips" : torq::String ("Clip")));
}

bool MultitrackView::showMarker (int index)
{
    const auto& markers = shown().markers;

    if (! torq::isPositiveAndBelow (index, (int) markers.size()))
        return false;

    const auto m = markers[(size_t) index];
    setTimeSelection (m.isRegion() ? torq::Range<torq::int64> (m.start, m.getEnd()) : torq::Range<torq::int64>());
    showFrame (m.start);
    return true;
}

void MultitrackView::showFrame (torq::int64 frame)
{
    setCursor (frame);

    // A tenth of the way in unless it is in view already.
    const auto width = (double) torq::jmax (1, timelineArea().getWidth()) * framesPerPixel;

    if ((double) frame < viewStart || (double) frame >= viewStart + width)
        setView ((double) frame - width * 0.1, framesPerPixel);
}

bool MultitrackView::deleteMarker (int index)
{
    auto next = *engine.session.getState();

    if (! torq::isPositiveAndBelow (index, (int) next.markers.size()))
        return false;

    const auto name = next.markers[(size_t) index].name;
    next.markers.erase (next.markers.begin() + index);
    engine.session.apply (std::move (next), "Delete " + name);
    return true;
}

bool MultitrackView::selectAdjacentClip (bool forwards)
{
    const auto& s = shown();
    const auto selected = s.findClip (selectedClip);
    const auto trackIndex = selected.has_value() ? selected->first : getSelectedTrack();

    if (! torq::isPositiveAndBelow (trackIndex, (int) s.tracks.size()))
        return false;

    // The track's clips in time order (by id where two start together).
    std::vector<const SessionClip*> clips;

    for (auto& c : s.tracks[(size_t) trackIndex].clips)
        clips.push_back (&c);

    std::sort (clips.begin(), clips.end(), [] (auto* a, auto* b) { return std::tie (a->position, a->id) < std::tie (b->position, b->id); });
    const SessionClip* target = nullptr;

    if (selected.has_value())
    {
        const auto at = std::find_if (clips.begin(), clips.end(), [this] (auto* c) { return c->id == selectedClip; });
        const auto index = (int) std::distance (clips.begin(), at) + (forwards ? 1 : -1);

        if (torq::isPositiveAndBelow (index, (int) clips.size()))
            target = clips[(size_t) index];
    }
    else if (forwards)
    {
        const auto it = std::find_if (clips.begin(), clips.end(), [this] (auto* c) { return c->position >= cursor; });
        target = it != clips.end() ? *it : nullptr;
    }
    else
    {
        const auto it = std::find_if (clips.rbegin(), clips.rend(), [this] (auto* c) { return c->position < cursor; });
        target = it != clips.rend() ? *it : nullptr;
    }

    return target != nullptr && showClip (target->id);
}

bool MultitrackView::showClip (torq::uint32 clipId)
{
    const auto where = shown().findClip (clipId);

    if (! where.has_value())
        return false;

    const auto& clip = shown().tracks[(size_t) where->first].clips[(size_t) where->second];
    selectClip (clipId, false);
    selectTrack (where->first);
    setCursor (clip.position);

    // Horizontally, a tenth of the way in unless it starts in view already; vertically, its lane
    // in view.
    const auto width = (double) torq::jmax (1, timelineArea().getWidth()) * framesPerPixel;

    if ((double) clip.position < viewStart || (double) clip.position >= viewStart + width)
        setView ((double) clip.position - width * 0.1, framesPerPixel);

    if (const auto t = shown().tracks[(size_t) where->first]; ! shown().isShown (t))
    {
        const auto* folder = shown().findTrack (t.folderId);
        const auto folderId = folder != nullptr && folder->collapsed ? folder->id : 0;

        if (t.hidden)
            setTrackHidden (t.id, false);

        if (folderId != 0)
            setFolderCollapsed (folderId, false);

        changeListenerCallback (&engine.session);   // lay the lanes out with it now
    }

    scrollToTrack (where->first);
    return true;
}

void MultitrackView::scrollToTrack (int track)
{
    const auto visible = torq::jmax (1, timelineArea().getHeight());
    const auto top = trackY (track);
    const auto h = laneHeightOf (track);

    if (top < scrollY || top + h > scrollY + visible)
        scrollY = top;

    updateScrollBars();   // lays the headers out too
    repaint();
}

bool MultitrackView::selectAdjacentTrack (bool down)
{
    const auto& s = shown();
    std::vector<int> visible;

    for (int i = 0; i < (int) s.tracks.size(); ++i)
        if (s.isShown (s.tracks[(size_t) i]))
            visible.push_back (i);

    if (visible.empty())
        return false;

    const auto at = std::find (visible.begin(), visible.end(), getSelectedTrack());
    int target;

    if (at == visible.end())
        target = down ? visible.front() : visible.back();
    else if (down ? std::next (at) != visible.end() : at != visible.begin())
        target = down ? *std::next (at) : *std::prev (at);
    else
        return false;

    selectTrack (target);
    scrollToTrack (target);
    return true;
}

void MultitrackView::setSelectedClipsColour (int colour)
{
    auto next = *engine.session.getState();
    auto changed = false;

    for (auto id : getSelectedClips())
        changed = SessionEdits::setClipColour (next, id, colour) || changed;

    if (changed)
        engine.session.apply (std::move (next), "Clip Colour");
}

void MultitrackView::setSelectedClipsFadeShape (bool fadeOut, FadeShape shape)
{
    auto next = *engine.session.getState();
    auto changed = false;

    for (auto id : getSelectedClips())
        changed = SessionEdits::setClipFadeShape (next, id, fadeOut, shape) || changed;

    if (changed)
        engine.session.apply (std::move (next), fadeOut ? "Fade Out Shape" : "Fade In Shape");
}

torq::String MultitrackView::crossfadeSelectedClips (double seconds)
{
    auto next = *engine.session.getState();
    const auto selected = getSelectedClips();
    const auto length = (torq::int64) std::llround (seconds * next.sampleRate);
    torq::String reason = selected.size() < 2 ? "Select two clips that touch or overlap on one track." : "";
    auto made = 0;

    for (int t = 0; t < (int) next.tracks.size(); ++t)
    {
        std::vector<const SessionClip*> clips;

        for (const auto& c : next.tracks[(size_t) t].clips)
            if (std::find (selected.begin(), selected.end(), c.id) != selected.end())
                clips.push_back (&c);

        std::sort (clips.begin(), clips.end(), [] (auto* a, auto* b) { return a->position < b->position; });
        // Clips that already overlap keep the whole overlap as their crossfade; clips that only
        // touch get the length asked for.
        std::vector<std::tuple<torq::uint32, torq::uint32, torq::int64>> pairs;

        for (size_t i = 1; i < clips.size(); ++i)
        {
            const auto overlap = clips[i - 1]->getEnd() - clips[i]->position;
            pairs.emplace_back (clips[i - 1]->id, clips[i]->id, overlap >= 2 ? overlap : length);
        }

        for (auto [a, b, pairLength] : pairs)
        {
            const auto why = SessionEdits::crossfadeClips (next, a, b, pairLength);
            made += why.isEmpty() ? 1 : 0;

            if (reason.isEmpty())
                reason = why;
        }
    }

    if (made == 0)
        return reason.isNotEmpty() ? reason : "Select two clips that touch or overlap on one track.";

    engine.session.apply (std::move (next), made > 1 ? "Crossfade " + torq::String (made) + " Joins" : torq::String ("Crossfade Clips"));
    return {};
}

torq::Rectangle<int> MultitrackView::crossfadeBounds (const SessionEdits::Crossfade& x) const
{
    const auto where = shown().findClip (x.in);

    if (! where.has_value() || shown().tracks[(size_t) where->first].hidden)
        return {};

    const auto r = clipBounds (where->first, shown().tracks[(size_t) where->first].clips[(size_t) where->second]);
    return torq::Rectangle<int>::leftTopRightBottom (torq::roundToInt (xForFrame (x.start)), r.getY() + 16,
                                                     torq::roundToInt (xForFrame (x.end)), r.getBottom());
}

std::optional<std::pair<SessionEdits::Crossfade, MultitrackView::Drag>> MultitrackView::crossfadeDragAt (torq::Point<int> p) const
{
    const auto t = trackAt (p.y);

    if (tool != Tool::select || p.x < listWidth || ! torq::isPositiveAndBelow (t, (int) shown().tracks.size()))
        return std::nullopt;

    for (const auto& x : SessionEdits::crossfadesOn (shown(), t))
    {
        const auto b = crossfadeBounds (x);

        if (b.getHeight() <= 0 || p.y < b.getY() || p.y >= b.getBottom() || p.x < b.getX() - 3 || p.x > b.getRight() + 3)
            continue;

        const auto locked = [this] (torq::uint32 id) { const auto w = shown().findClip (id); return shown().tracks[(size_t) w->first].clips[(size_t) w->second].locked; };

        if (locked (x.out) || locked (x.in))
            return std::nullopt;

        const auto grab = torq::jmax (1, torq::jmin (4, b.getWidth() / 3));
        const auto onEdge = std::abs (p.x - b.getX()) <= grab || std::abs (p.x - b.getRight()) <= grab;
        return std::pair (x, onEdge ? Drag::crossfadeLength : Drag::crossfadeMove);
    }

    return std::nullopt;
}

std::optional<std::pair<torq::uint32, torq::uint32>> MultitrackView::overlapAt (torq::Point<int> p) const
{
    const auto t = trackAt (p.y);

    if (tool != Tool::select || p.x < listWidth || ! torq::isPositiveAndBelow (t, (int) shown().tracks.size())
        || shown().tracks[(size_t) t].hidden)
        return std::nullopt;

    const auto frame = (torq::int64) frameForX ((float) p.x);
    std::vector<const SessionClip*> clips;

    for (const auto& c : shown().tracks[(size_t) t].clips)
        clips.push_back (&c);

    std::sort (clips.begin(), clips.end(), [] (auto* a, auto* b) { return a->position < b->position; });

    for (size_t i = 0; i < clips.size(); ++i)
        for (size_t j = i + 1; j < clips.size(); ++j)
        {
            const auto& out = *clips[i];
            const auto& in = *clips[j];

            // Overlapping, neither over the whole of the other, the point inside the overlap.
            if (! (out.position < in.position && in.position < out.getEnd() && out.getEnd() < in.getEnd())
                || frame < in.position || frame >= out.getEnd() || out.locked || in.locked)
                continue;

            const auto r = clipBounds (t, in);

            if (p.y < r.getY() || p.y >= r.getBottom() || SessionEdits::crossfadeBetween (shown(), out.id, in.id).has_value())
                continue;

            return std::pair (out.id, in.id);
        }

    return std::nullopt;
}

torq::String MultitrackView::crossfadeOverlap (torq::uint32 out, torq::uint32 in, bool thenEdit)
{
    auto next = *engine.session.getState();
    const auto o = next.findClip (out), i = next.findClip (in);

    if (! o.has_value() || ! i.has_value())
        return "The clips have gone.";

    const auto overlap = next.tracks[(size_t) o->first].clips[(size_t) o->second].getEnd()
                       - next.tracks[(size_t) i->first].clips[(size_t) i->second].position;

    if (const auto why = SessionEdits::crossfadeClips (next, out, in, torq::jmax ((torq::int64) 2, overlap)); why.isNotEmpty())
        return why;

    const auto made = SessionEdits::crossfadeBetween (next, out, in);
    engine.session.apply (std::move (next), "Crossfade Clips");
    selectClip (out, false);
    selectClip (in, true);

    if (thenEdit && made.has_value() && onEditCrossfades != nullptr)
        onEditCrossfades ({ *made });

    return {};
}

std::vector<SessionEdits::Crossfade> MultitrackView::selectedCrossfades() const
{
    std::vector<SessionEdits::Crossfade> chosen;

    for (int t = 0; t < (int) shown().tracks.size(); ++t)
        for (const auto& x : SessionEdits::crossfadesOn (shown(), t))
            if (isClipSelected (x.out) && isClipSelected (x.in))
                chosen.push_back (x);

    if (chosen.empty() && ! timeSelection.isEmpty())
        chosen = SessionEdits::crossfadesIn (shown(), timeSelection.getStart(), timeSelection.getEnd());

    return chosen;
}

torq::PopupMenu MultitrackView::crossfadeMenu (const SessionEdits::Crossfade& x)
{
    torq::PopupMenu menu;
    const auto o = shown().findClip (x.out), i = shown().findClip (x.in);

    if (! o.has_value() || ! i.has_value())
        return menu;

    const auto outShape = shown().tracks[(size_t) o->first].clips[(size_t) o->second].fadeOutShape;
    const auto inShape = shown().tracks[(size_t) i->first].clips[(size_t) i->second].fadeInShape;
    const torq::Component::SafePointer<MultitrackView> safe (this);
    const auto shapes = [safe, x] (FadeShape out, FadeShape in)
    {
        return [safe, x, out, in]
        {
            if (safe != nullptr)
                safe->editSession ("Crossfade Shape", [x, out, in] (SessionState& n) { return SessionEdits::setCrossfadeShapes (n, x.out, x.in, out, in); });
        };
    };

    menu.addItem ("Edit Crossfade...", true, false, [safe, x]
    {
        if (safe != nullptr && safe->onEditCrossfades != nullptr)
        {
            // With both its clips among those selected, the other selected crossfades come too.
            auto chosen = safe->selectedCrossfades();

            if (std::none_of (chosen.begin(), chosen.end(), [&x] (const auto& c) { return c.out == x.out && c.in == x.in; }))
                chosen = { x };

            safe->onEditCrossfades (chosen);
        }
    });
    menu.addSeparator();
    using SessionEdits::equalGainShape, SessionEdits::equalPowerShape;
    menu.addItem ("Equal Gain (S-Curve)", true, outShape == equalGainShape && inShape == equalGainShape, shapes (equalGainShape, equalGainShape));
    menu.addItem ("Equal Power", true, outShape == equalPowerShape && inShape == equalPowerShape, shapes (equalPowerShape, equalPowerShape));
    torq::PopupMenu outSide, inSide;

    for (auto shape : FadeShapes::all)
    {
        outSide.addItem (FadeShapes::displayName (shape), true, shape == outShape, shapes (shape, inShape));
        inSide.addItem (FadeShapes::displayName (shape), true, shape == inShape, shapes (outShape, shape));
    }

    menu.addSubMenu ("Out Side", outSide);
    menu.addSubMenu ("In Side", inSide);
    menu.addSeparator();
    menu.addItem ("Remove Crossfade", [safe, x]
    {
        if (safe != nullptr)
            safe->editSession ("Remove Crossfade", [x] (SessionState& n) { return SessionEdits::removeCrossfade (n, x.out, x.in); });
    });
    return menu;
}

void MultitrackView::setSelectedClipsFlag (bool (*set) (SessionState&, torq::uint32, bool), bool on, const torq::String& verb)
{
    auto next = *engine.session.getState();
    auto changed = 0;

    for (auto id : getSelectedClips())
        changed += set (next, id, on) ? 1 : 0;

    if (changed > 0)
        engine.session.apply (std::move (next), verb + (changed > 1 ? torq::String (changed) + " Clips" : torq::String ("Clip")));
}

void MultitrackView::setTrackHidden (torq::uint32 trackId, bool hidden)
{
    editTrack (trackId, hidden ? "Hide Track" : "Show Track", false, [hidden] (SessionTrack& t) { t.hidden = hidden; });
}

torq::uint32 MultitrackView::addFolder()
{
    return addFolderAround (selectedTrackId);
}

torq::uint32 MultitrackView::addFolderAround (torq::uint32 trackId)
{
    auto next = *engine.session.getState();
    const auto folderId = next.addFolder().id;
    const auto inside = std::find_if (next.tracks.begin(), next.tracks.end(), [trackId] (auto& t) { return trackId != 0 && t.id == trackId; });

    if (inside != next.tracks.end() && ! inside->isFolder)
    {
        const auto to = (int) std::distance (next.tracks.begin(), inside);
        SessionEdits::setTrackFolder (next, trackId, folderId);
        SessionEdits::moveTrack (next, (int) next.tracks.size() - 1, to);
    }

    engine.session.apply (std::move (next), "Add Folder");
    selectedTrackId = folderId;
    return folderId;
}

void MultitrackView::setFolderCollapsed (torq::uint32 folderId, bool collapsed)
{
    const auto* folder = engine.session.getState()->findTrack (folderId);

    if (folder != nullptr && folder->isFolder && folder->collapsed != collapsed)
        editTrack (folderId, collapsed ? "Collapse Folder" : "Expand Folder", false, [collapsed] (SessionTrack& t) { t.collapsed = collapsed; });
}

void MultitrackView::setPatternTrackCollapsed (torq::uint32 patternTrackId, bool collapsed)
{
    const auto* patTrack = engine.session.getState()->findTrack (patternTrackId);

    if (patTrack != nullptr && patTrack->isPattern && patTrack->collapsed != collapsed)
        editTrack (patternTrackId, collapsed ? "Collapse Pattern Track" : "Expand Pattern Track", false, [collapsed] (SessionTrack& t) { t.collapsed = collapsed; });
}

void MultitrackView::drawPatternChannelPreview (torq::Graphics& g, int track, const SessionTrack& t,
                                                const NoteClip& patClip, const SessionPattern& pat,
                                                const PatternChannel& ch) const
{
    const auto r = noteClipBounds (track, patClip);
    if (r.getWidth() < 2 || r.getHeight() < 8)
        return;

    const auto baseCol = TrackColours::of (t, track);
    const bool muted = patClip.muted || ch.muted || shown().isMuted (t);
    const auto col = muted ? Theme::faintText : baseCol;

    g.setColour (col.withAlpha (0.10f));
    g.fillRoundedRectangle (r.toFloat(), 3.0f);

    auto body = r.reduced (1);
    auto title = body.removeFromTop (15);
    g.setColour (col.withAlpha (0.28f));
    g.fillRect (title);

    g.setColour (Theme::text.withAlpha (muted ? 0.55f : 0.90f));
    g.setFont (torq::FontOptions (11.0f));
    g.drawText (pat.name + "  (from pattern)", title.withTrimmedLeft (5).withTrimmedRight (5), torq::Justification::centredLeft, true);

    const auto left = torq::jmax (body.getX(), listWidth);
    const auto right = torq::jmin (body.getRight(), timelineArea().getRight());
    if (body.getHeight() >= 6 && right > left && ! ch.notes.empty())
    {
        int low = 127, high = 0;
        for (const auto& n : ch.notes)
        {
            low = torq::jmin (low, n.pitch);
            high = torq::jmax (high, n.pitch);
        }

        const auto rows = torq::jmax (1, high - low + 1);
        const auto rowH = torq::jmin (6.0f, (float) (body.getHeight() - 2) / (float) rows);
        const auto top = (float) body.getCentreY() - rowH * (float) rows * 0.5f;
        const auto period = torq::jmax ((torq::int64) 1, patClip.getPeriod());
        const auto clipBounds = g.getClipBounds();

        for (auto passStart = patClip.getOrigin(); passStart < patClip.getEnd(); passStart += period)
        {
            if (passStart > patClip.position)
            {
                const auto x = xForFrame (passStart);
                if (x >= (float) left && x <= (float) right)
                {
                    g.setColour (col.withAlpha (0.28f));
                    g.drawVerticalLine ((int) x, (float) body.getY(), (float) body.getBottom());
                }
            }

            g.setColour (col.withAlpha (muted ? 0.35f : 0.88f));
            for (const auto& n : ch.notes)
            {
                const auto start = passStart + n.start;
                const auto end = torq::jmin (patClip.getEnd(), start + n.length);
                if (n.start >= period || start < patClip.position || start >= patClip.getEnd())
                    continue;

                const auto x0 = torq::jmax ((float) left, xForFrame (start));
                const auto x1 = torq::jmin ((float) right, xForFrame (end));
                const auto y = top + rowH * (float) (high - n.pitch);
                if (x1 > x0 && (int) y <= clipBounds.getBottom())
                    g.fillRect (torq::Rectangle<float> (x0, y + 0.5f, torq::jmax (2.0f, x1 - x0), torq::jmax (1.8f, rowH - 1.0f)));
            }
        }
    }

    g.setColour (Theme::brandOrange().withAlpha (0.45f));
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);
}

std::optional<std::pair<torq::uint32, torq::uint32>> MultitrackView::mirroredPatternAt (torq::Point<int> p) const
{
    const auto& s = shown();
    const auto t = trackAt (p.y);
    if (! torq::isPositiveAndBelow (t, (int) s.tracks.size()) || p.x < listWidth)
        return std::nullopt;

    const auto& track = s.tracks[(size_t) t];
    if (! s.isShown (track) || ! track.isInstrument || track.isPattern)
        return std::nullopt;

    for (const auto& pt : s.tracks)
    {
        if (! pt.isPattern)
            continue;
        for (const auto& pc : pt.noteClips)
        {
            if (! pc.isPattern())
                continue;
            if (const auto* pat = s.findPattern (pc.patternId))
                if (const auto* ch = pat->findChannel (track.id); ch != nullptr && ! ch->notes.empty())
                    if (noteClipBounds (t, pc).contains (p))
                        return std::pair<torq::uint32, torq::uint32> { pat->id, track.id };
        }
    }
    return std::nullopt;
}

torq::uint32 MultitrackView::addVca (torq::uint32 joining)
{
    auto next = *engine.session.getState();
    const auto vcaId = next.addVca().id;
    SessionEdits::setTrackVca (next, joining, vcaId);
    engine.session.apply (std::move (next), "Add VCA Fader");
    return vcaId;
}

void MultitrackView::setTrackVca (torq::uint32 trackId, torq::uint32 vcaId)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackVca (next, trackId, vcaId))
        engine.session.apply (std::move (next), vcaId != 0 ? "Join VCA Fader" : "Leave VCA Fader");
}

void MultitrackView::setTrackFolder (torq::uint32 trackId, torq::uint32 folderId)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackFolder (next, trackId, folderId))
        engine.session.apply (std::move (next), folderId != 0 ? "Move to Folder" : "Take Out of Folder");
}

bool MultitrackView::showAllTracks()
{
    auto next = *engine.session.getState();
    auto any = false;

    for (auto& t : next.tracks)
        any = std::exchange (t.hidden, false) || any;

    if (any)
        engine.session.apply (std::move (next), "Show All Tracks");

    return any;
}

bool MultitrackView::closeGapsOnSelectedTrack()
{
    auto next = *engine.session.getState();

    if (SessionEdits::closeGaps (next, getSelectedTrack()) == 0)
        return false;

    engine.session.apply (std::move (next), "Close Gaps");
    return true;
}

int MultitrackView::quantizeSelectedClips()
{
    auto next = *engine.session.getState();
    const auto targets = snapTargets (0, false);
    const auto map = next.tempoMap();

    const auto nearest = [&] (torq::int64 frame)
    {
        if (targets.beatGrid.has_value())
        {
            const auto [below, above] = map.linesAround (frame, *targets.beatGrid);
            return frame - below <= above - frame ? below : above;
        }

        const auto step = torq::jmax ((torq::int64) 1, targets.gridStep);
        return (torq::int64) std::llround ((double) frame / (double) step) * step;
    };
    const auto moved = SessionEdits::quantizeClips (next, getSelectedClips(), nearest)
                     + SessionEdits::quantizeNoteClips (next, getSelectedNoteClips(), nearest);

    if (moved > 0)
        engine.session.apply (std::move (next), moved > 1 ? "Quantize " + torq::String (moved) + " Clips" : torq::String ("Quantize Clip"));

    return moved;
}

int MultitrackView::transposeSelectedNotes (int semitones)
{
    auto next = *engine.session.getState();
    const auto changed = SessionEdits::transposeNotes (next, getSelectedNoteClips(), semitones);

    if (changed > 0)
        engine.session.apply (std::move (next), "Transpose Notes");

    return changed;
}

int MultitrackView::setSelectedNotesVelocity (int to, double scale)
{
    auto next = *engine.session.getState();
    const auto changed = SessionEdits::setNotesVelocity (next, getSelectedNoteClips(), to, scale);

    if (changed > 0)
        engine.session.apply (std::move (next), "Note Velocity");

    return changed;
}

int MultitrackView::quantizeSelectedNotes (int division)
{
    NoteQuantize q;
    q.division = division;
    return quantizeSelectedNotes (q);
}

int MultitrackView::quantizeSelectedNotes (const NoteQuantize& q)
{
    auto next = *engine.session.getState();
    const auto changed = SessionEdits::quantizeNotes (next, getSelectedNoteClips(), q);

    if (changed > 0)
        engine.session.apply (std::move (next), "Quantize Notes");

    return changed;
}

bool MultitrackView::clearTimeSelection()
{
    auto next = *engine.session.getState();

    if (timeSelection.isEmpty() || ! SessionEdits::clearTime (next, timeSelection.getStart(), timeSelection.getEnd()))
        return false;

    engine.session.apply (std::move (next), "Clear Range");
    return true;
}

bool MultitrackView::deleteTimeSelection()
{
    auto next = *engine.session.getState();
    const auto range = timeSelection;

    if (range.isEmpty() || ! SessionEdits::deleteTime (next, range.getStart(), range.getEnd()))
        return false;

    engine.session.apply (std::move (next), "Delete Time");
    setTimeSelection ({});
    setCursor (range.getStart());
    return true;
}

bool MultitrackView::insertTimeAtSelection()
{
    auto next = *engine.session.getState();

    if (timeSelection.isEmpty() || ! SessionEdits::insertTime (next, timeSelection.getStart(), timeSelection.getLength()))
        return false;

    engine.session.apply (std::move (next), "Insert Time");
    return true;
}

bool MultitrackView::copyTimeSelection()
{
    if (timeSelection.isEmpty())
        return false;

    copiedTime = SessionEdits::copyTime (*engine.session.getState(), timeSelection.getStart(), timeSelection.getEnd());
    return true;
}

bool MultitrackView::cutTimeSelection()
{
    const auto range = timeSelection;

    if (! copyTimeSelection())
        return false;

    auto next = *engine.session.getState();

    if (SessionEdits::deleteTime (next, range.getStart(), range.getEnd()))
    {
        engine.session.apply (std::move (next), "Cut Time");
        setTimeSelection ({});
        setCursor (range.getStart());
    }

    return true;
}

bool MultitrackView::copyRange()
{
    if (timeSelection.isEmpty())
        return false;

    // The clips across the range, cut to it, each with its track counted from the topmost.
    const auto current = engine.session.getState();
    const auto time = SessionEdits::copyTime (*current, timeSelection.getStart(), timeSelection.getEnd());
    std::vector<std::pair<int, SessionClip>> copied;
    std::vector<std::pair<int, NoteClip>> copiedNotes;
    auto topmost = std::numeric_limits<int>::max();

    for (int t = 0; t < (int) time.tracks.size(); ++t)
    {
        for (auto& c : time.tracks[(size_t) t].clips)
            copied.emplace_back (t, c);

        for (auto& c : time.tracks[(size_t) t].noteClips)
            copiedNotes.emplace_back (t, c);

        if (! time.tracks[(size_t) t].clips.empty() || ! time.tracks[(size_t) t].noteClips.empty())
            topmost = torq::jmin (topmost, t);
    }

    if (copied.empty() && copiedNotes.empty())
        return false;

    for (auto& [track, clip] : copied)
        track -= topmost;

    for (auto& [track, clip] : copiedNotes)
        track -= topmost;

    copiedClips = std::move (copied);
    copiedNoteClips = std::move (copiedNotes);
    copiedRate = current->sampleRate;
    return true;
}

bool MultitrackView::deleteRange (bool cutting)
{
    const auto range = timeSelection;

    if (range.isEmpty())
        return false;

    // Cleared on each track with something there, then closed up as the ripple setting has it:
    // the cleared time is empty on every track, so Ripple All Tracks takes all of it out.
    auto next = *engine.session.getState();
    std::vector<SessionEdits::RemovedSpan> spans;

    for (int t = 0; t < (int) next.tracks.size(); ++t)
    {
        const auto cleared = SessionEdits::clearRange (next, t, range.getStart(), range.getEnd());

        if (SessionEdits::clearNoteRange (next, t, range.getStart(), range.getEnd()) || cleared)
            spans.push_back ({ t, range.getStart(), range.getEnd() });
    }

    if (spans.empty())
        return false;

    if (cutting)
        copyRange();

    SessionEdits::rippleRemoved (next, spans, ripple);
    engine.session.apply (std::move (next), cutting ? "Cut Range" : "Delete Range");

    // Where the time closed up, the range no longer marks anything: the cursor goes to where it began.
    if (ripple != SessionEdits::Ripple::off)
    {
        setTimeSelection ({});
        setCursor (range.getStart());
    }

    return true;
}

bool MultitrackView::canPasteTime() const
{
    return copiedTime.length > 0 && torq::exactlyEqual (copiedTime.sampleRate, engine.session.getState()->sampleRate);
}

bool MultitrackView::pasteTime()
{
    auto next = *engine.session.getState();
    const auto at = cursor;

    if (! canPasteTime() || ! SessionEdits::pasteTime (next, copiedTime, at))
        return false;

    engine.session.apply (std::move (next), "Paste Time");
    setTimeSelection ({ at, at + copiedTime.length });
    setCursor (at + copiedTime.length);
    return true;
}

bool MultitrackView::duplicateTimeSelection()
{
    const auto range = timeSelection;
    auto next = *engine.session.getState();

    if (range.isEmpty() || ! SessionEdits::pasteTime (next, SessionEdits::copyTime (next, range.getStart(), range.getEnd()), range.getEnd()))
        return false;

    engine.session.apply (std::move (next), "Duplicate Time");
    setTimeSelection (range + range.getLength());
    setCursor (range.getEnd());
    return true;
}

torq::uint32 MultitrackView::duplicateSelectedTrack()
{
    auto next = *engine.session.getState();
    const auto id = SessionEdits::duplicateTrack (next, getSelectedTrack());

    if (id != 0)
    {
        selectedTrackId = id;
        engine.session.apply (std::move (next), "Duplicate Track");
    }

    return id;
}

void MultitrackView::deleteSelectedTrack()
{
    deleteTrack (selectedTrackId);
}

void MultitrackView::deleteTrack (torq::uint32 trackId, bool withItsTracks)
{
    auto next = *engine.session.getState();
    const auto* track = next.findTrack (trackId);

    if (track == nullptr || track->isMaster)
        return;

    const auto description = track->isFolder ? torq::String (withItsTracks ? "Delete Folder and Its Tracks" : "Delete Folder")
                           : track->isBus ? torq::String ("Delete Bus") : torq::String ("Delete Track");
    std::vector<torq::uint32> gone { trackId };

    if (track->isFolder && withItsTracks)
        for (auto& t : next.tracks)
            if (t.folderId == trackId)
                gone.push_back (t.id);

    for (auto id : gone)
        for (int i = 0; i < (int) next.tracks.size(); ++i)
            if (next.tracks[(size_t) i].id == id)
                SessionEdits::removeTrack (next, i);

    if (std::find (gone.begin(), gone.end(), selectedTrackId) != gone.end())
        selectedTrackId = 0;

    engine.session.apply (std::move (next), description);
}

torq::int64 MultitrackView::gridStepFrom (torq::int64 frame, bool later) const
{
    const auto& s = shown();

    if (isShowingBars())
    {
        // The marks either side; one on the frame counts as before it.
        const auto map = s.tempoMap();
        const auto grid = snapGrid();
        const auto [below, above] = map.linesAround (frame, grid);
        return torq::jmax ((torq::int64) 0, later ? above : below < frame ? below : map.linesAround (below - 1, grid).first);
    }

    const auto step = torq::jmax ((torq::int64) 1, (torq::int64) std::llround (rulerTick() * s.sampleRate));
    const auto below = frame >= 0 ? frame / step * step : -((-frame + step - 1) / step) * step;

    if (later)
        return below + step;

    return torq::jmax ((torq::int64) 0, below < frame ? below : below - step);
}

void MultitrackView::nudge (bool later)
{
    const auto ids = getSelectedClips();
    const auto noteIds = getSelectedNoteClips();

    if (ids.empty() && noteIds.empty())
    {
        setCursor (gridStepFrom (cursor, later));
        return;
    }

    // By the step from the clip clicked last (audio or notes); the rest keep their distance from it.
    const auto current = engine.session.getState();
    const auto& s = *current;
    torq::int64 start = 0;

    if (const auto primary = s.findClip (isClipSelected (selectedClip) ? selectedClip : ids.empty() ? 0 : ids.front()))
        start = s.tracks[(size_t) primary->first].clips[(size_t) primary->second].position;
    else if (const auto notes = s.findNoteClip (isNoteClipSelected (selectedNoteClip) ? selectedNoteClip : noteIds.front()))
        start = s.tracks[(size_t) notes->first].noteClips[(size_t) notes->second].position;

    moveSelectedClips (gridStepFrom (start, later) - start, ids.size() + noteIds.size() > 1 ? "Nudge Clips" : "Nudge Clip", true);
}

bool MultitrackView::moveSelectedClipsToCursor()
{
    const auto ids = getSelectedClips();
    const auto noteIds = getSelectedNoteClips();
    const auto current = engine.session.getState();
    const auto& s = *current;
    auto earliest = std::numeric_limits<torq::int64>::max();

    for (auto id : ids)
    {
        const auto where = s.findClip (id);
        earliest = torq::jmin (earliest, s.tracks[(size_t) where->first].clips[(size_t) where->second].position);
    }

    for (auto id : noteIds)
    {
        const auto where = s.findNoteClip (id);
        earliest = torq::jmin (earliest, s.tracks[(size_t) where->first].noteClips[(size_t) where->second].position);
    }

    return (! ids.empty() || ! noteIds.empty())
        && moveSelectedClips (cursor - earliest, ids.size() + noteIds.size() > 1 ? "Move Clips to Cursor" : "Move Clip to Cursor", false);
}

int MultitrackView::trimSelectedClipsToCursor (bool start)
{
    auto next = *engine.session.getState();
    auto trimmed = 0;

    for (auto id : getSelectedClips())
    {
        const auto where = next.findClip (id);
        const auto c = next.tracks[(size_t) where->first].clips[(size_t) where->second];

        if (cursor > c.position && cursor < c.getEnd()
            && SessionEdits::trimClip (next, id, start ? cursor : c.position, start ? c.getEnd() : cursor))
            ++trimmed;
    }

    if (trimmed > 0)
        engine.session.apply (std::move (next), torq::String (start ? "Trim Start" : "Trim End") + (trimmed > 1 ? " of Clips" : "") + " to Cursor");

    return trimmed;
}

bool MultitrackView::moveSelectedClips (torq::int64 delta, const torq::String& description, bool merge)
{
    const auto ids = getSelectedClips();
    const auto noteIds = getSelectedNoteClips();
    auto next = *engine.session.getState();
    auto earliest = std::numeric_limits<torq::int64>::max();

    // The clips, audio and notes, move together or not at all, and none before the session's start.
    for (auto id : ids)
    {
        const auto where = next.findClip (id);
        const auto& c = next.tracks[(size_t) where->first].clips[(size_t) where->second];

        if (c.locked)
            return false;

        earliest = torq::jmin (earliest, c.position);
    }

    for (auto id : noteIds)
    {
        const auto where = next.findNoteClip (id);
        earliest = torq::jmin (earliest, next.tracks[(size_t) where->first].noteClips[(size_t) where->second].position);
    }

    delta = torq::jmax (delta, -earliest);

    if ((ids.empty() && noteIds.empty()) || delta == 0)
        return false;

    for (auto id : ids)
    {
        const auto where = next.findClip (id);
        SessionEdits::moveClip (next, id, where->first, next.tracks[(size_t) where->first].clips[(size_t) where->second].position + delta);
    }

    for (auto id : noteIds)
    {
        const auto where = next.findNoteClip (id);
        SessionEdits::moveNoteClip (next, id, where->first, next.tracks[(size_t) where->first].noteClips[(size_t) where->second].position + delta);
    }

    auto moved = ids;
    moved.insert (moved.end(), noteIds.begin(), noteIds.end());
    SessionEdits::carryAutomation (next, *engine.session.getState(), moved);

    engine.session.apply (std::move (next), description, merge);
    return true;
}

void MultitrackView::setTrackColour (torq::uint32 trackId, int colour)
{
    editTrack (trackId, "Track Colour", false,
               [colour] (SessionTrack& t) { t.colour = torq::isPositiveAndBelow (colour, (int) TrackColours::palette.size()) ? colour : -1; });
}

void MultitrackView::setTrackFiveOne (torq::uint32 trackId, bool fiveOne)
{
    setTrackChannels (trackId, fiveOne ? 6 : 2);
}

void MultitrackView::setTrackChannels (torq::uint32 trackId, int channels)
{
    auto next = *engine.session.getState();

    if (SessionEdits::setTrackChannels (next, trackId, channels))
        engine.session.apply (std::move (next), channels == 8 ? "7.1 Track" : channels == 6 ? "5.1 Track" : "Stereo Track");
}

void MultitrackView::setTrackPolarityInverted (torq::uint32 trackId, bool inverted)
{
    editTrack (trackId, inverted ? "Invert Polarity" : "Restore Polarity", false, [inverted] (SessionTrack& t) { t.invertPolarity = inverted; });
}

bool MultitrackView::clearAllSolos()
{
    auto next = *engine.session.getState();
    auto changed = false;

    for (auto& t : next.tracks)
        changed = std::exchange (t.solo, false) || changed;

    if (changed)
        engine.session.apply (std::move (next), "Unsolo All");

    return changed;
}

bool MultitrackView::clearAllMutes()
{
    auto next = *engine.session.getState();
    auto changed = false;

    for (auto& t : next.tracks)
        changed = std::exchange (t.mute, false) || changed;

    if (changed)
        engine.session.apply (std::move (next), "Unmute All");

    return changed;
}

void MultitrackView::setTrackSoloSafe (torq::uint32 trackId, bool safe)
{
    editTrack (trackId, safe ? "Solo Safe" : "Not Solo Safe", false, [safe] (SessionTrack& t) { t.soloSafe = safe; });
}

void MultitrackView::setTrackGroup (torq::uint32 trackId, int group)
{
    editTrack (trackId, group == 0 ? torq::String ("Ungroup Track") : "Group " + torq::String (group), false,
               [group] (SessionTrack& t) { t.group = torq::jlimit (0, SessionTrack::maxGroups, group); });
}

void MultitrackView::updateHeaderMeters()
{
    const auto& tracks = shown().tracks;
    auto& mix = engine.getPlayer().getLevels();

    const bool playing = engine.getPlayer().isPlaying();
    if (playing && ! wasPlayingMeters)
        clearHeaderClips();
    wasPlayingMeters = playing;

    for (size_t i = 0; i < headers.size() && i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];

        if (t.isControl())
            continue;

        const auto fxOwnerId = t.isPattern ? t.patternBusId : t.id;
        headers[i]->checkEffectsEdits (engine.session.getTrackEffectsEdits (fxOwnerId));

        // The headers read their own copy of the peaks (reader 1), so the mixer's and the input
        // meter's stay theirs.
        if (! t.isBus && isArmed (t.id))
        {
            if (auto* recorder = engine.getRecorderFor (t.input); recorder != nullptr && recorder->isInputActive())
            {
                const auto left = recorder->takePeak (0, 1);
                headers[i]->pushLevels (left, recorder->getMappedInput().second == 2 ? recorder->takePeak (1, 1) : left, true);
                continue;
            }

            headers[i]->pushLevels (0.0f, 0.0f, true);
            continue;
        }

        if (t.isPattern)
        {
            float pl = 0.0f, pr = 0.0f;
            if (t.patternBusId != 0)
            {
                for (size_t b = 0; b < tracks.size(); ++b)
                    if (tracks[b].id == t.patternBusId)
                    {
                        const auto [bl, br] = mix.take ((int) b, 1);
                        pl = bl; pr = br;
                        break;
                    }
            }
            headers[i]->pushLevels (pl, pr, false);
            continue;
        }

        const auto [left, right] = mix.take ((int) i, 1);
        headers[i]->pushLevels (left, right, false);
    }
}

float MultitrackView::getHeaderLevel (torq::uint32 trackId, int channel) const
{
    for (auto& h : headers)
        if (h->trackId == trackId)
            return h->getLevel (channel);

    return 0.0f;
}

float MultitrackView::getHeaderHold (torq::uint32 trackId, int channel) const
{
    for (auto& h : headers)
        if (h->trackId == trackId)
            return h->getHold (channel);

    return 0.0f;
}

bool MultitrackView::hasHeaderClipped (torq::uint32 trackId) const
{
    for (auto& h : headers)
        if (h->trackId == trackId)
            return h->hasClipped();

    return false;
}

void MultitrackView::clearHeaderClips (torq::uint32 trackId)
{
    for (auto& h : headers)
        if (trackId == 0 || h->trackId == trackId)
            h->clearClip();
}

bool MultitrackView::isHeaderShowingInput (torq::uint32 trackId) const
{
    for (auto& h : headers)
        if (h->trackId == trackId)
            return h->isShowingInput();

    return false;
}

bool MultitrackView::dropsIntoFolder (int from, int to) const
{
    const auto& tracks = shown().tracks;
    return torq::isPositiveAndBelow (from, (int) tracks.size()) && torq::isPositiveAndBelow (to, (int) tracks.size())
        && tracks[(size_t) to].isFolder && ! tracks[(size_t) from].isFolder && tracks[(size_t) from].folderId != tracks[(size_t) to].id;
}

void MultitrackView::dropTrack (int from, int to)
{
    auto next = *engine.session.getState();
    const auto count = (int) next.tracks.size();

    if (! torq::isPositiveAndBelow (from, count) || ! torq::isPositiveAndBelow (to, count) || next.tracks[(size_t) from].isFolder)
    {
        moveTrack (from, to);
        return;
    }

    const auto trackId = next.tracks[(size_t) from].id;
    const auto& target = next.tracks[(size_t) to];
    torq::uint32 folderId = target.folderId;
    auto at = to;

    if (target.isFolder && next.tracks[(size_t) from].folderId != target.id)
    {
        folderId = target.id;               // in, just below the folder
        at = from < to ? to : to + 1;
    }
    else if (target.isFolder)
    {
        folderId = 0;                       // out of its own folder, just above it
        at = from < to ? to - 1 : to;
    }

    const auto joined = SessionEdits::setTrackFolder (next, trackId, folderId);
    const auto moved = SessionEdits::moveTrack (next, from, at);

    if (! joined && ! moved)
        return;

    selectedTrackId = trackId;
    engine.session.apply (std::move (next), ! joined ? "Move Track" : folderId != 0 ? "Move to Folder" : "Take Out of Folder");
}

void MultitrackView::moveTrack (int from, int to)
{
    auto next = *engine.session.getState();

    if (! SessionEdits::moveTrack (next, from, to))
        return;

    selectedTrackId = next.tracks[(size_t) to].id;
    engine.session.apply (std::move (next), "Move Track");
}

//==============================================================================
void MultitrackView::setShowBars (bool show)
{
    // Taken at once, rather than when the session's change message comes, so a drag right after snaps to the new grid.
    engine.session.setBarsAndBeats (show);
    changeListenerCallback (&engine.session);
    repaint();
}

bool MultitrackView::setLoopFromSelection()
{
    auto range = timeSelection;

    if (range.isEmpty())
    {
        // The selected clips' span, audio and note clips alike.
        const auto& s = shown();

        for (auto id : getSelectedClips())
            if (const auto at = s.findClip (id))
            {
                const auto& c = s.tracks[(size_t) at->first].clips[(size_t) at->second];
                range = range.isEmpty() ? torq::Range<torq::int64> (c.position, c.getEnd()) : range.getUnionWith ({ c.position, c.getEnd() });
            }

        for (auto id : getSelectedNoteClips())
            if (const auto at = s.findNoteClip (id))
            {
                const auto& c = s.tracks[(size_t) at->first].noteClips[(size_t) at->second];
                range = range.isEmpty() ? torq::Range<torq::int64> (c.position, c.getEnd()) : range.getUnionWith ({ c.position, c.getEnd() });
            }
    }

    if (range.isEmpty())
        return false;

    engine.session.setLoop (range);
    changeListenerCallback (&engine.session);
    repaint();
    return true;
}

void MultitrackView::setLoopRange (torq::Range<torq::int64> range, bool enablePlayback)
{
    if (range.isEmpty())
        return;

    engine.session.setLoop (range);
    changeListenerCallback (&engine.session);
    if (enablePlayback && onSetLoopPlayback != nullptr)
        onSetLoopPlayback (true);
    repaint();
}

void MultitrackView::clearLoop()
{
    engine.session.setLoop ({});
    changeListenerCallback (&engine.session);
    repaint();
}

MultitrackView::Drag MultitrackView::loopDragAt (torq::Point<int> p) const
{
    const auto loop = getLoop();

    if (loop.isEmpty())
        return Drag::loopNew;

    const auto x0 = xForFrame (loop.getStart()), x1 = xForFrame (loop.getEnd());
    const auto reach = torq::jmin (10.0f, (x1 - x0) / 3.0f);   // generous 10px handles while keeping a middle to grab

    if (std::abs ((float) p.x - x0) <= reach)   return Drag::loopStart;
    if (std::abs ((float) p.x - x1) <= reach)   return Drag::loopEnd;
    if ((float) p.x > x0 && (float) p.x < x1)   return Drag::loopMove;
    return Drag::loopNew;
}

void MultitrackView::mouseDown (const torq::MouseEvent& e)
{
    const auto p = e.getPosition();
    drag = Drag::none;
    preview.reset();

    // Any click but a right-click turns Cut, Copy and Delete back to clips and points, until a
    // range is drawn again.
    if (! e.mods.isPopupMenu())
        rangeForEdits = false;

    // The edge between the track list and the lanes: a drag sizes the list.
    if (! e.mods.isPopupMenu() && overListEdge (p))
    {
        drag = Drag::listWidth;
        return;
    }

    // The track headers have their own menus; the space below them has the lanes'.
    if (p.x < listWidth)
    {
        if (e.mods.isPopupMenu() && p.y >= rulerHeight)
            laneMenuAt (p).showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());

        return;
    }

    // The Arranger strip: draw a section, move or size one, or its menus.
    if (p.y >= arrangerTop && p.y < rulerHeight)
    {
        const auto id = sectionAt (p);

        if (e.mods.isPopupMenu())
        {
            if (id != 0)
                showSectionMenu (id);
            else
                arrangerMenu().showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());

            return;
        }

        const auto frame = torq::jmax ((torq::int64) 0, frameForX ((float) p.x));

        if (const auto* sec = shown().findSection (id))
        {
            const auto x0 = xForFrame (sec->start), x1 = xForFrame (sec->getEnd());
            dragSection = id;
            drag = (float) p.x < x0 + (float) edgeGrab && x1 - x0 > 3.0f * (float) edgeGrab ? Drag::sectionStart
                 : (float) p.x > x1 - (float) edgeGrab && x1 - x0 > 3.0f * (float) edgeGrab ? Drag::sectionEnd
                 : Drag::sectionMove;
            dragFrame = frame - sec->start;   // a moved section: the frame grabbed, from its start
        }
        else
        {
            drag = Drag::sectionNew;
            dragFrame = snappedToGrid (frame);
        }

        sectionPreview.reset();
        return;
    }

    if (p.y >= timeRulerHeight && p.y < rulerHeight)
    {
        if (const auto index = markerAt (p); index >= 0)
        {
            const auto m = shown().markers[(size_t) index];

            if (e.mods.isPopupMenu())
            {
                showMarkerMenu (index);
                return;
            }

            if (m.isRegion())
                setTimeSelection ({ m.start, m.getEnd() });
            else
                setTimeSelection ({});

            setCursor (m.start);
            drag = Drag::marker;
            dragMarker = index;
            dragMarkerGrab = frameForX ((float) p.x) - m.start;
            dragDescription = "Move " + m.name;
            return;
        }
    }

    // Clicking the "Loop" label in the left header gutter toggles Loop Playback on/off.
    if (p.x < listWidth && p.y < loopStripHeight && ! e.mods.isPopupMenu())
    {
        if (onSetLoopPlayback != nullptr)
        {
            const bool on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
            onSetLoopPlayback (! on);
            repaint();
        }
        return;
    }

    // The dedicated Loop Strip along the very top of the timeline: draw, move, resize, or toggle the loop.
    if (p.x >= listWidth && p.y < loopStripHeight)
    {
        if (e.mods.isPopupMenu())
        {
            const bool on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
            torq::PopupMenu menu;
            menu.addItem ("Loop Playback", true, on,
                          [safe = torq::Component::SafePointer<MultitrackView> (this), on] { if (safe != nullptr && safe->onSetLoopPlayback != nullptr) safe->onSetLoopPlayback (! on); });
            menu.addSeparator();
            menu.addItem ("Loop to Selection", ! timeSelection.isEmpty() || ! getSelectedClips().empty() || ! getSelectedNoteClips().empty(),
                          false, [safe = torq::Component::SafePointer<MultitrackView> (this)] { if (safe != nullptr) safe->setLoopFromSelection(); });
            menu.addItem ("Clear Loop", ! getLoop().isEmpty(), false,
                          [safe = torq::Component::SafePointer<MultitrackView> (this)] { if (safe != nullptr) safe->clearLoop(); });
            menu.showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
            return;
        }

        const auto frame = torq::jmax ((torq::int64) 0, snappedToGrid (frameForX ((float) p.x)));
        drag = loopDragAt (p);
        dragFrame = frame;
        loopGrab = frameForX ((float) p.x) - getLoop().getStart();
        loopDragMoved = false;
        loopDragFromBarRuler = false;
        loopPreview = drag == Drag::loopNew ? std::optional<torq::Range<torq::int64>> {} : std::optional<torq::Range<torq::int64>> (getLoop());
        return;
    }

    // Option+Drag along the bar numbers while stopped scrubs audio; plain click jumps playhead,
    // and plain drag across bar numbers draws a loop region directly.
    if (p.x >= listWidth && p.y < timeRulerHeight && ! e.mods.isPopupMenu())
    {
        if (e.mods.isAltDown() && ! engine.getPlayer().isPlaying()
            && engine.getPlayer().getMode() == DocumentPlayerProcessor::Mode::session)
        {
            const auto frame = torq::jlimit ((torq::int64) 0, shown().getLength(), frameForX ((float) p.x));
            drag = Drag::scrub;
            engine.getPlayer().getScrubber().start (frame);
            setCursor (frame);
            setTimeSelection ({});
            return;
        }

        const auto frame = torq::jmax ((torq::int64) 0, snappedToGrid (frameForX ((float) p.x)));
        setCursor (frame);
        drag = Drag::loopNew;
        dragFrame = frame;
        loopDragMoved = false;
        loopDragFromBarRuler = true;
        loopPreview.reset();
        return;
    }

    if (p.y < rulerHeight && ! e.mods.isPopupMenu())
    {
        drag = Drag::range;
        dragFrame = snappedToGrid (frameForX ((float) p.x));
        setCursor (dragFrame);
        setTimeSelection ({});
        return;
    }

    // A warp marker's handle: dragged to the beat its sound should play on; Option-click removes it.
    if (! e.mods.isPopupMenu() && tool == Tool::select)
        if (const auto hit = warpMarkerAt (p))
        {
            const auto where = shown().findClip (hit->first);
            const auto& c = shown().tracks[(size_t) where->first].clips[(size_t) where->second];

            if (! c.locked)
            {
                if (e.mods.isAltDown())
                {
                    auto warps = c.tempoFollow.warps;
                    warps.erase (warps.begin() + hit->second);
                    editSession ("Remove Warp Marker", [id = c.id, warps] (SessionState& n) { return SessionEdits::setWarpMarkers (n, id, warps); });
                    return;
                }

                drag = Drag::warpMarker;
                dragWarpClip = c.id;
                dragWarp = hit->second;
                dragWarpAnchor = TempoFollow::anchorBeat (shown(), c);
                repaint();
                return;
            }
        }

    // The Split tool cuts the clip under the mouse (with Shift, every track's there); Glue joins a
    // note clip with the next.
    if (! e.mods.isPopupMenu() && tool == Tool::split)
    {
        splitAt (p, e.mods.isShiftDown());
        return;
    }

    if (! e.mods.isPopupMenu() && tool == Tool::glue)
    {
        if (const auto hit = noteClipAt (p); hit.has_value() && ! clipAt (p).has_value())
        {
            const auto id = shown().tracks[(size_t) hit->first].noteClips[(size_t) hit->second].id;
            selectNoteClip (id);
            selectTrack (hit->first);
            mergeWithNext (id);
        }

        return;
    }

    // The Range tool: a drag anywhere across the lanes selects a time range; the clips stay as they are.
    if (! e.mods.isPopupMenu() && tool == Tool::range)
    {
        drag = Drag::range;
        dragFrame = snappedToGrid (frameForX ((float) p.x));
        setCursor (dragFrame);
        setTimeSelection ({});
        selectTrack (trackAt (p.y), true);
        return;
    }

    // The Mute tool: a click on a clip, audio or notes, silences it or lets it be heard again.
    if (! e.mods.isPopupMenu() && tool == Tool::mute)
    {
        auto next = *engine.session.getState();

        if (const auto hit = noteClipAt (p); hit.has_value() && ! clipAt (p).has_value())
        {
            const auto& c = shown().tracks[(size_t) hit->first].noteClips[(size_t) hit->second];
            const auto muted = c.muted;

            if (SessionEdits::setNoteClipMuted (next, c.id, ! muted))
                engine.session.apply (std::move (next), muted ? "Unmute Notes" : "Mute Notes");
        }
        else if (const auto audio = clipAt (p))
        {
            const auto& c = shown().tracks[(size_t) audio->first].clips[(size_t) audio->second];
            const auto muted = c.muted;

            if (SessionEdits::setClipMuted (next, c.id, ! muted))
                engine.session.apply (std::move (next), muted ? "Unmute Clip" : "Mute Clip");
        }

        return;
    }

    // A note clip: right-click for its menu, a click selects it, a drag moves it in time (with
    // the Stretch tool, a drag on an edge stretches it). A click on the track's envelope over it
    // goes to the envelope, as it does over an audio clip.
    if (const auto hit = noteClipAt (p); hit.has_value() && ! clipAt (p).has_value() && (e.mods.isPopupMenu() || ! envelopeAt (p).has_value()))
    {
        const auto& clip = shown().tracks[(size_t) hit->first].noteClips[(size_t) hit->second];

        if (e.mods.isShiftDown() && ! e.mods.isPopupMenu())
        {
            // Shift-click adds the clip to the selection or takes it out; no drag.
            selectNoteClip (clip.id, true);
            selectTrack (hit->first, true);
            return;
        }

        // A click on a selected clip keeps the selection, to drag it all.
        if (! isNoteClipSelected (clip.id))
            selectNoteClip (clip.id);

        selectedNoteClip = clip.id;
        lastPickedNotes = true;
        selectTrack (hit->first, true);

        if (e.mods.isPopupMenu())
        {
            showNoteClipMenu (clip.id);
            return;
        }

        const auto r = noteClipBounds (hit->first, clip);
        const auto stretching = tool == Tool::stretch;
        dragNoteClip = clip;
        dragTrack = hit->first;
        dragFrame = frameForX ((float) p.x);
        drag = p.x <= r.getX() + edgeGrab && r.getWidth() > 3 * edgeGrab ? (stretching ? Drag::stretchNotesStart : Drag::trimNotesStart)
             : p.x >= r.getRight() - edgeGrab && r.getWidth() > 3 * edgeGrab ? (stretching ? Drag::stretchNotesEnd : Drag::trimNotesEnd)
             : Drag::moveNotes;
        stretchTo = {};
        dragDescription = drag == Drag::moveNotes ? "Move Notes" : stretching ? "Stretch Notes" : "Trim Notes";
        gatherDragGroups (0, clip.id);

        // A locked audio clip among the selected keeps them all where they are.
        if (drag == Drag::moveNotes && std::any_of (dragGroup.begin(), dragGroup.end(), [] (auto& c) { return c.locked; }))
            drag = Drag::none;

        return;
    }

    // The Draw tool: a drag along an instrument track's lane (or below the tracks) makes a note clip.
    if (! e.mods.isPopupMenu() && tool == Tool::draw && ! clipAt (p).has_value())
    {
        const auto t = trackAt (p.y);

        if (t < 0 || (t < (int) shown().tracks.size() && ! shown().tracks[(size_t) t].takesNoteClips()))
            return;

        selectClip (0, false);
        selectNoteClip (0);
        selectTrack (t);
        drawTrack = t;
        drawStart = drawEnd = snapped (frameForX ((float) p.x), 0, false);
        drag = Drag::drawNotes;
        repaint();
        return;
    }

    // A right-click on a crossfade: its shapes, or removing it.
    if (e.mods.isPopupMenu())
        if (const auto xf = crossfadeDragAt (p))
        {
            selectTrack (xf->first.track);
            crossfadeMenu (xf->first).showMenuAsync (torq::PopupMenu::Options().withMousePosition());
            return;
        }

    // A right-click on a clip opens its menu: the take it plays, its colour, locking and muting.
    // It keeps a selection the clip is in, so the menu works on all of them.
    if (const auto hit = clipAt (p); hit.has_value() && e.mods.isPopupMenu())
    {
        const auto& clip = shown().tracks[(size_t) hit->first].clips[(size_t) hit->second];

        if (! isClipSelected (clip.id))
            selectClip (clip.id, false);

        selectedClip = clip.id;
        selectTrack (hit->first, true);

        // Over two clips that overlap without a crossfade: making one comes first.
        torq::PopupMenu first;

        if (const auto pair = overlapAt (p))
        {
            const torq::Component::SafePointer<MultitrackView> safe (this);
            const auto make = [safe, pair] (bool edit)
            {
                return [safe, pair, edit]
                {
                    if (safe != nullptr)
                        if (const auto why = safe->crossfadeOverlap (pair->first, pair->second, edit); why.isNotEmpty())
                            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Crossfade Clips", why);
                };
            };

            first.addItem ("Crossfade Clips", make (false));
            first.addItem ("Crossfade and Edit...", make (true));
        }

        showClipMenu (clip.id, std::move (first));
        return;
    }

    // A right-click anywhere else on the lanes: what can be added or done there.
    if (e.mods.isPopupMenu())
    {
        laneMenuAt (p).showMenuAsync (torq::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }

    if (const auto hit = envelopeAt (p))
    {
        const auto& track = shown().tracks[(size_t) hit->track];
        auto envelope = track.envelope (hit->parameter);
        selectTrack (hit->track);

        // Option deletes the point under the mouse; on the line between points it does nothing,
        // so a click that just misses a point doesn't add one.
        if (e.mods.isAltDown())
        {
            if (hit->point >= 0)
            {
                envelope.remove (hit->point);
                auto next = *engine.session.getState();
                SessionEdits::setEnvelope (next, track.id, hit->parameter, std::move (envelope));
                engine.session.apply (std::move (next), "Delete Envelope Point");
            }

            return;
        }

        const PointSelection line { track.id, 0, hit->parameter, {} };

        // Shift-click adds a point to the selection or takes it out, without moving it.
        if (e.mods.isShiftDown() && hit->point >= 0)
        {
            selectPoint (line, envelope.points[(size_t) hit->point], true);
            return;
        }

        dragEnvelope = *hit;
        dragDescription = "Move Envelope Point";

        // A click on the line adds a point there, at the value the line has, and drags it.
        if (hit->point < 0)
        {
            const auto frame = snapped (frameForX ((float) p.x));
            dragEnvelope.point = envelope.add (frame, lineValueAt (track, hit->parameter, frame));
            dragDescription = "Add Envelope Point";

            auto next = *engine.session.getState();
            SessionEdits::setEnvelope (next, track.id, hit->parameter, envelope);
            preview = std::move (next);
        }

        // The point clicked (or added) is the selection, and follows it while it is dragged.
        selectPoint (line, envelope.points[(size_t) dragEnvelope.point], false);

        dragEnvelopeBase = std::move (envelope);
        drag = Drag::envelopePoint;
        repaint();
        return;
    }

    if (const auto hit = clipGainAt (p))
    {
        const auto& clip = shown().tracks[(size_t) hit->track].clips[(size_t) hit->clip];
        auto envelope = clip.gainEnvelope;
        selectTrack (hit->track);

        // Option deletes the point under the mouse, and does nothing on the line between points.
        if (e.mods.isAltDown())
        {
            if (hit->point >= 0)
            {
                envelope.remove (hit->point);
                auto next = *engine.session.getState();
                SessionEdits::setClipGainEnvelope (next, clip.id, std::move (envelope));
                engine.session.apply (std::move (next), "Delete Clip Gain Point");
            }

            return;
        }

        const PointSelection line { shown().tracks[(size_t) hit->track].id, clip.id, {}, {} };

        if (e.mods.isShiftDown() && hit->point >= 0)
        {
            selectPoint (line, envelope.points[(size_t) hit->point], true);
            return;
        }

        dragClip = clip;
        dragClipGain = *hit;
        dragDescription = "Move Clip Gain Point";

        // A click on the line adds a point there, at the value the line has, and drags it.
        if (hit->point < 0)
        {
            const auto frame = clipAudioFrameForX (clip, (float) p.x);
            dragClipGain.point = envelope.add (frame, envelope.valueAt (frame));
            dragDescription = "Add Clip Gain Point";

            auto next = *engine.session.getState();
            SessionEdits::setClipGainEnvelope (next, clip.id, envelope);
            preview = std::move (next);
        }

        selectPoint (line, envelope.points[(size_t) dragClipGain.point], false);

        dragEnvelopeBase = std::move (envelope);
        drag = Drag::clipGainPoint;
        repaint();
        return;
    }

    // A take lane: its name plays that take throughout; a drag across it comps that range.
    if (const auto lane = takeLaneAt (p); lane.has_value() && ! e.mods.isPopupMenu())
    {
        const auto [track, index] = lane->first;
        const auto& clip = shown().tracks[(size_t) track].clips[(size_t) index];
        selectClip (clip.id, false);
        selectedClip = clip.id;
        selectTrack (track);

        if (takeNameBounds (track, lane->second, clip).contains (p))
        {
            playTakeThroughout (clip.id, lane->second);
            return;
        }

        if (! clip.locked)
        {
            dragClip = clip;
            dragTrack = track;
            dragTake = lane->second;
            dragFrame = torq::jlimit (clip.position, clip.getEnd(), snapped (frameForX ((float) p.x), 0, false));
            drag = Drag::compTake;
            dragDescription = "Comp Take " + torq::String (dragTake + 1);
        }

        return;
    }

    // A crossfade, below the clips' title bars: an edge sets its length, the middle moves its join.
    if (const auto xf = e.mods.isShiftDown() || e.mods.isCommandDown() ? std::nullopt : crossfadeDragAt (p))
    {
        dragCrossfade = xf->first;
        drag = xf->second;
        dragFrame = frameForX ((float) p.x);
        dragDescription = drag == Drag::crossfadeLength ? "Crossfade Length" : "Move Crossfade";
        selectClip (dragCrossfade.out, false);
        selectClip (dragCrossfade.in, true);
        selectedClip = dragCrossfade.in;
        selectTrack (dragCrossfade.track);
        return;
    }

    if (const auto hit = clipAt (p))
    {
        const auto& clip = shown().tracks[(size_t) hit->first].clips[(size_t) hit->second];
        const auto r = clipBounds (hit->first, clip);

        if (e.mods.isShiftDown())
        {
            // Shift-click adds the clip to the selection or takes it out; no drag.
            selectClip (clip.id, true);
            selectTrack (hit->first, true);
            return;
        }

        // A click on a selected clip keeps the selection, to drag it all.
        if (! isClipSelected (clip.id))
            selectClip (clip.id, false);

        selectedClip = clip.id;
        lastPickedNotes = false;
        dragClip = clip;
        gatherDragGroups (clip.id, 0);
        dragTrack = hit->first;
        dragFrame = frameForX ((float) p.x);
        drag = e.mods.isCommandDown() ? Drag::clipGain : fadeHandleAt (p, hit->first, clip);

        if (drag == Drag::none)
            drag = p.x <= r.getX() + edgeGrab && r.getWidth() > 3 * edgeGrab ? Drag::trimStart
                 : p.x >= r.getRight() - edgeGrab && r.getWidth() > 3 * edgeGrab ? Drag::trimEnd
                 : Drag::move;

        // With Option, or the Stretch tool, an edge stretches the clip instead of trimming it.
        if ((e.mods.isAltDown() || tool == Tool::stretch) && (drag == Drag::trimStart || drag == Drag::trimEnd))
            drag = drag == Drag::trimStart ? Drag::stretchStart : Drag::stretchEnd;

        stretchTo = {};

        // A locked clip is only selected; so is a group being moved with one in it.
        if (clip.locked || (drag == Drag::move && std::any_of (dragGroup.begin(), dragGroup.end(), [] (auto& c) { return c.locked; })))
            drag = Drag::none;

        dragDescription = drag == Drag::move ? "Move Clip" : drag == Drag::clipGain ? "Clip Gain" : drag == Drag::fadeIn ? "Clip Fade In"
                        : drag == Drag::fadeOut ? "Clip Fade Out" : drag == Drag::stretchStart || drag == Drag::stretchEnd ? "Stretch Clip"
                        : "Trim Clip";
        selectTrack (hit->first, true);
        return;
    }

    // Pattern Brush mode: clicking/dragging empty lane space stamps linked instances of patternBrushId.
    if (patternBrushId != 0 && ! e.mods.isPopupMenu() && ! e.mods.isShiftDown() && p.x >= listWidth && p.y >= rulerHeight)
    {
        if (const auto* pat = shown().findPattern (patternBrushId))
        {
            const auto trackIdx = trackAt (p.y);
            const auto frame = snappedToGrid (torq::jmax ((torq::int64) 0, frameForX ((float) p.x)));
            torq::uint32 placedId = 0;
            auto next = *engine.session.getState();

            if ((placedId = SessionEdits::placePattern (next, patternBrushId, trackIdx, frame)) != 0)
            {
                const auto placedWhere = next.findNoteClip (placedId);
                const auto resolvedTrack = placedWhere.has_value() ? placedWhere->first : trackIdx;
                engine.session.apply (std::move (next), "Paint Pattern");
                if (engine.getPlayer().getSoloPattern() != 0)
                    engine.getPlayer().setSoloPattern (0);
                selectNoteClip (placedId, false);
                drag = Drag::brushPattern;
                brushTrack = resolvedTrack;
                brushLastFrame = frame;
                return;
            }
        }
    }

    // Empty lane space: a click sets the cursor (and drops the selected audio clips); a drag
    // rubber-bands the clips it crosses, with Shift adding them to the selection it began with.
    if (! e.mods.isShiftDown())
        selectClip (0, false);

    // A band replaces the selection, note clips included (Shift adds to it); a click alone
    // leaves the note clips as they were.
    rubberClips = e.mods.isShiftDown() ? selectedClips : std::set<torq::uint32>();
    rubberNoteClips = e.mods.isShiftDown() ? selectedNoteClips : std::set<torq::uint32>();
    rubberStart = p;
    rubberBand = {};
    drag = Drag::rubberBand;
    dragFrame = snapped (frameForX ((float) p.x), 0, false);
    setCursor (dragFrame);
    setTimeSelection ({});
    selectTrack (trackAt (p.y), true);
}

void MultitrackView::mouseDrag (const torq::MouseEvent& e)
{
    const auto p = e.getPosition();

    if (drag == Drag::brushPattern && patternBrushId != 0)
    {
        const auto s = engine.session.getState();
        if (const auto* pat = s != nullptr ? s->findPattern (patternBrushId) : nullptr)
        {
            const auto patLen = torq::jmax ((torq::int64) 1, pat->lengthFrames (s->tempoMap()));
            const auto frame = torq::jmax ((torq::int64) 0, frameForX ((float) torq::jmax (listWidth, p.x)));

            if (frame >= brushLastFrame + patLen)
            {
                const auto nextPos = brushLastFrame + patLen;
                auto next = *s;
                if (const auto placed = SessionEdits::placePattern (next, patternBrushId, brushTrack, nextPos); placed != 0)
                {
                    engine.session.apply (std::move (next), "Paint Pattern");
                    selectNoteClip (placed, false);
                    brushLastFrame = nextPos;
                }
            }
        }
        return;
    }

    if (drag == Drag::sectionNew || drag == Drag::sectionMove || drag == Drag::sectionStart || drag == Drag::sectionEnd)
    {
        const auto frame = torq::jmax ((torq::int64) 0, frameForX ((float) torq::jmax (listWidth, p.x)));
        const auto* sec = shown().findSection (dragSection);

        if (drag == Drag::sectionNew)
            sectionPreview = torq::Range<torq::int64>::between (dragFrame, torq::jmax ((torq::int64) 0, snappedToGrid (frame)));
        else if (sec == nullptr)
            sectionPreview.reset();
        else if (drag == Drag::sectionMove)
            sectionPreview = torq::Range<torq::int64> (0, sec->length) + torq::jmax ((torq::int64) 0, snappedToGrid (frame - dragFrame));
        else if (drag == Drag::sectionStart)
            sectionPreview = torq::Range<torq::int64> (torq::jmin (sec->getEnd() - 1, torq::jmax ((torq::int64) 0, snappedToGrid (frame))), sec->getEnd());
        else
            sectionPreview = torq::Range<torq::int64> (sec->start, torq::jmax (sec->start + 1, snappedToGrid (frame)));

        sectionCopy = e.mods.isAltDown();
        setMouseCursor (drag == Drag::sectionMove && sectionCopy ? torq::MouseCursor::CopyingCursor : torq::MouseCursor::NormalCursor);
        repaint();
        return;
    }

    if (drag == Drag::listWidth)
    {
        setListWidth (p.x);
        return;
    }

    if (drag == Drag::warpMarker)
    {
        // The marker's sound onto the beat under the mouse (the grid's line, snapping), between its neighbours.
        const auto now = engine.session.getState();
        const auto where = now->findClip (dragWarpClip);

        if (! where.has_value())
            return;

        const auto& c = now->tracks[(size_t) where->first].clips[(size_t) where->second];

        if (! torq::isPositiveAndBelow (dragWarp, (int) c.tempoFollow.warps.size()))
            return;

        auto warps = c.tempoFollow.warps;
        const auto frame = torq::jmax ((torq::int64) 0, snapping ? snappedToGrid (frameForX ((float) torq::jmax (listWidth, p.x))) : frameForX ((float) p.x));
        const auto low = dragWarp > 0 ? warps[(size_t) dragWarp - 1].beat : 0.0;
        const auto high = dragWarp + 1 < (int) warps.size() ? warps[(size_t) dragWarp + 1].beat : std::numeric_limits<double>::max();
        const auto room = 1.0e-3;
        warps[(size_t) dragWarp].beat = torq::jlimit (low + room, high - room, now->tempoMap().beatPosition (frame) - dragWarpAnchor);

        if (warps != c.tempoFollow.warps)
        {
            auto next = *now;

            if (SessionEdits::setWarpMarkers (next, dragWarpClip, warps))
                engine.session.apply (std::move (next), "Move Warp Marker", true);
        }

        repaint();
        return;
    }

    if (drag == Drag::loopNew || drag == Drag::loopMove || drag == Drag::loopStart || drag == Drag::loopEnd)
    {
        if (e.getDistanceFromDragStart() >= 3)
            loopDragMoved = true;

        if (! loopDragMoved && loopDragFromBarRuler)
            return;

        const auto frame = torq::jmax ((torq::int64) 0, snappedToGrid (frameForX ((float) torq::jmax (listWidth, p.x))));
        const auto loop = shown().loop;

        if (drag == Drag::loopNew)
            loopPreview = torq::Range<torq::int64>::between (dragFrame, frame);
        else if (drag == Drag::loopStart)
            loopPreview = torq::Range<torq::int64>::between (frame, loop.getEnd());
        else if (drag == Drag::loopEnd)
            loopPreview = torq::Range<torq::int64>::between (loop.getStart(), frame);
        else
        {
            // Moved whole, its start snapping as the mouse goes.
            const auto start = torq::jmax ((torq::int64) 0, snappedToGrid (frameForX ((float) torq::jmax (listWidth, p.x)) - loopGrab));
            loopPreview = loop.movedToStartAt (start);
        }

        repaint();
        return;
    }

    if (drag == Drag::scrub)
    {
        const auto frame = torq::jlimit ((torq::int64) 0, shown().getLength(), frameForX ((float) torq::jmax (listWidth, p.x)));
        engine.getPlayer().getScrubber().moveTo (frame);
        setCursor (frame);
        return;
    }

    if (drag == Drag::rubberBand)
    {
        // The band from where the mouse went down to here: the clips it crosses (a grouped clip
        // with its group) join the selection it began with.
        const auto lanes = torq::Rectangle<int> (listWidth, rulerHeight, torq::jmax (0, getWidth() - listWidth), torq::jmax (0, getHeight() - rulerHeight));
        rubberBand = torq::Rectangle<int>::leftTopRightBottom (torq::jmin (rubberStart.x, p.x), torq::jmin (rubberStart.y, p.y),
                                                               torq::jmax (rubberStart.x, p.x), torq::jmax (rubberStart.y, p.y))
                         .getIntersection (lanes);
        selectedClips = rubberClips;
        selectedNoteClips = rubberNoteClips;
        const auto& s = shown();

        for (int t = 0; t < (int) s.tracks.size(); ++t)
        {
            if (! s.isShown (s.tracks[(size_t) t]))
                continue;

            for (auto& c : s.tracks[(size_t) t].clips)
                if (clipBounds (t, c).intersects (rubberBand))
                {
                    selectedClips.insert (c.id);
                    const auto group = SessionEdits::clipGroup (s, c.id);
                    selectedClips.insert (group.begin(), group.end());
                }

            for (auto& c : s.tracks[(size_t) t].noteClips)
                if (noteClipBounds (t, c).intersects (rubberBand))
                    selectedNoteClips.insert (c.id);
        }

        if (! isClipSelected (selectedClip))
            selectedClip = selectedClips.empty() ? 0 : *selectedClips.begin();

        if (! isNoteClipSelected (selectedNoteClip))
            selectedNoteClip = selectedNoteClips.empty() ? 0 : *selectedNoteClips.begin();

        repaint();
        return;
    }

    if (drag == Drag::range)
    {
        // Dragging selects the range between where the mouse went down and where it is now; the
        // cursor follows the range's start.
        const auto frame = snappedToGrid (frameForX ((float) torq::jmax (listWidth, p.x)));
        const auto range = torq::Range<torq::int64>::between (dragFrame, frame);
        setCursor (range.getStart());
        setTimeSelection (range);

        // A range drawn is what Cut, Copy and Delete act on now, rather than any points selected.
        rangeForEdits = ! range.isEmpty();

        if (rangeForEdits && selectedPoints.has_value())
        {
            selectedPoints.reset();
            repaint();
        }

        return;
    }

    if (drag == Drag::drawNotes)
    {
        drawEnd = snapped (frameForX ((float) torq::jmax (listWidth, p.x)), 0, false);
        repaint();
        return;
    }

    if (drag == Drag::none || e.mouseWasDraggedSinceMouseDown() == false)
        return;

    const auto delta = frameForX ((float) p.x) - dragFrame;

    // Stretching notes: only where they would play is shown; the notes are scaled once let go.
    if (drag == Drag::stretchNotesStart || drag == Drag::stretchNotesEnd)
    {
        const auto end = dragNoteClip.getEnd(), start = dragNoteClip.position;
        const auto shortest = torq::jmax ((torq::int64) 1, (torq::int64) std::ceil ((double) dragNoteClip.length / 16.0));
        const auto longest = dragNoteClip.length * 16;

        if (drag == Drag::stretchNotesEnd)
            stretchTo = { start, start + torq::jlimit (shortest, longest, snapped (end + delta) - start) };
        else
            stretchTo = { end - torq::jlimit (torq::jmin (shortest, end), torq::jmin (longest, end), end - snapped (start + delta)), end };

        repaint();
        return;
    }

    // Stretching: only where it would play is shown; the audio is stretched once let go.
    if (drag == Drag::stretchStart || drag == Drag::stretchEnd)
    {
        const auto end = dragClip.getEnd(), start = dragClip.position;
        const auto shortest = (torq::int64) std::ceil ((double) dragClip.length * TimeStretch::shortest);
        const auto longest = (torq::int64) std::floor ((double) dragClip.length * TimeStretch::longest);

        if (drag == Drag::stretchEnd)
            stretchTo = { start, start + torq::jlimit (shortest, longest, snapped (end + delta, dragClip.id) - start) };
        else
            stretchTo = { end - torq::jlimit (torq::jmin (shortest, end), torq::jmin (longest, end), end - snapped (start + delta, dragClip.id)), end };

        repaint();
        return;
    }

    auto next = *engine.session.getState();

    switch (drag)
    {
        case Drag::move:
        {
            // With other clips selected, they all move in time by the same amount and keep their tracks.
            auto earliest = dragClip.position;

            for (auto& c : dragGroup)
                earliest = torq::jmin (earliest, c.position);

            for (auto& c : dragNoteGroup)
                earliest = torq::jmin (earliest, c.position);

            const auto target = dragGroup.empty() && dragNoteGroup.empty() ? torq::jlimit (0, (int) next.tracks.size(), trackAt (torq::jmax (rulerHeight, p.y)))
                                                                           : dragTrack;
            auto position = dragClip.position + torq::jmax (delta, -earliest);

            if (snapping)
            {
                auto targets = snapTargets (dragClip.id, true);

                for (auto& c : dragGroup)
                    targets.ignoreClips.push_back (c.id);

                position += SessionSnap::snapSpan (*state, { position, position + dragClip.length }, snapTolerance(), targets);
                position = torq::jmax (position, dragClip.position - earliest);
            }

            SessionEdits::moveClip (next, dragClip.id, target, position);

            for (auto& c : dragGroup)
                if (const auto where = next.findClip (c.id))
                    SessionEdits::moveClip (next, c.id, where->first, c.position + position - dragClip.position);

            for (auto& c : dragNoteGroup)
                if (const auto where = next.findNoteClip (c.id))
                    SessionEdits::moveNoteClip (next, c.id, where->first, c.position + position - dragClip.position);

            break;
        }
        case Drag::moveNotes:
        {
            // With other clips selected, they all move in time by the same amount and keep their tracks.
            auto earliest = dragNoteClip.position;

            for (auto& c : dragNoteGroup)
                earliest = torq::jmin (earliest, c.position);

            for (auto& c : dragGroup)
                earliest = torq::jmin (earliest, c.position);

            const auto alone = dragNoteGroup.empty() && dragGroup.empty();
            const auto target = alone ? torq::jlimit (0, (int) next.tracks.size(), trackAt (torq::jmax (rulerHeight, p.y))) : dragTrack;
            auto position = dragNoteClip.position + torq::jmax (delta, -earliest);

            if (snapping)
                position = torq::jmax (dragNoteClip.position - earliest,
                                       position + SessionSnap::snapSpan (*state, { position, position + dragNoteClip.length }, snapTolerance(), snapTargets (0, true)));

            SessionEdits::moveNoteClip (next, dragNoteClip.id, target, position);

            for (auto& c : dragNoteGroup)
                if (const auto where = next.findNoteClip (c.id))
                    SessionEdits::moveNoteClip (next, c.id, where->first, c.position + position - dragNoteClip.position);

            for (auto& c : dragGroup)
                if (const auto where = next.findClip (c.id))
                    SessionEdits::moveClip (next, c.id, where->first, c.position + position - dragNoteClip.position);

            break;
        }
        case Drag::trimNotesStart:
            SessionEdits::trimNoteClip (next, dragNoteClip.id, snapped (dragNoteClip.position + delta), dragNoteClip.getEnd());
            break;
        case Drag::trimNotesEnd:
            SessionEdits::trimNoteClip (next, dragNoteClip.id, dragNoteClip.position, snapped (dragNoteClip.getEnd() + delta));
            break;
        case Drag::trimStart:
            SessionEdits::trimClip (next, dragClip.id, toZeroCrossing (dragClip, snapped (dragClip.position + delta, dragClip.id)), dragClip.getEnd());
            break;
        case Drag::trimEnd:
            SessionEdits::trimClip (next, dragClip.id, dragClip.position, toZeroCrossing (dragClip, snapped (dragClip.getEnd() + delta, dragClip.id)));
            break;
        case Drag::crossfadeLength:
        {
            // The edge follows the mouse and the other mirrors it about the join.
            const auto at = snapped (frameForX ((float) p.x), dragCrossfade.in);
            // Twice as far from the join as the mouse is, and never shorter than a crossfade can be.
            SessionEdits::setCrossfadeLength (next, dragCrossfade.out, dragCrossfade.in, torq::jmax ((torq::int64) 2, 2 * std::abs (at - dragCrossfade.join())));
            break;
        }
        case Drag::crossfadeMove:
            SessionEdits::moveCrossfade (next, dragCrossfade.out, dragCrossfade.in, snapped (dragCrossfade.join() + delta, dragCrossfade.in));
            break;
        case Drag::fadeIn:
            SessionEdits::setClipFades (next, dragClip.id, snapped (frameForX ((float) p.x), dragClip.id) - dragClip.position, dragClip.fadeOut);
            break;
        case Drag::fadeOut:
            SessionEdits::setClipFades (next, dragClip.id, dragClip.fadeIn, dragClip.getEnd() - snapped (frameForX ((float) p.x), dragClip.id));
            break;
        case Drag::clipGainPoint:
        {
            // Kept within the part of the clip heard.
            auto envelope = dragEnvelopeBase;
            const auto moved = envelope.move (dragClipGain.point, clipAudioFrameForX (dragClip, (float) p.x),
                                              clipGainForY (clipGainArea (dragClipGain.track, dragClip), (float) p.y));

            if (selectedPoints.has_value())
                selectedPoints->points = { envelope.points[(size_t) moved] };

            SessionEdits::setClipGainEnvelope (next, dragClip.id, std::move (envelope));
            break;
        }
        case Drag::envelopePoint:
        {
            auto envelope = dragEnvelopeBase;
            const auto moved = envelope.move (dragEnvelope.point, snapped (frameForX ((float) p.x)),
                                              valueForY (dragEnvelope.track, dragEnvelope.parameter, (float) p.y));

            if (selectedPoints.has_value())
                selectedPoints->points = { envelope.points[(size_t) moved] };

            SessionEdits::setEnvelope (next, next.tracks[(size_t) dragEnvelope.track].id, dragEnvelope.parameter, std::move (envelope));
            break;
        }
        case Drag::compTake:
        {
            const auto frame = torq::jlimit (dragClip.position, dragClip.getEnd(), snapped (frameForX ((float) p.x), 0, false));
            SessionEdits::compTake (next, dragClip.id, dragTake, torq::jmin (dragFrame, frame), torq::jmax (dragFrame, frame));
            break;
        }
        case Drag::clipGain:
        {
            // Up is louder, in steps of 0.1 dB.
            const auto change = (float) (e.getMouseDownY() - p.y) * clipGainPerPixel;
            SessionEdits::setClipGain (next, dragClip.id, std::round ((dragClip.gainDb + change) * 10.0f) / 10.0f);
            break;
        }
        case Drag::marker:
        {
            if (! torq::isPositiveAndBelow (dragMarker, (int) next.markers.size()))
                break;

            auto& m = next.markers[(size_t) dragMarker];
            auto start = torq::jmax ((torq::int64) 0, frameForX ((float) p.x) - dragMarkerGrab);

            if (snapping)
            {
                // Either edge of a region may snap; against the session as it was, without this marker.
                auto targets = snapTargets (0, false);
                targets.ignoreMarker = dragMarker;
                start = torq::jmax ((torq::int64) 0, start + SessionSnap::snapSpan (*state, { start, start + m.length }, snapTolerance(), targets));
            }

            m.start = start;
            setCursor (start);
            setTimeSelection (m.isRegion() ? torq::Range<torq::int64> (start, m.getEnd()) : torq::Range<torq::int64>());
            break;
        }
        case Drag::none:
        case Drag::brushPattern:
        case Drag::range:
        case Drag::rubberBand:
        case Drag::scrub:
        case Drag::stretchStart:
        case Drag::stretchEnd:
        case Drag::stretchNotesStart:
        case Drag::stretchNotesEnd:
        case Drag::drawNotes:
        case Drag::listWidth:
        case Drag::loopNew:
        case Drag::loopMove:
        case Drag::loopStart:
        case Drag::loopEnd:
        case Drag::sectionNew:
        case Drag::sectionMove:
        case Drag::sectionStart:
        case Drag::sectionEnd:
        case Drag::warpMarker:
            break;
    }

    if (crossfading && (drag == Drag::move || drag == Drag::trimStart || drag == Drag::trimEnd))
    {
        SessionEdits::crossfade (next, dragClip.id);

        if (drag == Drag::move)
            for (auto& c : dragGroup)
                SessionEdits::crossfade (next, c.id);
    }

    if (crossfading && drag == Drag::moveNotes)
        for (auto& c : dragGroup)
            SessionEdits::crossfade (next, c.id);

    // The automation under the moved clips goes with them (a copy leaves it where it was).
    if (drag == Drag::move || drag == Drag::moveNotes)
    {
        std::vector<torq::uint32> moved { drag == Drag::move ? dragClip.id : dragNoteClip.id };

        for (auto& c : dragGroup)
            moved.push_back (c.id);

        for (auto& c : dragNoteGroup)
            moved.push_back (c.id);

        SessionEdits::carryAutomation (next, *engine.session.getState(), moved);
    }

    // With Option held (pressed before the drag or during it), the clips are copied: they stay
    // where they were, and copies go where the drag has taken them.
    copiedByDrag.clear();
    copiedNotesByDrag.clear();

    if (drag == Drag::move || drag == Drag::moveNotes)
    {
        if (e.mods.isAltDown())
            next = withDragCopies (next);

        setMouseCursor (e.mods.isAltDown() ? torq::MouseCursor::CopyingCursor : torq::MouseCursor::DraggingHandCursor);
    }

    preview = std::move (next);
    rebuildHeaders();
    repaint();
}

SessionState MultitrackView::withDragCopies (const SessionState& moved)
{
    // The session as it was, with a copy of each dragged clip placed where the move put it.
    auto next = *engine.session.getState();
    std::vector<torq::uint32> audio, notes;

    if (drag == Drag::move)
        audio.push_back (dragClip.id);
    else
        notes.push_back (dragNoteClip.id);

    for (auto& c : dragGroup)
        audio.push_back (c.id);

    for (auto& c : dragNoteGroup)
        notes.push_back (c.id);

    for (const auto id : audio)
        if (const auto where = moved.findClip (id))
        {
            const auto& clip = moved.tracks[(size_t) where->first].clips[(size_t) where->second];
            copiedByDrag.push_back (SessionEdits::placeClip (next, where->first, clip, clip.position));
        }

    for (const auto id : notes)
        if (const auto where = moved.findNoteClip (id))
        {
            const auto& clip = moved.tracks[(size_t) where->first].noteClips[(size_t) where->second];
            copiedNotesByDrag.push_back (SessionEdits::placeNoteClip (next, where->first, clip, clip.position));
        }

    if (crossfading)
        for (const auto id : copiedByDrag)
            SessionEdits::crossfade (next, id);

    return next;
}

void MultitrackView::mouseUp (const torq::MouseEvent&)
{
    if (drag == Drag::warpMarker)
    {
        drag = Drag::none;
        dragWarpClip = 0;
        dragWarp = -1;
        repaint();
        return;
    }

    if (drag == Drag::brushPattern)
    {
        drag = Drag::none;
        brushLastFrame = -1;
        return;
    }

    if (drag == Drag::sectionNew || drag == Drag::sectionMove || drag == Drag::sectionStart || drag == Drag::sectionEnd)
    {
        const auto to = std::exchange (sectionPreview, std::nullopt);
        const auto kind = std::exchange (drag, Drag::none);
        const auto id = dragSection;
        setMouseCursor (torq::MouseCursor::NormalCursor);

        if (to.has_value() && ! to->isEmpty())
        {
            if (kind == Drag::sectionNew)
                editSession ("Add Section", [to] (SessionState& n) { return SessionEdits::addSection (n, to->getStart(), to->getEnd()) != 0; });
            else if (kind == Drag::sectionMove)
                editSession (sectionCopy ? "Copy Section" : "Move Section", [id, to, copy = sectionCopy] (SessionState& n) { return SessionEdits::moveSection (n, id, to->getStart(), copy); });
            else
                editSession ("Size Section", [id, to] (SessionState& n) { return SessionEdits::resizeSection (n, id, to->getStart(), to->getEnd()); });
        }

        repaint();
        return;
    }

    if (drag == Drag::listWidth)
    {
        drag = Drag::none;

        if (onListWidthChanged != nullptr)
            onListWidthChanged (listWidth);

        return;
    }

    if (drag == Drag::scrub)
        engine.getPlayer().getScrubber().stop();

    if (drag == Drag::loopNew || drag == Drag::loopMove || drag == Drag::loopStart || drag == Drag::loopEnd)
    {
        // A plain click on the body of an existing loop bar toggles Loop Playback on/off.
        if (drag == Drag::loopMove && ! loopDragMoved && ! loopDragFromBarRuler)
        {
            loopPreview.reset();
            drag = Drag::none;
            if (onSetLoopPlayback != nullptr)
            {
                const bool on = isLoopPlaybackOn != nullptr && isLoopPlaybackOn();
                onSetLoopPlayback (! on);
            }
            repaint();
            return;
        }

        // A click without a drag leaves the loop as it was; an end dragged onto the other clears it;
        // drawing a fresh loop automatically turns Loop Playback on.
        if (const auto to = std::exchange (loopPreview, std::nullopt); to.has_value() && (drag != Drag::loopNew || ! to->isEmpty()))
        {
            engine.session.setLoop (*to);
            changeListenerCallback (&engine.session);
            if (! to->isEmpty() && drag == Drag::loopNew && onSetLoopPlayback != nullptr)
                onSetLoopPlayback (true);
        }

        loopDragMoved = false;
        loopDragFromBarRuler = false;
        drag = Drag::none;
        repaint();
        return;
    }

    if ((drag == Drag::stretchStart || drag == Drag::stretchEnd) && ! stretchTo.isEmpty())
    {
        const auto to = std::exchange (stretchTo, {});

        if (to.getLength() != dragClip.length && onStretchClip != nullptr)
            onStretchClip (dragClip.id, (double) to.getLength() / (double) dragClip.length, drag == Drag::stretchStart);

        repaint();
    }

    if ((drag == Drag::stretchNotesStart || drag == Drag::stretchNotesEnd) && ! stretchTo.isEmpty())
    {
        const auto to = std::exchange (stretchTo, {});

        if (to.getLength() != dragNoteClip.length)
        {
            auto next = *engine.session.getState();

            if (SessionEdits::stretchNoteClip (next, dragNoteClip.id, (double) to.getLength() / (double) dragNoteClip.length, drag == Drag::stretchNotesStart))
                engine.session.apply (std::move (next), "Stretch Notes");
        }

        repaint();
    }

    // A drawn note clip: from where the drag began to where it ended, on the track it was drawn on.
    if (drag == Drag::drawNotes)
    {
        const auto span = torq::Range<torq::int64>::between (drawStart, drawEnd);

        if (! span.isEmpty())
        {
            NoteClip clip;
            clip.name = "Notes";
            clip.length = span.getLength();
            auto next = *engine.session.getState();
            const auto id = SessionEdits::placeNoteClip (next, drawTrack, clip, span.getStart());
            engine.session.apply (std::move (next), "Draw Notes");
            selectNoteClip (id);
        }

        drawTrack = -1;
        repaint();
    }

    if (preview.has_value())
    {
        auto next = std::move (*preview);
        preview.reset();
        MarkerEdits::sort (next.markers);
        auto description = dragDescription;

        // An Option-drag made copies: they are the selection now, as after Duplicate.
        if (const auto copies = copiedByDrag.size() + copiedNotesByDrag.size(); copies > 0)
        {
            selectedClips = { copiedByDrag.begin(), copiedByDrag.end() };
            selectedClip = copiedByDrag.empty() ? 0 : copiedByDrag.front();
            selectedNoteClips = { copiedNotesByDrag.begin(), copiedNotesByDrag.end() };
            selectedNoteClip = copiedNotesByDrag.empty() ? 0 : copiedNotesByDrag.front();
            description = copies > 1 ? "Copy " + torq::String ((int) copies) + " Clips"
                        : copiedByDrag.size() == 1 ? torq::String ("Copy Clip") : torq::String ("Copy Notes");
        }

        copiedByDrag.clear();
        copiedNotesByDrag.clear();
        engine.session.apply (std::move (next), description);
    }

    if (drag == Drag::rubberBand)
    {
        rubberBand = {};
        repaint();

        if (onSelectionChanged != nullptr)
            onSelectionChanged();
    }

    drag = Drag::none;
}

namespace
{
    /** The pointer over an envelope or clip gain point while Option is held: the point with a
        red minus beside it, so it is plain that a click deletes it. Its hot spot is the point. */
    const torq::MouseCursor& deletePointCursor()
    {
        static const torq::MouseCursor cursor = []
        {
            constexpr float scale = 2.0f, size = 24.0f;
            torq::Image image (torq::Image::ARGB, (int) (size * scale), (int) (size * scale), true);
            torq::Graphics g (image);
            g.addTransform (torq::AffineTransform::scale (scale));

            const auto dot = torq::Rectangle<float> (9.0f, 9.0f).withCentre ({ 8.0f, 8.0f });
            g.setColour (torq::Colours::black);
            g.fillEllipse (dot.expanded (1.5f));
            g.setColour (torq::Colours::white);
            g.fillEllipse (dot);

            const auto badge = torq::Rectangle<float> (11.0f, 11.0f).withCentre ({ 17.0f, 17.0f });
            g.setColour (torq::Colours::black);
            g.fillEllipse (badge.expanded (1.5f));
            g.setColour (torq::Colour (0xffe5484d));
            g.fillEllipse (badge);
            g.setColour (torq::Colours::white);
            g.fillRoundedRectangle (torq::Rectangle<float> (6.5f, 2.0f).withCentre (badge.getCentre()), 1.0f);

            return torq::MouseCursor (torq::ScaledImage (image, scale), { 8, 8 });
        }();

        return cursor;
    }
}

const torq::MouseCursor& MultitrackView::getDeletePointCursor()
{
    return deletePointCursor();
}

void MultitrackView::modifierKeysChanged (const torq::ModifierKeys& mods)
{
    // Holding or letting go of Option changes what a click on a point does, so the pointer
    // follows it without the mouse having to move.
    if (isMouseOver() && drag == Drag::none)
    {
        const auto at = getMouseXYRelative().toFloat();
        const auto now = torq::Time::getCurrentTime();
        mouseMove ({ torq::Desktop::getInstance().getMainMouseSource(), at, mods, torq::MouseInputSource::defaultPressure,
                     torq::MouseInputSource::defaultOrientation, torq::MouseInputSource::defaultRotation,
                     torq::MouseInputSource::defaultTiltX, torq::MouseInputSource::defaultTiltY,
                     this, this, now, at, now, 0, false });
    }
}

void MultitrackView::mouseMove (const torq::MouseEvent& e)
{
    auto cursorShape = torq::MouseCursor::NormalCursor;
    const auto p = e.getPosition();
    // Option deletes points with the tools that reach them (the others take the click first), and copies clips it drags.
    const auto optionHeld = e.mods.isAltDown() && (tool == Tool::select || tool == Tool::stretch);

    if (overListEdge (p))
    {
        setMouseCursor (torq::MouseCursor::LeftRightResizeCursor);
        return;
    }

    if (p.x >= listWidth && p.y < loopStripHeight)
    {
        const auto at = loopDragAt (p);
        if (at == Drag::loopNew)
        {
            const auto map = shown().tempoMap();
            const auto bar = torq::jmax ((torq::int64) 0, map.barAt (torq::jmax ((torq::int64) 0, frameForX ((float) p.x))));
            const torq::Range<torq::int64> nextHover (map.barFrame (bar), map.barFrame (bar + 1));
            if (! loopHoverRange.has_value() || *loopHoverRange != nextHover)
            {
                loopHoverRange = nextHover;
                repaint (listWidth, 0, getWidth() - listWidth, loopStripHeight);
            }
        }
        else if (loopHoverRange.has_value())
        {
            loopHoverRange.reset();
            repaint (listWidth, 0, getWidth() - listWidth, loopStripHeight);
        }
        setMouseCursor (at == Drag::loopStart || at == Drag::loopEnd ? torq::MouseCursor::LeftRightResizeCursor
                        : at == Drag::loopMove ? torq::MouseCursor::DraggingHandCursor : torq::MouseCursor::CrosshairCursor);
        return;
    }
    if (loopHoverRange.has_value())
    {
        loopHoverRange.reset();
        repaint (listWidth, 0, getWidth() - listWidth, loopStripHeight);
    }

    const auto overNotes = noteClipAt (p).has_value() && ! clipAt (p).has_value();
    const auto t = trackAt (p.y);
    const auto overLane = p.x >= listWidth && p.y >= rulerHeight && (t >= (int) shown().tracks.size() || (t >= 0 && shown().tracks[(size_t) t].takesNoteClips()));

    if (markerAt (p) >= 0)
    {
        cursorShape = torq::MouseCursor::DraggingHandCursor;
    }
    else if (const auto envelope = envelopeAt (p))
    {
        // With Option held a click deletes the point, or does nothing on the line.
        if (optionHeld)
        {
            setMouseCursor (envelope->point >= 0 ? deletePointCursor() : torq::MouseCursor (torq::MouseCursor::NormalCursor));
            return;
        }

        cursorShape = envelope->point >= 0 ? torq::MouseCursor::DraggingHandCursor : torq::MouseCursor::CrosshairCursor;
    }
    else if (const auto gain = clipGainAt (p))
    {
        if (optionHeld)
        {
            setMouseCursor (gain->point >= 0 ? deletePointCursor() : torq::MouseCursor (torq::MouseCursor::NormalCursor));
            return;
        }

        cursorShape = gain->point >= 0 ? torq::MouseCursor::DraggingHandCursor : torq::MouseCursor::CrosshairCursor;
    }
    else if (const auto notes = noteClipAt (p); notes.has_value() && ! clipAt (p).has_value())
    {
        const auto r = noteClipBounds (notes->first, shown().tracks[(size_t) notes->first].noteClips[(size_t) notes->second]);
        cursorShape = r.getWidth() > 3 * edgeGrab && (p.x <= r.getX() + edgeGrab || p.x >= r.getRight() - edgeGrab)
                          ? torq::MouseCursor::LeftRightResizeCursor
                      : optionHeld ? torq::MouseCursor::CopyingCursor   // Option-drag copies
                                 : torq::MouseCursor::DraggingHandCursor;
    }
    else if (const auto xf = crossfadeDragAt (p))
    {
        cursorShape = xf->second == Drag::crossfadeLength ? torq::MouseCursor::LeftRightResizeCursor : torq::MouseCursor::DraggingHandCursor;
    }
    else if (const auto hit = clipAt (p))
    {
        const auto& clip = shown().tracks[(size_t) hit->first].clips[(size_t) hit->second];
        const auto r = clipBounds (hit->first, clip);
        cursorShape = clip.locked ? torq::MouseCursor::NormalCursor
                    : e.mods.isCommandDown() ? torq::MouseCursor::UpDownResizeCursor
                    : fadeHandleAt (p, hit->first, clip) != Drag::none
                          || (r.getWidth() > 3 * edgeGrab && (p.x <= r.getX() + edgeGrab || p.x >= r.getRight() - edgeGrab))
                          ? torq::MouseCursor::LeftRightResizeCursor
                    : optionHeld ? torq::MouseCursor::CopyingCursor   // Option-drag copies
                               : torq::MouseCursor::DraggingHandCursor;
    }

    // The tools say what a click would do: Split and Draw a crosshair where they act, Glue a hand
    // over a note clip, Range a text cursor over the lanes.
    if (tool == Tool::range && p.x >= listWidth && p.y >= rulerHeight)
        cursorShape = torq::MouseCursor::IBeamCursor;
    else if (tool == Tool::mute && (overNotes || clipAt (p).has_value()))
        cursorShape = torq::MouseCursor::PointingHandCursor;
    else if (tool == Tool::split && (overNotes || clipAt (p).has_value() || (overLane && e.mods.isShiftDown())))
        cursorShape = torq::MouseCursor::CrosshairCursor;
    else if (tool == Tool::glue && overNotes)
        cursorShape = torq::MouseCursor::PointingHandCursor;
    else if (tool == Tool::draw && overLane && ! overNotes && ! clipAt (p).has_value())
        cursorShape = torq::MouseCursor::CrosshairCursor;

    setMouseCursor (cursorShape);
}

void MultitrackView::mouseExit (const torq::MouseEvent&)
{
    if (loopHoverRange.has_value())
    {
        loopHoverRange.reset();
        repaint (listWidth, 0, getWidth() - listWidth, loopStripHeight);
    }
    setMouseCursor (torq::MouseCursor::NormalCursor);
}

void MultitrackView::setTool (Tool t)
{
    if (tool == t)
        return;

    tool = t;
    drag = Drag::none;
    stretchTo = {};
    drawTrack = -1;
    repaint();
}

void MultitrackView::splitAt (torq::Point<int> p, bool everyTrack)
{
    auto next = *engine.session.getState();
    const auto frame = snapped (frameForX ((float) p.x), 0, false);

    if (everyTrack)
    {
        splitAllTracksAt (frame);
        return;
    }

    if (const auto hit = noteClipAt (p); hit.has_value() && ! clipAt (p).has_value())
    {
        const auto id = next.tracks[(size_t) hit->first].noteClips[(size_t) hit->second].id;
        selectNoteClip (id);
        selectTrack (hit->first);

        if (SessionEdits::splitNoteClip (next, id, frame))
            engine.session.apply (std::move (next), "Split Notes");

        return;
    }

    if (const auto hit = clipAt (p))
    {
        const auto& clip = next.tracks[(size_t) hit->first].clips[(size_t) hit->second];
        const auto id = clip.id;
        const auto at = toZeroCrossing (clip, frame);
        selectClip (id, false);
        selectedClip = id;
        selectTrack (hit->first);

        if (! clip.locked && SessionEdits::splitClip (next, id, at))
            engine.session.apply (std::move (next), "Split Clip");
    }
}

torq::uint32 MultitrackView::nextNoteClip (torq::uint32 clipId) const
{
    const auto where = shown().findNoteClip (clipId);

    if (! where.has_value())
        return 0;

    const auto& clips = shown().tracks[(size_t) where->first].noteClips;
    const auto& clip = clips[(size_t) where->second];
    const NoteClip* next = nullptr;

    for (auto& c : clips)
        if (c.id != clip.id && (c.position > clip.position || (c.position == clip.position && c.id > clip.id))
            && (next == nullptr || c.position < next->position || (c.position == next->position && c.id < next->id)))
            next = &c;

    return next != nullptr ? next->id : 0;
}

void MultitrackView::mergeWithNext (torq::uint32 clipId)
{
    const auto other = nextNoteClip (clipId);

    if (other == 0)
        return;

    auto next = *engine.session.getState();

    if (SessionEdits::mergeNoteClips (next, clipId, other))
    {
        engine.session.apply (std::move (next), "Merge Notes");
        selectNoteClip (clipId);
    }
}

void MultitrackView::mouseDoubleClick (const torq::MouseEvent& e)
{
    const auto p = e.getPosition();

    // Double-click in the Loop Strip: clears an existing loop, or drops a 1-bar loop on an empty bar.
    if (p.x >= listWidth && p.y < loopStripHeight)
    {
        const auto at = loopDragAt (p);
        if (at != Drag::loopNew)
        {
            clearLoop();
        }
        else
        {
            const auto map = shown().tempoMap();
            const auto bar = torq::jmax ((torq::int64) 0, map.barAt (torq::jmax ((torq::int64) 0, frameForX ((float) p.x))));
            setLoopRange ({ map.barFrame (bar), map.barFrame (bar + 1) }, true);
        }
        return;
    }

    if (const auto index = markerAt (p); index >= 0)
    {
        renameMarker (index);
        return;
    }

    if (const auto id = sectionAt (p); id != 0)
    {
        renameSection (id);
        return;
    }

    // An empty spot in the marker lane: a new marker there.
    if (p.x >= listWidth && p.y >= timeRulerHeight && p.y < arrangerTop)
    {
        addMarkerAt (snapped (frameForX ((float) p.x), 0, true));
        return;
    }

    if (envelopeAt (p).has_value() || clipGainAt (p).has_value())
        return;

    // A linked pattern clip opens in the Pattern Editor; a standalone note clip opens in the piano roll.
    if (const auto hit = noteClipAt (p); hit.has_value() && ! clipAt (p).has_value())
    {
        const auto& nc = shown().tracks[(size_t) hit->first].noteClips[(size_t) hit->second];
        if (nc.isPattern() && onOpenPattern != nullptr)
        {
            onOpenPattern (nc.patternId);
            return;
        }

        if (onOpenNotes != nullptr)
        {
            onOpenNotes (nc.id);
            return;
        }
    }

    // Double-clicking a live mirrored pattern clip on an expanded instrument lane opens that exact
    // pattern + channel straight in the Pattern Editor's Piano Roll / Drum Grid.
    if (const auto mir = mirroredPatternAt (p); mir.has_value())
    {
        if (onOpenPatternChannel != nullptr)
            onOpenPatternChannel (mir->first, mir->second);
        else if (onOpenPattern != nullptr)
            onOpenPattern (mir->first);
        return;
    }

    // A crossfade opens in the crossfade editor; the rest of a clip, in place in the editor.
    if (const auto xf = crossfadeDragAt (p); xf.has_value() && onEditCrossfades != nullptr)
    {
        onEditCrossfades ({ xf->first });
        return;
    }

    // Two clips overlapping without a crossfade: a double-click there makes the overlap one and opens it.
    if (const auto pair = overlapAt (p); pair.has_value() && onEditCrossfades != nullptr)
    {
        if (const auto why = crossfadeOverlap (pair->first, pair->second, true); why.isNotEmpty())
            torq::AlertWindow::showMessageBoxAsync (torq::MessageBoxIconType::WarningIcon, "Crossfade Clips", why);

        return;
    }

    if (const auto hit = clipAt (p); hit.has_value() && onEditClip != nullptr)
    {
        const auto& clip = shown().tracks[(size_t) hit->first].clips[(size_t) hit->second];

        if (fadeHandleAt (p, hit->first, clip) == Drag::none)
            onEditClip (clip.id);
    }
}

void MultitrackView::mouseWheelMove (const torq::MouseEvent& e, const torq::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown())
        zoomAround (e.position.x, std::pow (2.0, (double) -wheel.deltaY * 2.0));
    else if (e.mods.isAltDown() && wheel.deltaY != 0.0f)
    {
        wheelHeightAccum += (double) wheel.deltaY * 72.0;
        const auto dh = (int) wheelHeightAccum;
        if (dh != 0)
        {
            wheelHeightAccum -= (double) dh;
            const auto& tracks = shown().tracks;
            const int hovered = trackAt (e.y);
            const torq::uint32 targetId = (! e.mods.isShiftDown() && torq::isPositiveAndBelow (hovered, (int) tracks.size()))
                                              ? tracks[(size_t) hovered].id
                                              : (! e.mods.isShiftDown() && selectedTrackId != 0 ? selectedTrackId : 0u);
            if (targetId != 0)
            {
                const auto prev = getTrackHeight (targetId);
                setTrackHeight (targetId, prev + dh);
                if (getTrackHeight (targetId) == prev)
                    wheelHeightAccum = 0.0;
            }
            else
            {
                const auto prev = laneHeight;
                setLaneHeight (laneHeight + dh);
                if (laneHeight == prev)
                    wheelHeightAccum = 0.0;
                else if (onLaneHeightChanged != nullptr)
                    onLaneHeightChanged (laneHeight);
            }
        }
    }
    else if (std::abs (wheel.deltaX) > std::abs (wheel.deltaY) * 1.35f)
        setView (viewStart - (double) wheel.deltaX * timelineArea().getWidth() * framesPerPixel * 0.5, framesPerPixel);
    else if (e.mods.isShiftDown() && wheel.deltaY != 0.0f)
        setView (viewStart - (double) wheel.deltaY * timelineArea().getWidth() * framesPerPixel * 0.5, framesPerPixel);
    else if (wheel.deltaY != 0.0f)
    {
        wheelScrollAccumY -= (double) wheel.deltaY * 200.0;
        const auto dy = (int) wheelScrollAccumY;
        if (dy != 0)
        {
            wheelScrollAccumY -= (double) dy;
            const auto prev = scrollY;
            vScroll.setCurrentRangeStart ((double) (scrollY + dy));   // calls scrollBarMoved
            if (scrollY == prev)
                wheelScrollAccumY = 0.0;
        }
    }
    else if (wheel.deltaX != 0.0f)
    {
        setView (viewStart - (double) wheel.deltaX * timelineArea().getWidth() * framesPerPixel * 0.5, framesPerPixel);
    }
}

void MultitrackView::mouseMagnify (const torq::MouseEvent& e, float scaleFactor)
{
    if (scaleFactor > 0.0f)
        zoomAround (e.position.x, 1.0 / (double) scaleFactor);
}

//==============================================================================
bool MultitrackView::isInterestedInFileDrag (const torq::StringArray& files)
{
    for (auto& path : files)
        if (engine.formatManager.findFormatForFileExtension (torq::File (path).getFileExtension()) != nullptr
            || SequenceFile::isSequenceOrKit (torq::File (path)))
            return true;

    return false;
}

std::optional<torq::int64> MultitrackView::pointMarkerNear (float x) const
{
    std::optional<torq::int64> nearest;
    auto best = markerReach;

    for (auto& m : shown().markers)
        if (const auto off = std::abs (xForFrame (m.start) - x); ! m.isRegion() && off <= best)
        {
            best = off;
            nearest = m.start;
        }

    return nearest;
}

void MultitrackView::filesDropped (const torq::StringArray& files, int x, int y)
{
    // Sequences go in as note clips with their voices; the rest as before.
    torq::StringArray rest;

    for (auto& path : files)
    {
        if (SequenceFile::isSequenceOrKit (torq::File (path)))
        {
            if (onSequenceDropped != nullptr)
                onSequenceDropped (torq::File (path), trackAt (y), x < listWidth ? 0 : snapped (frameForX ((float) x)), ! torq::ModifierKeys::currentModifiers.isAltDown());
        }
        else
            rest.add (path);
    }

    if (rest.isEmpty())
        return;

    if (const auto marker = x >= listWidth ? pointMarkerNear ((float) x) : std::nullopt; marker.has_value() && onFilesSpotted != nullptr)
        onFilesSpotted (rest, trackAt (y), *marker);
    else if (onFilesDropped != nullptr)
        onFilesDropped (rest, trackAt (y), x < listWidth ? 0 : snapped (frameForX ((float) x)));
}

bool MultitrackView::isInterestedInDragSource (const SourceDetails& details)
{
    return FilesPanel::rowOfDrag (details.description) >= 0
        || SequenceLibraryView::fileOfDrag (details.description) != torq::File()
        || PatternPickerView::patternIdOfDrag (details.description) != 0
        || PatternPickerView::projectPatternOfDrag (details.description).isValid();
}

void MultitrackView::itemDragMove (const SourceDetails& details)
{
    const auto patId = PatternPickerView::patternIdOfDrag (details.description);

    if (patId != 0)
    {
        const auto x = details.localPosition.x;
        patternDropId = patId;
        patternDropTrack = trackAt (details.localPosition.y);
        patternDropFrame = x < listWidth ? 0 : snappedToGrid (torq::jmax ((torq::int64) 0, frameForX ((float) x)));
        repaint();
    }
}

void MultitrackView::itemDragExit (const SourceDetails&)
{
    if (patternDropId != 0)
    {
        patternDropId = 0;
        repaint();
    }
}

void MultitrackView::itemDropped (const SourceDetails& details)
{
    const auto row = FilesPanel::rowOfDrag (details.description);
    const auto x = details.localPosition.x;

    if (patternDropId != 0)
    {
        patternDropId = 0;
        repaint();
    }

    if (const auto patId = PatternPickerView::patternIdOfDrag (details.description); patId != 0)
    {
        const auto track = trackAt (details.localPosition.y);
        const auto frame = x < listWidth ? 0 : snappedToGrid (torq::jmax ((torq::int64) 0, frameForX ((float) x)));

        if (onPatternDropped != nullptr)
        {
            onPatternDropped (patId, track, frame);
        }
        else
        {
            auto next = *engine.session.getState();
            if (const auto id = SessionEdits::placePattern (next, patId, track, frame); id != 0)
            {
                engine.session.apply (std::move (next), "Drop Pattern");
                selectNoteClip (id, false);
            }
        }
        return;
    }

    if (const auto projPat = PatternPickerView::projectPatternOfDrag (details.description); projPat.isValid() && onProjectPatternDropped != nullptr)
    {
        const auto track = trackAt (details.localPosition.y);
        const auto frame = x < listWidth ? 0 : snappedToGrid (torq::jmax ((torq::int64) 0, frameForX ((float) x)));
        onProjectPatternDropped (projPat.sessionFile, projPat.patternIndex, track, frame);
        return;
    }

    if (row >= 0 && onOpenFileDropped != nullptr)
        onOpenFileDropped (row, trackAt (details.localPosition.y), x < listWidth ? 0 : snapped (frameForX ((float) x)));

    if (const auto sequence = SequenceLibraryView::fileOfDrag (details.description); sequence != torq::File() && onSequenceDropped != nullptr)
        onSequenceDropped (sequence, trackAt (details.localPosition.y), x < listWidth ? 0 : snapped (frameForX ((float) x)),
                           ! torq::ModifierKeys::currentModifiers.isAltDown());
}
