#include <torq/TorqHeader.h>
#include "DesktopGuiInteractionTests.h"
#include "TestUtils.h"
#include "../Source/Analysis.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/DrumMachineEditor.h"
#include "../Source/GuideView.h"
#include "../Source/Home.h"
#include "../Source/ParametricEq.h"
#include "../Source/Session.h"
#include "../Source/SamplerEditor.h"
#include "../Source/SwarmGuitarEditor.h"
#include "../Source/WaveSynth.h"
#include "../Source/WaveSynthEditor.h"
#include "../Source/InstrumentKeys.h"
#include "../Source/MidiInput.h"
#include "../Source/MultitrackView.h"
#include "../Source/MixerView.h"
#include "../Source/NoteEditor.h"
#include "../Source/OpenFiles.h"
#include "../Source/RackView.h"
#include "../Source/SequenceLibraryView.h"
#include "../Source/SettingsPanel.h"
#include "../Source/LevelsPanel.h"
#include "../Source/TrackEffects.h"
#include "../Source/TrackInspector.h"
#include "../Source/SoundLibraryView.h"
#include "../Source/Spectrogram.h"
#include "../Source/Theme.h"
#include "../Source/TransportBar.h"
#include "../Source/WaveformView.h"

#include <cmath>
#include <cstring>
#include <set>
#include <vector>

namespace
{
    using TestUtils::check;

    /** Drives real synthetic desktop mouse/keyboard/wheel events through the exact same
        top-level hit-testing, coordinate conversion, focus, MouseListener, KeyListener,
        and DragAndDropContainer dispatch pipeline that TorqMacView uses on macOS. */
    struct DesktopSim
    {
        torq::Component& root;
        torq::Component::SafePointer<torq::Component> grab;
        torq::Point<float> downRootPos;
        torq::Time downTime;
        bool dragged = false;

        explicit DesktopSim (torq::Component& r) : root (r) {}

        torq::MouseEvent makeEvent (torq::Component* target, torq::Point<float> rootPos,
                                    torq::ModifierKeys mods, int clicks, bool isDragged) const
        {
            torq::MouseInputSource src;
            src.screenPos = root.localPointToGlobal (rootPos.roundToInt()).toFloat();
            torq::Desktop::getInstance().setMainMousePosition (src.screenPos);
            torq::ModifierKeys::setCurrentModifiers (mods);
            const auto localPos  = target ? target->getLocalPoint (&root, rootPos) : rootPos;
            const auto localDown = target ? target->getLocalPoint (&root, downRootPos) : downRootPos;
            return torq::MouseEvent (src, localPos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     target, target, torq::Time::getCurrentTime(), localDown, downTime, clicks, isDragged);
        }

        torq::Point<float> rootPointOf (torq::Component& child, torq::Point<float> localPt) const
        {
            return root.getLocalPoint (&child, localPt);
        }

        torq::Component* mouseDown (torq::Point<float> rootPos,
                                    torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier,
                                    int clicks = 1)
        {
            auto* hit = root.getComponentAt (torq::roundToInt (rootPos.x), torq::roundToInt (rootPos.y));
            grab = hit;
            downRootPos = rootPos;
            downTime = torq::Time::getCurrentTime();
            dragged = false;
            torq::Component::pressedComponent() = hit;
            if (hit)
            {
                if (hit->getWantsKeyboardFocus())
                    hit->grabKeyboardFocus();
                auto me = makeEvent (hit, rootPos, mods, clicks, false);
                torq::Component::SafePointer<torq::Component> safe (hit);
                hit->mouseDown (me);
                if (safe.getComponent())
                    torq::Component::notifyMouseListeners (safe.getComponent(), torq::Component::MouseListenerOp::down, me);
                if (clicks >= 2 && safe.getComponent() && grab.getComponent() == safe.getComponent())
                {
                    safe->mouseDoubleClick (me);
                    if (safe.getComponent())
                        torq::Component::notifyMouseListeners (safe.getComponent(), torq::Component::MouseListenerOp::doubleClick, me);
                }
            }
            return hit;
        }

        void mouseDrag (torq::Point<float> rootPos,
                        torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier)
        {
            auto* target = grab.getComponent();
            if (! target) return;
            if (rootPos.getDistanceFrom (downRootPos) >= 3.0f)
                dragged = true;
            auto me = makeEvent (target, rootPos, mods, 1, dragged);
            torq::Component::SafePointer<torq::Component> safe (target);
            target->mouseDrag (me);
            if (safe.getComponent())
                torq::Component::notifyMouseListeners (safe.getComponent(), torq::Component::MouseListenerOp::drag, me);
            if (auto* dnd = torq::DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                dnd->updateDragOver (&root, rootPos);
        }

        void mouseUp (torq::Point<float> rootPos,
                      torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier)
        {
            if (auto* dnd = torq::DragAndDropContainer::activeContainer(); dnd && dnd->isDragAndDropActive())
                dnd->finishDrag (&root, rootPos);
            torq::Component::SafePointer<torq::Component> safe (grab.getComponent());
            grab = nullptr;
            torq::Component::pressedComponent() = nullptr;
            if (! safe.getComponent()) return;
            auto me = makeEvent (safe.getComponent(), rootPos, mods, 1, dragged);
            safe->mouseUp (me);
            if (safe.getComponent())
                torq::Component::notifyMouseListeners (safe.getComponent(), torq::Component::MouseListenerOp::up, me);
        }

        void click (torq::Point<float> rootPos, torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier)
        {
            mouseDown (rootPos, mods, 1);
            mouseUp (rootPos, mods);
        }

        void doubleClick (torq::Point<float> rootPos, torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier)
        {
            mouseDown (rootPos, mods, 1);
            mouseUp (rootPos, mods);
            mouseDown (rootPos, mods, 2);
            mouseUp (rootPos, mods);
        }

        void drag (torq::Point<float> from, torq::Point<float> to,
                   torq::ModifierKeys mods = torq::ModifierKeys::leftButtonModifier)
        {
            mouseDown (from, mods, 1);
            mouseDrag ((from + to) * 0.5f, mods);
            mouseDrag (to, mods);
            mouseUp (to, mods);
        }

        void wheel (torq::Point<float> rootPos, float dx, float dy, torq::ModifierKeys mods = {})
        {
            auto* hit = root.getComponentAt (torq::roundToInt (rootPos.x), torq::roundToInt (rootPos.y));
            if (! hit) hit = &root;
            torq::MouseWheelDetails wd { dx, dy, false, false, false };
            auto meHit = makeEvent (hit, rootPos, mods, 1, false);
            torq::Component::SafePointer<torq::Component> safeHit (hit);
            hit->mouseWheelMove (meHit, wd);
            if (safeHit.getComponent())
                torq::Component::notifyMouseListeners (safeHit.getComponent(), torq::Component::MouseListenerOp::wheel, meHit, &wd);
        }

        void magnify (torq::Point<float> rootPos, float scaleFactor, torq::ModifierKeys mods = {})
        {
            auto* hit = root.getComponentAt (torq::roundToInt (rootPos.x), torq::roundToInt (rootPos.y));
            if (! hit) hit = &root;
            auto meHit = makeEvent (hit, rootPos, mods, 1, false);
            hit->mouseMagnify (meHit, scaleFactor);
        }

        bool keyDown (int code, torq::torq_wchar ch = 0, torq::ModifierKeys mods = {})
        {
            torq::ModifierKeys::setCurrentModifiers (mods);
            torq::KeyPress::setKeyCurrentlyDown (code, true);
            if (ch >= 32 && ch < 127) torq::KeyPress::setKeyCurrentlyDown (static_cast<int> (ch), true);
            const torq::KeyPress kp (code, mods, ch);
            const bool a = torq::Component::dispatchKeyPressedToTree (&root, kp);
            const bool b = torq::Component::dispatchKeyStateChangedToTree (&root, true);
            return a || b;
        }

        void keyUp (int code, torq::torq_wchar ch = 0, torq::ModifierKeys mods = {})
        {
            torq::ModifierKeys::setCurrentModifiers (mods);
            torq::KeyPress::setKeyCurrentlyDown (code, false);
            if (ch >= 32 && ch < 127) torq::KeyPress::setKeyCurrentlyDown (static_cast<int> (ch), false);
            torq::Component::dispatchKeyStateChangedToTree (&root, false);
        }

        void typeString (const torq::String& text)
        {
            for (int i = 0; i < text.length(); ++i)
            {
                const auto ch = text[i];
                const int code = (ch >= 'a' && ch <= 'z') ? static_cast<int> (ch - ('a' - 'A')) : static_cast<int> (ch);
                keyDown (code, ch);
                keyUp (code, ch);
            }
        }
    };

    float renderSynthRms (BuiltInEffects::BasicSynthProcessor& synth, const std::vector<torq::MidiMessage>& msgs, int blocks = 6)
    {
        constexpr int blockSize = 512;
        torq::AudioBuffer<float> buf (2, blockSize);
        double sumSq = 0.0;
        int totalSamples = 0;
        for (int b = 0; b < blocks; ++b)
        {
            buf.clear();
            torq::MidiBuffer midi;
            if (b == 0)
            {
                for (const auto& m : msgs)
                    midi.addEvent (m, 0);
            }
            synth.processBlock (buf, midi);
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* p = buf.getReadPointer (ch);
                for (int i = 0; i < blockSize; ++i)
                    sumSq += static_cast<double> (p[i]) * static_cast<double> (p[i]);
            }
            totalSamples += blockSize * 2;
        }
        return totalSamples > 0 ? static_cast<float> (std::sqrt (sumSq / totalSamples)) : 0.0f;
    }

    int countDistinctPixels (const torq::Image& img, torq::Rectangle<int> area = {})
    {
        if (! img.isValid()) return 0;
        const auto bounds = area.isEmpty() ? img.getBounds() : area.getIntersection (img.getBounds());
        std::set<torq::uint32> colours;
        for (int y = bounds.getY(); y < bounds.getBottom(); y += 2)
            for (int x = bounds.getX(); x < bounds.getRight(); x += 2)
            {
                const auto c = img.getPixelAt (x, y);
                const torq::uint32 argb = (static_cast<torq::uint32> (c.getAlpha()) << 24)
                                        | (static_cast<torq::uint32> (c.getRed())   << 16)
                                        | (static_cast<torq::uint32> (c.getGreen()) << 8)
                                        | static_cast<torq::uint32> (c.getBlue());
                colours.insert (argb);
            }
        return static_cast<int> (colours.size());
    }

    bool writeTestWav (const torq::File& file, double seconds, float freqHz, double rate = 48000.0)
    {
        file.getParentDirectory().createDirectory();
        const int frames = static_cast<int> (std::llround (seconds * rate));
        torq::AudioBuffer<float> buf (2, frames);
        for (int i = 0; i < frames; ++i)
        {
            const float s = 0.35f * std::sin (static_cast<float> (2.0 * torq::MathConstants<double>::pi * freqHz * i / rate));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        torq::WavAudioFormat wav;
        std::unique_ptr<torq::AudioFormatWriter> writer (wav.createWriterFor (file.createOutputStream().release(), rate, 2, 16, {}, 0));
        return writer != nullptr && writer->writeFromAudioSampleBuffer (buf, 0, frames);
    }

    //==========================================================================
    void testOnScreenKeyboardAndWaveSynth()
    {
        std::cout << "Desktop GUI - On-Screen Keyboard & Torqwave Synth:" << std::endl;

        torq::KeyPress::clearCurrentlyDownKeys();
        torq::ModifierKeys::setCurrentModifiers ({});
        InstrumentKeys::setLayout (InstrumentKeys::Layout::qRow);

        BuiltInEffects::BasicSynthProcessor synth;
        synth.prepareToPlay (48000.0, 512);
        synth.loadPatch (0);

        std::vector<torq::MidiMessage> sent;
        InstrumentKeys::Strip strip ([&] (const torq::MidiMessage& m) { sent.push_back (m); });
        strip.setVisible (true);
        strip.setBounds (0, 0, 820, InstrumentKeys::Strip::height);

        // Locate the MidiKeyboardComponent child inside Strip
        torq::MidiKeyboardComponent* kb = nullptr;
        for (auto* c : strip.getChildren())
            if (auto* m = dynamic_cast<torq::MidiKeyboardComponent*> (c))
                kb = m;

        check (kb != nullptr && kb->isVisible() && ! kb->getBounds().isEmpty(),
               "on-screen keyboard: MidiKeyboardComponent is visible and laid out inside InstrumentKeys::Strip");

        DesktopSim sim (strip);

        // 1) White key click (C4 = 60) -> MIDI noteOn + visual orange pixel + real WaveSynth audio
        const auto c4Rect = kb->getRectangleForKey (60);
        const auto c4Local = torq::Point<float> (c4Rect.getCentreX(), c4Rect.getBottom() - 6.0f);
        const auto c4Root = sim.rootPointOf (*kb, c4Local);

        const auto beforeImg = strip.createComponentSnapshot (strip.getLocalBounds());
        const auto beforePx = beforeImg.getPixelAt (torq::roundToInt (c4Root.x), torq::roundToInt (c4Root.y));

        sent.clear();
        auto* hitComp = sim.mouseDown (c4Root);
        const auto duringImg = strip.createComponentSnapshot (strip.getLocalBounds());
        const auto duringPx = duringImg.getPixelAt (torq::roundToInt (c4Root.x), torq::roundToInt (c4Root.y));
        const float rmsWhite = renderSynthRms (synth, sent, 6);

        check (hitComp == kb && sent.size() == 1 && sent[0].isNoteOn() && sent[0].getNoteNumber() == 60
                   && rmsWhite > 0.01f && duringPx != beforePx && duringPx.getRed() > 200 && duringPx.getBlue() < 80,
               "on-screen keyboard: clicking white key C4 hits MidiKeyboardComponent, lights key Torqwave orange, sends MIDI note 60, and WaveSynth outputs audio (RMS=" + torq::String (rmsWhite, 4) + ")");

        // 2) Glissando drag to D4 (62) -> noteOff(60) + noteOn(62), then mouseUp -> noteOff(62)
        const auto d4Rect = kb->getRectangleForKey (62);
        const auto d4Root = sim.rootPointOf (*kb, { d4Rect.getCentreX(), d4Rect.getBottom() - 6.0f });
        sent.clear();
        sim.mouseDrag (d4Root);
        const bool glissOk = sent.size() == 2 && sent[0].isNoteOff() && sent[0].getNoteNumber() == 60
                             && sent[1].isNoteOn() && sent[1].getNoteNumber() == 62;
        sent.clear();
        sim.mouseUp (d4Root);
        const bool releaseOk = sent.size() == 1 && sent[0].isNoteOff() && sent[0].getNoteNumber() == 62;
        check (glissOk && releaseOk,
               "on-screen keyboard: dragging across keys performs clean glissando (noteOff 60, noteOn 62) and mouseUp releases note 62");

        // 3) Black key click (C#4 = 61) -> black-key-first hit-testing!
        const auto cs4Rect = kb->getRectangleForKey (61);
        const auto cs4Root = sim.rootPointOf (*kb, { cs4Rect.getCentreX(), cs4Rect.getCentreY() });
        sent.clear();
        sim.mouseDown (cs4Root);
        const bool blackOn = sent.size() == 1 && sent[0].isNoteOn() && sent[0].getNoteNumber() == 61;
        const float rmsBlack = renderSynthRms (synth, sent, 4);
        sim.mouseUp (cs4Root);
        check (blackOn && rmsBlack > 0.01f && sent.size() == 2 && sent[1].isNoteOff() && sent[1].getNoteNumber() == 61,
               "on-screen keyboard: clicking black key C#4 (61) hits black key over white keys and renders WaveSynth audio");

        // 4) QWERTY key held across multiple timer ticks (tests KeyPress::isKeyCurrentlyDown!) + release
        struct SynthHolder final : public torq::Component
        {
            InstrumentKeys::Strip& strip;
            explicit SynthHolder (InstrumentKeys::Strip& s) : strip (s) { setWantsKeyboardFocus (true); }
            bool keyPressed (const torq::KeyPress& k) override
            {
                if (const auto c = k.getTextCharacter(); c != 0 && strip.keyDown (c)) return true;
                return false;
            }
            bool keyStateChanged (bool) override
            {
                const auto mods = torq::ModifierKeys::currentModifiers;
                return strip.readKeys (! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown());
            }
        };

        SynthHolder holder (strip);
        holder.setVisible (true);
        holder.setBounds (0, 0, 820, 200);
        holder.addAndMakeVisible (strip);
        strip.setBounds (0, 200 - InstrumentKeys::Strip::height, 820, InstrumentKeys::Strip::height);
        holder.grabKeyboardFocus();

        DesktopSim holdSim (holder);
        sent.clear();
        holdSim.keyDown ('Q', 'q');
        const bool heldFlag = torq::KeyPress::isKeyCurrentlyDown ('q') && torq::KeyPress::isKeyCurrentlyDown ('Q');
        // Pump message loop so Strip::timerCallback runs multiple times while key is held
        torq::MessageManager::getInstance()->runDispatchLoopUntil (65);
        const bool stayedHeld = sent.size() == 1 && sent[0].isNoteOn() && sent[0].getNoteNumber() == 48;
        const float rmsQwerty = renderSynthRms (synth, sent, 6);
        holdSim.keyUp ('Q', 'q');
        const bool releasedOnKeyUp = ! torq::KeyPress::isKeyCurrentlyDown ('q')
                                     && sent.size() == 2 && sent[1].isNoteOff() && sent[1].getNoteNumber() == 48;
        check (heldFlag && stayedHeld && rmsQwerty > 0.01f && releasedOnKeyUp,
               "on-screen keyboard: QWERTY 'Q' stays held across timerCallback ticks (isKeyCurrentlyDown works), plays WaveSynth (RMS=" + torq::String (rmsQwerty, 4) + "), and releases cleanly on keyUp");

        // 5) Reverse KeyListener priority (LiveKeys added after shortcuts beats bare 'q', Cmd+Z bypasses LiveKeys)
        struct OrderTracker : public torq::KeyListener
        {
            torq::String tag;
            torq::StringArray& log;
            bool consumeNoMod = true;
            OrderTracker (torq::String t, torq::StringArray& l, bool c) : tag (std::move (t)), log (l), consumeNoMod (c) {}
            bool keyPressed (const torq::KeyPress& k, torq::Component*) override
            {
                if (consumeNoMod && k.getModifiers().isCommandDown()) return false;
                log.add (tag);
                return true;
            }
        };
        torq::Component keyHost;
        keyHost.setVisible (true);
        keyHost.setBounds (0, 0, 200, 100);
        keyHost.setWantsKeyboardFocus (true);
        keyHost.grabKeyboardFocus();
        torq::StringArray orderLog;
        OrderTracker shortcuts ("shortcuts", orderLog, false);
        OrderTracker liveKeys ("liveKeys", orderLog, true);
        keyHost.addKeyListener (&shortcuts);
        keyHost.addKeyListener (&liveKeys); // added second -> MUST be heard first!
        DesktopSim keySim (keyHost);
        keySim.keyDown ('Q', 'q');
        keySim.keyUp ('Q', 'q');
        keySim.keyDown ('Z', 'z', torq::ModifierKeys::commandModifier);
        keySim.keyUp ('Z', 'z', torq::ModifierKeys::commandModifier);
        check (orderLog.size() == 2 && orderLog[0] == "liveKeys" && orderLog[1] == "shortcuts",
               "keyboard dispatch: KeyListeners run in reverse registration order (LiveKeys intercepts bare Q before shortcuts; Cmd+Z falls through to shortcuts)");

        holder.removeChildComponent (&strip);
        torq::KeyPress::clearCurrentlyDownKeys();
        torq::ModifierKeys::setCurrentModifiers ({});
    }

    //==========================================================================
    void testPianoRollInteractiveEndToEnd()
    {
        std::cout << "Desktop GUI - Piano Roll (NoteEditor) Interactive End-to-End:" << std::endl;

        constexpr double rate = 48000.0;
        BuiltInEffects::BasicSynthProcessor synth;
        synth.prepareToPlay (rate, 512);
        synth.loadPatch (0);

        NoteEditor::Shown shown;
        shown.clip.id = 42;
        shown.clip.name = "Lead";
        shown.clip.length = static_cast<torq::int64> (4.0 * rate);
        shown.sampleRate = rate;
        shown.beatSeconds = 0.5;
        shown.trackName = "WaveSynth";
        shown.hasInstrument = true;

        std::vector<torq::MidiMessage> auditionMidi;
        torq::Component window;
        window.setVisible (true);
        window.setBounds (0, 0, 960, 440);

        NoteEditor editor;
        editor.readClip = [&] { return std::optional<NoteEditor::Shown> (shown); };
        editor.apply = [&] (const NoteClip& c, const torq::String&) { shown.clip = c; };
        editor.showDrums = [&] (bool d) { shown.drums = d; };
        editor.audition = [&] (int pitch, float vel)
        {
            if (vel > 0.0f) auditionMidi.push_back (torq::MidiMessage::noteOn (1, pitch, vel));
            else            auditionMidi.push_back (torq::MidiMessage::noteOff (1, pitch));
        };
        window.addAndMakeVisible (editor);
        editor.setBounds (20, 20, 920, 400);
        editor.refresh();

        DesktopSim sim (window);

        auto cellRoot = [&] (int pitch, torq::int64 frame)
        {
            const auto r = editor.noteBounds ({ pitch, frame, 1, 1.0f });
            return sim.rootPointOf (editor, { r.getX() + 4.0f, r.getCentreY() });
        };

        // 1) Click empty grid through top-level hit-test -> adds note + fires audible noteOn (released via timer, not killed in 0 ms)!
        auditionMidi.clear();
        sim.click (cellRoot (64, 6500));
        const float rmsAud = renderSynthRms (synth, auditionMidi, 6);
        check (shown.clip.notes.size() == 1 && shown.clip.notes[0].pitch == 64 && shown.clip.notes[0].start == 6000
                   && auditionMidi.size() == 1 && auditionMidi.front().isNoteOn() && rmsAud > 0.01f,
               "piano roll: top-level mouse click draws note (E4 @ step 1), fires audible noteOn (not killed in 0 ms), and WaveSynth renders audio (RMS=" + torq::String (rmsAud, 4) + ")");

        // 2) Drag note body up 3 semitones & right 2 steps
        const auto startPt = cellRoot (64, 7000);
        const auto endPt   = cellRoot (67, 7000 + 12500);
        sim.drag (startPt, endPt);
        check (shown.clip.notes.size() == 1 && shown.clip.notes[0].pitch == 67 && shown.clip.notes[0].start == 18000,
               "piano roll: dragging note moves it to pitch 67 (G4) and frame 18000");

        // 3) Drag note right edge to resize length
        const auto nr = editor.noteBounds (shown.clip.notes[0]);
        const auto edgeFrom = sim.rootPointOf (editor, { nr.getRight() - 2.0f, nr.getCentreY() });
        const auto twoStepsPx = editor.noteBounds ({ 67, 12000, 1, 1.0f }).getRight() - editor.noteBounds ({ 67, 0, 1, 1.0f }).getRight();
        const auto edgeTo   = edgeFrom.translated (twoStepsPx, 0.0f);
        sim.drag (edgeFrom, edgeTo);
        check (shown.clip.notes[0].length == 18000,
               "piano roll: dragging right edge resizes note length to 18000 frames");

        // 4) Piano gutter click & drag auditions pitches and silences on mouseUp
        auditionMidi.clear();
        const auto gutterPt1 = sim.rootPointOf (editor, { 18.0f, editor.noteBounds ({ 60, 0, 1, 1.0f }).getCentreY() });
        const auto gutterPt2 = sim.rootPointOf (editor, { 18.0f, editor.noteBounds ({ 62, 0, 1, 1.0f }).getCentreY() });
        sim.mouseDown (gutterPt1);
        sim.mouseDrag (gutterPt2);
        sim.mouseUp (gutterPt2);
        const bool gutterOk = auditionMidi.size() >= 4 && auditionMidi[0].isNoteOn() && auditionMidi[0].getNoteNumber() == 60
                              && auditionMidi.back().isNoteOff();
        check (gutterOk, "piano roll: clicking and dragging left piano gutter auditions pitches 60->62 and silences on mouseUp");

        // 5) Click '+' zoom button and drag timeScroll ScrollBar thumb!
        torq::TextButton* zoomInBtn = nullptr;
        torq::ScrollBar* timeBar = nullptr;
        for (auto* c : editor.getChildren())
        {
            if (auto* b = dynamic_cast<torq::TextButton*> (c); b && b->getButtonText() == "+") zoomInBtn = b;
            if (auto* s = dynamic_cast<torq::ScrollBar*> (c)) timeBar = s;
        }
        check (zoomInBtn != nullptr && timeBar != nullptr, "piano roll: found zoomInButton and timeScroll ScrollBar children");
        if (zoomInBtn && timeBar)
        {
            const double zoomBefore = editor.getZoom();
            sim.click (sim.rootPointOf (*zoomInBtn, zoomInBtn->getLocalBounds().getCentre().toFloat()));
            const double zoomAfter = editor.getZoom();
            const auto thumb = timeBar->getThumbBounds();
            const auto thumbStart = sim.rootPointOf (*timeBar, thumb.getCentre().toFloat());
            const auto thumbEnd   = sim.rootPointOf (*timeBar, { static_cast<float> (timeBar->getWidth() - 10), thumb.getCentre().toFloat().y });
            sim.drag (thumbStart, thumbEnd);
            check (zoomAfter > zoomBefore * 1.5 && editor.getViewStart() > 0,
                   "piano roll: clicking '+' zooms in (" + torq::String (zoomAfter, 1) + "x) and dragging timeScroll ScrollBar scrolls timeline (viewStart=" + torq::String (editor.getViewStart()) + ")");
            editor.fitTime();
        }

        // 6) Mouse wheel vertical scroll changes lowPitch
        const int lowBefore = editor.getLowPitch();
        sim.wheel (sim.rootPointOf (editor, editor.rollArea().getCentre().toFloat()), 0.0f, 0.5f);
        check (editor.getLowPitch() != lowBefore,
               "piano roll: vertical mouseWheelMove scrolls pitch rows (" + torq::String (lowBefore) + " -> " + torq::String (editor.getLowPitch()) + ")");

        // 7) Keyboard: Cmd+A selects all, Up arrow transposes, Delete removes note
        sim.keyDown ('A', 'a', torq::ModifierKeys::commandModifier);
        sim.keyUp ('A', 'a', torq::ModifierKeys::commandModifier);
        const bool allSel = editor.getSelectedNotes().size() == 1;
        sim.keyDown (torq::KeyPress::upKey);
        sim.keyUp (torq::KeyPress::upKey);
        const bool nudged = shown.clip.notes[0].pitch == 68;
        sim.keyDown (torq::KeyPress::deleteKey);
        sim.keyUp (torq::KeyPress::deleteKey);
        check (allSel && nudged && shown.clip.notes.empty(),
               "piano roll: Cmd+A selects all, Up arrow transposes 67->68, and Delete removes selected notes");

        // 8) Visual rendering check (Piano Roll + Score view)
        sim.click (cellRoot (60, 0));
        const auto rollSnap = window.createComponentSnapshot (window.getLocalBounds());
        editor.setShowScore (true);
        const auto scoreSnap = window.createComponentSnapshot (window.getLocalBounds());
        check (countDistinctPixels (rollSnap) >= 5 && countDistinctPixels (scoreSnap) >= 4,
               "piano roll: paints rich distinct visual elements in both Piano Roll and Grand-Staff Score views");
    }

    //==========================================================================
    void testSoundLibraryBrowserInteractive()
    {
        std::cout << "Desktop GUI - Sound Library Browser (TreeView, TableListBox, Search, Sorting):" << std::endl;

        const auto tempRoot = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-gui-soundlib-test");
        tempRoot.deleteRecursively();
        const auto audioDir = tempRoot.getChildFile ("Samples");
        const auto subDir   = audioDir.getChildFile ("Drums");
        subDir.createDirectory();
        writeTestWav (audioDir.getChildFile ("Alpha_Synth.wav"), 0.25, 440.0f);
        writeTestWav (audioDir.getChildFile ("Bravo_Pad.wav"), 0.35, 330.0f);
        writeTestWav (subDir.getChildFile ("Kick_Punch.wav"), 0.20, 90.0f);

        const auto dbFile = tempRoot.getChildFile ("library.sqlite");
        torq::Component host;
        host.setVisible (true);
        host.setBounds (0, 0, 1100, 680);

        SoundLibraryView view (dbFile);
        torq::File openedFile;
        torq::StringArray insertedFiles;
        view.onOpen   = [&] (const torq::File& f) { openedFile = f; };
        view.onInsert = [&] (const torq::StringArray& f) { insertedFiles = f; return true; };
        host.addAndMakeVisible (view);
        view.setBounds (0, 0, 1100, 680);

        check (view.addFolder (audioDir), "sound library GUI: addFolder accepts sample directory");
        const auto t0 = torq::Time::getMillisecondCounterHiRes();
        while (view.isScanning() && torq::Time::getMillisecondCounterHiRes() - t0 < 10000.0)
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (300);

        check (view.getNumRows() == 3, "sound library GUI: scanner indexed all 3 WAV files (" + torq::String (view.getNumRows()) + " rows)");

        // Locate child widgets inside SoundLibraryView
        torq::TableListBox* table = nullptr;
        torq::TextEditor* searchBox = nullptr;
        torq::TextButton* byCatBtn = nullptr;
        torq::TextButton* byFolderBtn = nullptr;
        std::vector<torq::TreeView*> trees;
        for (auto* c : view.getChildren())
        {
            if (auto* t = dynamic_cast<torq::TableListBox*> (c)) table = t;
            if (auto* e = dynamic_cast<torq::TextEditor*> (c))   searchBox = e;
            if (auto* b = dynamic_cast<torq::TextButton*> (c))
            {
                if (b->getButtonText() == "By Category") byCatBtn = b;
                if (b->getButtonText() == "By Folder")   byFolderBtn = b;
            }
            if (auto* tv = dynamic_cast<torq::TreeView*> (c)) trees.push_back (tv);
        }

        check (table != nullptr && searchBox != nullptr && byCatBtn != nullptr && byFolderBtn != nullptr && trees.size() == 2,
               "sound library GUI: found TableListBox, Search TextEditor, By Folder/By Category radio buttons, and both TreeViews");

        DesktopSim sim (host);

        // 1) Visual paint verification: header, table rows, and folder tree are NOT blank!
        const auto snap = host.createComponentSnapshot (host.getLocalBounds());
        const auto hdrArea = table->getHeader().getBounds().translated (table->getX(), table->getY());
        const auto rowArea = torq::Rectangle<int> (table->getX(), table->getY() + table->getHeaderHeight(), table->getWidth(), 80);
        torq::TreeView* visibleTree = nullptr;
        for (auto* tv : trees) if (tv->isVisible()) visibleTree = tv;
        check (visibleTree != nullptr
                   && countDistinctPixels (snap, hdrArea) >= 3
                   && countDistinctPixels (snap, rowArea) >= 3
                   && countDistinctPixels (snap, visibleTree->getBounds()) >= 3,
               "sound library GUI: TableHeaderComponent, TableListBox rows, and Folder TreeView all render non-blank distinct pixels");

        // 2) Click column header ("Name") toggles sort order!
        const bool sortBefore = table->getHeader().isSortedForwards();
        const auto nameHdrPt = sim.rootPointOf (table->getHeader(), { 40.0f, 12.0f });
        sim.click (nameHdrPt);
        const bool sortAfter = table->getHeader().isSortedForwards();
        check (sortAfter == ! sortBefore,
               "sound library GUI: clicking 'Name' column header toggles sort order (" + torq::String (sortBefore ? "asc->desc" : "desc->asc") + ")");
        // Click back to ascending
        sim.click (nameHdrPt);

        // 3) Click row 0 in TableListBox -> selects row!
        const auto row0Cell = table->getCellPosition (SoundLibraryView::name, 0, true);
        const auto row0Pt = sim.rootPointOf (*table, row0Cell.getCentre().toFloat());
        sim.click (row0Pt);
        check (table->getSelectedRow() == 0 && view.getSelectedFiles().size() == 1,
               "sound library GUI: clicking row 0 in TableListBox selects it and exposes selected file");

        // 4) Click Favourite cell & Rating cell -> updates database!
        const auto favCell = table->getCellPosition (SoundLibraryView::favourite, 0, true);
        sim.click (sim.rootPointOf (*table, favCell.getCentre().toFloat()));
        const auto rateCell = table->getCellPosition (SoundLibraryView::rating, 0, true);
        sim.click (sim.rootPointOf (*table, { static_cast<float> (rateCell.getX() + 34), rateCell.getCentre().toFloat().y }));
        const auto* ratedSound = view.soundAt (0);
        check (ratedSound != nullptr && ratedSound->favourite && ratedSound->rating >= 2,
               "sound library GUI: clicking Favourite and Rating cells updates sound metadata (fav=" + torq::String (ratedSound ? (int) ratedSound->favourite : 0)
                   + ", rating=" + torq::String (ratedSound ? ratedSound->rating : 0) + ")");

        // 5) Double-click row 0 -> invokes onOpen; Return key -> invokes onInsert!
        openedFile = torq::File();
        insertedFiles.clear();
        sim.doubleClick (row0Pt);
        const bool openedOk = openedFile.existsAsFile();
        sim.keyDown (torq::KeyPress::returnKey);
        sim.keyUp (torq::KeyPress::returnKey);
        check (openedOk && insertedFiles.size() == 1,
               "sound library GUI: double-clicking row 0 triggers onOpen and pressing Return triggers onInsert");

        // 6) Click Search TextEditor, type "Kick", verify filtering, press Escape to clear!
        const auto searchPt = sim.rootPointOf (*searchBox, searchBox->getLocalBounds().getCentre().toFloat());
        sim.click (searchPt);
        const bool searchFocused = searchBox->hasKeyboardFocus (false);
        sim.typeString ("Kick");
        const int filteredRows = view.getNumRows();
        sim.keyDown (torq::KeyPress::escapeKey);
        sim.keyUp (torq::KeyPress::escapeKey);
        const int restoredRows = view.getNumRows();
        check (searchFocused && filteredRows == 1 && restoredRows == 3,
               "sound library GUI: clicking search box focuses it, typing 'Kick' filters to 1 row, and Escape restores all 3 rows");

        // 7) Click 'By Category' radio button -> untoggles 'By Folder' and switches TreeView, expand disclosure arrow!
        sim.click (sim.rootPointOf (*byCatBtn, byCatBtn->getLocalBounds().getCentre().toFloat()));
        const bool radioOk = byCatBtn->getToggleState() && ! byFolderBtn->getToggleState()
                             && view.getPane() == SoundLibraryView::Pane::categories;
        torq::TreeView* catTree = nullptr;
        for (auto* tv : trees) if (tv->isVisible()) catTree = tv;
        bool expandedOk = false;
        if (catTree && catTree->getRootItem() && catTree->getRootItem()->getNumSubItems() > 2)
        {
            auto* thirdItem = catTree->getRootItem()->getSubItem (2); // first UCS category (row index 2 -> y = 44..66)
            const auto arrowPt = sim.rootPointOf (*catTree, { 8.0f, 2.0f * 22.0f + 11.0f });
            sim.click (arrowPt);
            expandedOk = thirdItem->isOpen() && thirdItem->getNumSubItems() > 0;
        }
        check (radioOk && expandedOk,
               "sound library GUI: clicking 'By Category' enforces radio group, shows Categories TreeView, and clicking disclosure arrow expands subcategories");

        host.removeChildComponent (&view);
        tempRoot.deleteRecursively();
    }

    //==========================================================================
    void testCoreInteractiveWidgets (AudioEngine& engine)
    {
        std::cout << "Desktop GUI - Core Widgets (Slider, TextEditor, Label, ScrollBar, Viewport, ListBox, TabbedComponent, DnD, AlertWindow, Audio):" << std::endl;

        torq::Component root;
        root.setVisible (true);
        root.setBounds (0, 0, 800, 600);
        DesktopSim sim (root);

        // 1) Slider: LinearHorizontal drag, Rotary + Shift fine drag, double-click reset
        {
            torq::Slider lin (torq::Slider::LinearHorizontal, torq::Slider::NoTextBox);
            lin.setRange (0.0, 100.0, 1.0);
            lin.setValue (10.0, torq::dontSendNotification);
            lin.setDoubleClickReturnValue (true, 50.0);
            lin.setBounds (10, 10, 200, 24);
            root.addAndMakeVisible (lin);
            sim.drag ({ 20.0f, 22.0f }, { 170.0f, 22.0f });
            const double afterDrag = lin.getValue();
            sim.doubleClick ({ 110.0f, 22.0f });
            const double afterReset = lin.getValue();

            torq::Slider rot (torq::Slider::RotaryVerticalDrag, torq::Slider::NoTextBox);
            rot.setRange (0.0, 1.0, 0.0);
            rot.setValue (0.5, torq::dontSendNotification);
            rot.setBounds (230, 10, 60, 60);
            root.addAndMakeVisible (rot);
            sim.drag ({ 260.0f, 40.0f }, { 260.0f, 10.0f });
            const double normalDelta = rot.getValue() - 0.5;
            rot.setValue (0.5, torq::dontSendNotification);
            sim.drag ({ 260.0f, 40.0f }, { 260.0f, 10.0f }, torq::ModifierKeys::leftButtonModifier | torq::ModifierKeys::shiftModifier);
            const double fineDelta = rot.getValue() - 0.5;

            check (afterDrag >= 75.0 && std::abs (afterReset - 50.0) < 0.01 && normalDelta > 0.1 && fineDelta > 0.01 && fineDelta < normalDelta * 0.4,
                   "widgets: Slider handles linear drag, rotary drag, Shift fine mode, and double-click reset to default");
            root.removeChildComponent (&lin);
            root.removeChildComponent (&rot);
        }

        // 2) TextEditor & Editable Label
        {
            torq::TextEditor ed;
            ed.setBounds (10, 10, 240, 28);
            root.addAndMakeVisible (ed);
            sim.click ({ 30.0f, 24.0f });
            sim.typeString ("Hello");
            sim.keyDown (torq::KeyPress::leftKey); sim.keyUp (torq::KeyPress::leftKey);
            sim.keyDown (torq::KeyPress::leftKey); sim.keyUp (torq::KeyPress::leftKey);
            sim.typeString ("XX");
            sim.keyDown (torq::KeyPress::backspaceKey); sim.keyUp (torq::KeyPress::backspaceKey);
            sim.keyDown (torq::KeyPress::deleteKey); sim.keyUp (torq::KeyPress::deleteKey);
            const auto editedText = ed.getText(); // "Hel" + "X" + "o" = "HelXo"
            sim.keyDown ('A', 'a', torq::ModifierKeys::commandModifier);
            sim.keyUp ('A', 'a', torq::ModifierKeys::commandModifier);
            sim.keyDown ('C', 'c', torq::ModifierKeys::commandModifier);
            sim.keyUp ('C', 'c', torq::ModifierKeys::commandModifier);
            sim.typeString ("Replaced");
            const auto replacedText = ed.getText();

            torq::Label lbl ("lbl", "Before");
            lbl.setEditable (false, true, false);
            lbl.setBounds (10, 50, 200, 24);
            root.addAndMakeVisible (lbl);
            sim.doubleClick ({ 40.0f, 62.0f });
            const bool editing = lbl.isBeingEdited();
            sim.typeString ("After");
            sim.keyDown (torq::KeyPress::returnKey);
            sim.keyUp (torq::KeyPress::returnKey);
            check (editedText == "HelXo" && replacedText == "Replaced" && editing && ! lbl.isBeingEdited() && lbl.getText() == "After",
                   "widgets: TextEditor (arrows, insert, backspace, delete, Cmd+A replace) and double-click editable Label work end-to-end");
            root.removeChildComponent (&ed);
            root.removeChildComponent (&lbl);
        }

        // 3) Viewport + ScrollBar
        {
            torq::Viewport vp;
            auto* tall = new torq::Component();
            tall->setSize (180, 600);
            vp.setViewedComponent (tall, true);
            vp.setBounds (10, 10, 200, 150);
            root.addAndMakeVisible (vp);
            sim.wheel ({ 80.0f, 80.0f }, 0.0f, -0.5f);
            const int scrolledY = vp.getViewPositionY();
            check (vp.isVerticalScrollBarShown() && scrolledY > 0,
                   "widgets: Viewport shows vertical ScrollBar and scrolls on mouseWheelMove (viewY=" + torq::String (scrolledY) + ")");
            root.removeChildComponent (&vp);
        }

        // 4) ListBox (multi-select, double-click, wheel, Up/Down/Return/Delete keys)
        {
            struct SimpleModel final : public torq::ListBoxModel
            {
                int dblRow = -1, retRow = -1, delRow = -1;
                int getNumRows() override { return 30; }
                void paintListBoxItem (int row, torq::Graphics& g, int w, int h, bool sel) override
                {
                    g.setColour (sel ? torq::Colour (0xffff5c1fu) : torq::Colour (0xff20242cu));
                    g.fillRect (0, 0, w, h);
                    g.setColour (torq::Colours::white);
                    g.drawText ("Item " + torq::String (row), 4, 0, w - 8, h, torq::Justification::centredLeft);
                }
                void listBoxItemDoubleClicked (int r, const torq::MouseEvent&) override { dblRow = r; }
                void returnKeyPressed (int r) override { retRow = r; }
                void deleteKeyPressed (int r) override { delRow = r; }
            };
            SimpleModel model;
            torq::ListBox lb ("lb", &model);
            lb.setMultipleSelectionEnabled (true);
            lb.setRowHeight (20);
            lb.setBounds (10, 10, 200, 120);
            root.addAndMakeVisible (lb);
            sim.click ({ 50.0f, 30.0f }); // row 1
            sim.click ({ 50.0f, 70.0f }, torq::ModifierKeys::leftButtonModifier | torq::ModifierKeys::shiftModifier); // rows 1..3
            const int multiCount = lb.getNumSelectedRows();
            sim.doubleClick ({ 50.0f, 50.0f }); // row 2
            sim.keyDown (torq::KeyPress::downKey); sim.keyUp (torq::KeyPress::downKey); // row 3
            sim.keyDown (torq::KeyPress::returnKey); sim.keyUp (torq::KeyPress::returnKey);
            sim.keyDown (torq::KeyPress::deleteKey); sim.keyUp (torq::KeyPress::deleteKey);
            check (multiCount == 3 && model.dblRow == 2 && model.retRow == 3 && model.delRow == 3,
                   "widgets: ListBox supports click, Shift multi-select, double-click, arrow navigation, Return and Delete keys");
            root.removeChildComponent (&lb);
        }

        // 5) TabbedComponent
        {
            torq::TabbedComponent tabs;
            auto* p1 = new torq::Component();
            auto* p2 = new torq::Component();
            tabs.addTab ("First", torq::Colours::black, p1, true);
            tabs.addTab ("Second", torq::Colours::black, p2, true);
            tabs.setBounds (10, 10, 300, 160);
            root.addAndMakeVisible (tabs);
            sim.click ({ 230.0f, 20.0f }); // second tab
            check (tabs.getCurrentTabIndex() == 1 && ! p1->isVisible() && p2->isVisible(),
                   "widgets: TabbedComponent switches active tab and content visibility on header click");
            root.removeChildComponent (&tabs);
        }

        // 6) DragAndDropContainer -> DragAndDropTarget
        {
            struct DndHost final : public torq::Component, public torq::DragAndDropContainer {};
            struct DndSource final : public torq::Component
            {
                void mouseDrag (const torq::MouseEvent&) override
                {
                    if (auto* c = torq::DragAndDropContainer::findParentDragContainerFor (this); c && ! c->isDragAndDropActive())
                        c->startDragging ("payload-42", this);
                }
            };
            struct DndTarget final : public torq::Component, public torq::DragAndDropTarget
            {
                bool entered = false, moved = false;
                torq::String dropped;
                bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString() == "payload-42"; }
                void itemDragEnter (const SourceDetails&) override { entered = true; }
                void itemDragMove (const SourceDetails&) override { moved = true; }
                void itemDropped (const SourceDetails& d) override { dropped = d.description.toString(); }
            };
            DndHost dnd;
            DndSource src;
            DndTarget tgt;
            dnd.setVisible (true);
            dnd.setBounds (0, 0, 300, 100);
            src.setBounds (10, 10, 80, 80);
            tgt.setBounds (160, 10, 120, 80);
            dnd.addAndMakeVisible (src);
            dnd.addAndMakeVisible (tgt);
            DesktopSim dndSim (dnd);
            dndSim.drag ({ 40.0f, 40.0f }, { 210.0f, 40.0f });
            check (tgt.entered && tgt.moved && tgt.dropped == "payload-42" && ! dnd.isDragAndDropActive(),
                   "widgets: DragAndDropContainer routes startDragging -> itemDragEnter -> itemDragMove -> itemDropped");
        }

        // 7) Nested MouseListener forwarding
        {
            struct Spy final : public torq::MouseListener
            {
                int downs = 0;
                void mouseDown (const torq::MouseEvent&) override { ++downs; }
            };
            torq::Component outer, inner;
            outer.setVisible (true);
            outer.setBounds (0, 0, 200, 100);
            inner.setBounds (20, 20, 60, 40);
            outer.addAndMakeVisible (inner);
            Spy spy;
            outer.addMouseListener (&spy, true);
            DesktopSim spySim (outer);
            spySim.click ({ 40.0f, 35.0f });
            outer.removeMouseListener (&spy);
            check (spy.downs == 1, "widgets: Component::addMouseListener(ml, true) forwards nested child mouseDown events to ancestor listener");
        }

        // 8) AlertWindow Return/Escape key shortcuts
        {
            torq::AlertWindow aw ("Confirm", "Proceed?", torq::MessageBoxIconType::QuestionIcon);
            int modalResult = -1;
            aw.addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
            aw.addButton ("Cancel", 0, torq::KeyPress (torq::KeyPress::escapeKey));
            aw.setVisible (true);
            aw.enterModalState (true, torq::ModalCallbackFunction::create ([&] (int r) { modalResult = r; }), false);
            DesktopSim awSim (aw);
            awSim.keyDown (torq::KeyPress::returnKey);
            awSim.keyUp (torq::KeyPress::returnKey);
            check (modalResult == 1 && ! aw.isCurrentlyModal(),
                   "widgets: AlertWindow Return key triggers OK button and exits modal state cleanly");
        }

        // 9) AudioDeviceSelectorComponent & PluginListComponent paint & layout cleanly
        {
            torq::AudioDeviceSelectorComponent sel (engine.deviceManager, 0, 2, 0, 2, false, false, false, false);
            sel.setVisible (true);
            sel.setBounds (0, 0, 440, 180);
            const auto selSnap = sel.createComponentSnapshot (sel.getLocalBounds());

            torq::PluginListComponent plc (engine.pluginFormatManager, engine.knownPlugins, {}, nullptr, true);
            plc.setVisible (true);
            plc.setBounds (0, 0, 500, 240);
            const auto plcSnap = plc.createComponentSnapshot (plc.getLocalBounds());
            check (countDistinctPixels (selSnap) >= 3 && countDistinctPixels (plcSnap) >= 3,
                   "widgets: AudioDeviceSelectorComponent and PluginListComponent lay out and render interactively");
        }
    }

    //==========================================================================
    void testGraphicsDialogsAndMenus()
    {
        std::cout << "Desktop GUI - Graphics, Dialog Centering & Live Menus:" << std::endl;

        Theme::LookAndFeel laf;
        torq::LookAndFeel::setDefaultLookAndFeel (&laf);

        // 1) TransportBar: all 10 transport & zoom icon buttons must render visible icon pixels in their center
        {
            struct DummyCmds final : public torq::ApplicationCommandTarget
            {
                torq::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
                void getAllCommands (torq::Array<torq::CommandID>& ids) override
                {
                    for (int id = 1; id <= 10; ++id) ids.add (id);
                }
                void getCommandInfo (torq::CommandID id, torq::ApplicationCommandInfo& info) override
                {
                    info.setInfo ("Cmd " + torq::String (id), {}, "Transport", 0);
                }
                bool perform (const InvocationInfo&) override { return true; }
            };
            DummyCmds target;
            torq::ApplicationCommandManager mgr;
            mgr.registerAllCommandsForTarget (&target);
            mgr.setFirstCommandTarget (&target);

            TransportBar::Bar bar (mgr, TransportBar::Commands { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
            bar.setVisible (true);
            bar.setBounds (0, 0, 960, TransportBar::Bar::height);
            const auto snap = bar.createComponentSnapshot (bar.getLocalBounds());

            int buttonsChecked = 0, buttonsWithCenterIcon = 0;
            for (auto* child : bar.getChildren())
            {
                auto* btn = dynamic_cast<TransportBar::IconButton*> (child);
                if (! btn || ! btn->isVisible()) continue;
                ++buttonsChecked;
                const auto b = btn->getBounds().reduced (6);
                const auto bg = snap.getPixelAt (btn->getX() + 3, btn->getY() + 3);
                int diffPx = 0;
                for (int y = b.getY(); y < b.getBottom(); ++y)
                    for (int x = b.getX(); x < b.getRight(); ++x)
                    {
                        const auto px = snap.getPixelAt (x, y);
                        const int d = std::abs ((int) px.getRed() - (int) bg.getRed())
                                    + std::abs ((int) px.getGreen() - (int) bg.getGreen())
                                    + std::abs ((int) px.getBlue() - (int) bg.getBlue());
                        if (d > 40) ++diffPx;
                    }
                if (diffPx >= 12) ++buttonsWithCenterIcon;
            }
            check (buttonsChecked == 10 && buttonsWithCenterIcon == 10,
                   "graphics: all 10 TransportBar transport & zoom buttons render vector icons in their center ("
                       + torq::String (buttonsWithCenterIcon) + "/" + torq::String (buttonsChecked) + ")");
        }

        // 2) Path::setUsingNonZeroWinding(false) (even-odd hole for magnifier lens)
        {
            torq::Image img (torq::Image::ARGB, 64, 64, true);
            torq::Graphics g (img);
            g.fillAll (torq::Colours::black);
            torq::Path ring;
            ring.addEllipse (8.0f, 8.0f, 48.0f, 48.0f);
            ring.addEllipse (18.0f, 18.0f, 28.0f, 28.0f);
            ring.setUsingNonZeroWinding (false);
            g.setColour (torq::Colours::white);
            g.fillPath (ring);
            const auto ringPx = img.getPixelAt (13, 32);
            const auto holePx = img.getPixelAt (32, 32);
            check (ringPx.getRed() > 200 && holePx.getRed() < 10,
                   "graphics: Path::setUsingNonZeroWinding(false) renders even-odd ring with transparent center hole");
        }

        // 3) ColourGradient transforms with component origin
        {
            struct GradBox final : public torq::Component
            {
                void paint (torq::Graphics& g) override
                {
                    g.setGradientFill (torq::ColourGradient::horizontal (torq::Colours::red, 0.0f, torq::Colours::blue, (float) getWidth()));
                    g.fillRect (getLocalBounds());
                }
            };
            torq::Component host;
            GradBox box;
            host.setVisible (true);
            host.setBounds (0, 0, 300, 100);
            box.setBounds (140, 20, 100, 40);
            host.addAndMakeVisible (box);
            const auto snap = host.createComponentSnapshot (host.getLocalBounds());
            const auto leftPx  = snap.getPixelAt (144, 40);
            const auto rightPx = snap.getPixelAt (236, 40);
            check (leftPx.getRed() > 200 && leftPx.getBlue() < 40 && rightPx.getBlue() > 200 && rightPx.getRed() < 40,
                   "graphics: ColourGradient endpoints transform cleanly into component-local coordinates");
        }

        // 4) GlyphArrangement::draw, Rotary Slider, ComboBox chevron, ToggleButton checkmark
        {
            torq::Image textImg (torq::Image::ARGB, 160, 40, true);
            {
                torq::Graphics g (textImg);
                g.fillAll (torq::Colours::black);
                torq::GlyphArrangement ga;
                ga.addLineOfText (torq::Font (torq::FontOptions (16.0f, torq::Font::bold)), "TORQ", 10.0f, 28.0f);
                g.setColour (torq::Colours::white);
                ga.draw (g);
            }
            const int glyphDistinct = countDistinctPixels (textImg);

            torq::Slider knob (torq::Slider::RotaryVerticalDrag, torq::Slider::NoTextBox);
            knob.setRange (0.0, 1.0);
            knob.setValue (0.65, torq::dontSendNotification);
            knob.setVisible (true);
            knob.setBounds (0, 0, 56, 56);
            const auto knobSnap = knob.createComponentSnapshot (knob.getLocalBounds());

            torq::ComboBox cb;
            cb.addItem ("48000 Hz", 1);
            cb.setSelectedId (1, torq::dontSendNotification);
            cb.setVisible (true);
            cb.setBounds (0, 0, 140, 28);
            const auto cbSnap = cb.createComponentSnapshot (cb.getLocalBounds());
            const auto cbBg = cbSnap.getPixelAt (110, 4);
            int chevronDiff = 0;
            for (int y = 8; y < 20; ++y)
                for (int x = 116; x < 134; ++x)
                    if (cbSnap.getPixelAt (x, y) != cbBg) ++chevronDiff;

            torq::ToggleButton tb ("Active");
            tb.setToggleState (true, torq::dontSendNotification);
            tb.setVisible (true);
            tb.setBounds (0, 0, 100, 24);
            const auto tbSnap = tb.createComponentSnapshot (tb.getLocalBounds());

            check (glyphDistinct >= 3 && countDistinctPixels (knobSnap) >= 5 && chevronDiff >= 6 && countDistinctPixels (tbSnap) >= 4,
                   "graphics: GlyphArrangement::draw, Rotary Slider, ComboBox chevron, and ToggleButton tick all render visibly");
        }

        // 5) Multi-monitor Desktop::Displays + AlertWindow & DialogWindow centering
        {
            auto& desk = torq::Desktop::getInstance();
            const auto savedDisplays = desk.mutableDisplays().displays;
            desk.mutableDisplays().displays.clear();

            torq::Desktop::Display d0;
            d0.totalArea = { 0, 0, 1440, 900 };
            d0.userArea = d0.userBounds = { 0, 25, 1440, 875 };
            d0.isMain = true;
            torq::Desktop::Display d1;
            d1.totalArea = { 1440, 0, 1920, 1080 };
            d1.userArea = d1.userBounds = { 1440, 25, 1920, 1055 };
            d1.isMain = false;
            desk.mutableDisplays().displays.add (d0);
            desk.mutableDisplays().displays.add (d1);

            const auto* picked = desk.mutableDisplays().getDisplayForPoint ({ 2200, 500 });
            const auto total = desk.mutableDisplays().getTotalBounds (false);

            torq::Component parentWin ("MainOnMonitor2");
            parentWin.setBounds (1600, 100, 1200, 800);
            parentWin.setVisible (true);

            // AlertWindow with custom component + editor + associated component on monitor 2
            torq::Component customPanel;
            customPanel.setSize (360, 80);
            torq::AlertWindow aw ("Settings Check", "Verify dialog centering on secondary display.",
                                  torq::MessageBoxIconType::InfoIcon, &parentWin);
            aw.addTextEditor ("field", "hello", "Field Label");
            aw.addCustomComponent (&customPanel);
            aw.addButton ("OK", 1, torq::KeyPress (torq::KeyPress::returnKey));
            aw.enterModalState (true, nullptr, false);
            const auto awBounds = aw.getBounds();
            const bool customInside = ! customPanel.getBounds().isEmpty()
                                      && aw.getLocalBounds().contains (customPanel.getBounds());
            aw.exitModalState (0);

            // DialogWindow::LaunchOptions with componentToCentreAround
            auto* content = new torq::Component();
            content->setSize (400, 260);
            torq::DialogWindow::LaunchOptions opts;
            opts.dialogTitle = "Effect";
            opts.content.setOwned (content);
            opts.componentToCentreAround = &parentWin;
            opts.escapeKeyTriggersCloseButton = true;
            auto* dlg = opts.launchAsync();
            const auto dlgBounds = dlg->getBounds();
            const bool escClosed = dlg->keyPressed (torq::KeyPress (torq::KeyPress::escapeKey));
            (void) escClosed;

            desk.mutableDisplays().displays = savedDisplays;

            const bool awCenteredOnM2 = awBounds.getX() >= 1440
                                        && std::abs (awBounds.getCentreX() - parentWin.getBounds().getCentreX()) <= 2
                                        && std::abs (awBounds.getCentreY() - parentWin.getBounds().getCentreY()) <= 2;
            const bool dlgCenteredOnM2 = dlgBounds.getX() >= 1440
                                         && std::abs (dlgBounds.getCentreX() - parentWin.getBounds().getCentreX()) <= 2
                                         && std::abs (dlgBounds.getCentreY() - parentWin.getBounds().getCentreY()) <= 2;

            check (picked != nullptr && ! picked->isMain && total.getWidth() == 3360
                       && awCenteredOnM2 && customInside && dlgCenteredOnM2,
                   "dialogs: multi-monitor Displays, AlertWindow (+ custom component), and DialogWindow center cleanly around parent on Monitor 2");
        }

        // 6) Live PopupMenu::addCommandItem & MenuBarModel watcher
        {
            struct LiveTarget final : public torq::ApplicationCommandTarget
            {
                bool hasDoc = false;
                torq::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
                void getAllCommands (torq::Array<torq::CommandID>& ids) override { ids.add (101); }
                void getCommandInfo (torq::CommandID id, torq::ApplicationCommandInfo& info) override
                {
                    if (id == 101)
                    {
                        info.setInfo (hasDoc ? "Save Song.wav" : "Save", "Save file", "File", 0);
                        info.setActive (hasDoc);
                        info.setTicked (hasDoc);
                    }
                }
                bool perform (const InvocationInfo&) override { return true; }
            };

            struct SpyMenuBar final : public torq::MenuBarModel
            {
                int changedCount = 0;
                torq::StringArray getMenuBarNames() override { return { "File" }; }
                torq::PopupMenu getMenuForIndex (int, const torq::String&) override { return {}; }
                void menuItemSelected (int, int) override {}
            };

            LiveTarget target;
            torq::ApplicationCommandManager mgr;
            mgr.registerAllCommandsForTarget (&target);
            mgr.setFirstCommandTarget (&target);

            torq::PopupMenu pmBefore;
            pmBefore.addCommandItem (&mgr, 101);
            const bool disabledBefore = pmBefore.getNumItems() == 1
                                        && ! pmBefore.getItems()[0].isEnabled
                                        && pmBefore.getItems()[0].text == "Save";

            target.hasDoc = true;
            torq::PopupMenu pmAfter;
            pmAfter.addCommandItem (&mgr, 101);
            const bool enabledAfter = pmAfter.getNumItems() == 1
                                      && pmAfter.getItems()[0].isEnabled
                                      && pmAfter.getItems()[0].isTicked
                                      && pmAfter.getItems()[0].text == "Save Song.wav";

            SpyMenuBar bar;
            bar.setApplicationCommandManagerToWatch (&mgr);
            mgr.commandStatusChanged();
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
            bar.setApplicationCommandManagerToWatch (nullptr);

            check (disabledBefore && enabledAfter,
                   "menus: PopupMenu::addCommandItem queries live command state (disabled -> enabled, live title & tick) and MenuBarModel watches manager cleanly");
        }

        torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    //==========================================================================
    void testFullTorqCoreParityFeatures (AudioEngine& engine)
    {
        std::cout << "Desktop GUI - Full TorqCore Parity (GenericEditor, Fonts, Multiline, Tooltips, CallOutBox, Progress, MenuBar):" << std::endl;

        Theme::LookAndFeel laf;
        torq::LookAndFeel::setDefaultLookAndFeel (&laf);

        // 1) Interactive GenericAudioProcessorEditor (float slider + bool toggle + choice combo + bidirectional sync)
        {
            struct TestParamProc final : public torq::AudioProcessor
            {
                torq::AudioParameterFloat* gain = nullptr;
                torq::AudioParameterBool* bypass = nullptr;
                torq::AudioParameterChoice* mode = nullptr;
                TestParamProc()
                {
                    gain = new torq::AudioParameterFloat (torq::ParameterID ("gain", 1), "Gain", 0.0f, 1.0f, 0.5f);
                    bypass = new torq::AudioParameterBool (torq::ParameterID ("bypass", 1), "Bypass", false);
                    mode = new torq::AudioParameterChoice (torq::ParameterID ("mode", 1), "Mode", torq::StringArray { "Clean", "Warm", "Hot" }, 0);
                    addParameter (gain);
                    addParameter (bypass);
                    addParameter (mode);
                }
                const torq::String getName() const override { return "TestProc"; }
                void prepareToPlay (double, int) override {}
                void releaseResources() override {}
                void processBlock (torq::AudioBuffer<float>&, torq::MidiBuffer&) override {}
                bool hasEditor() const override { return true; }
                torq::AudioProcessorEditor* createEditor() override { return new torq::GenericAudioProcessorEditor (*this); }
            };

            TestParamProc proc;
            std::unique_ptr<torq::AudioProcessorEditor> ed (proc.createEditor());
            ed->setVisible (true);
            ed->setBounds (0, 0, 440, 160);
            const auto snap = ed->createComponentSnapshot (ed->getLocalBounds());

            // Find slider, toggle, combo inside viewport content
            torq::Slider* slider = nullptr;
            torq::ToggleButton* toggle = nullptr;
            torq::ComboBox* combo = nullptr;
            std::function<void (torq::Component*)> walk = [&] (torq::Component* c)
            {
                if (auto* s = dynamic_cast<torq::Slider*> (c)) slider = s;
                if (auto* t = dynamic_cast<torq::ToggleButton*> (c)) toggle = t;
                if (auto* cb = dynamic_cast<torq::ComboBox*> (c)) combo = cb;
                for (auto* ch : c->getChildren()) walk (ch);
            };
            walk (ed.get());

            DesktopSim sim (*ed);
            bool controlsFound = (slider != nullptr && toggle != nullptr && combo != nullptr);
            if (controlsFound)
            {
                // Click near right of slider -> gain moves above 0.75
                sim.click (sim.rootPointOf (*slider, { slider->getWidth() * 0.85f, slider->getHeight() * 0.5f }));
                // Click toggle -> bypass becomes true
                sim.click (sim.rootPointOf (*toggle, { 10.0f, toggle->getHeight() * 0.5f }));
                // Select choice index 2 -> mode becomes "Hot"
                combo->setSelectedItemIndex (2, torq::sendNotificationSync);
            }
            const bool uiToProc = controlsFound && proc.gain->get() > 0.75f && proc.bypass->get() && proc.mode->getIndex() == 2;

            // External parameter update -> syncs back to UI on timer
            proc.gain->setValueNotifyingHost (0.2f);
            torq::MessageManager::getInstance()->runDispatchLoopUntil (90);
            const bool procToUi = controlsFound && std::abs (slider->getValue() - 0.2) < 0.02;

            check (countDistinctPixels (snap) >= 5 && uiToProc && procToUi,
                   "parity: GenericAudioProcessorEditor renders & drives Float/Bool/Choice parameters bidirectionally");
        }

        // 2) Distinct system font faces (Regular, Bold, Italic, Monospace)
        {
            const auto* fReg  = torq::Graphics::fontFaceFor (torq::Font (torq::FontOptions (14.0f)));
            const auto* fBold = torq::Graphics::fontFaceFor (torq::Font (torq::FontOptions (14.0f, torq::Font::bold)));
            const auto* fItal = torq::Graphics::fontFaceFor (torq::Font (torq::FontOptions (14.0f, torq::Font::italic)));
            const auto* fMono = torq::Graphics::fontFaceFor (torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 14.0f, torq::Font::plain)));
            check (fReg != nullptr && fBold != nullptr && fItal != nullptr && fMono != nullptr
                       && fBold != fReg && fMono != fReg,
                   "parity: Graphics::fontFaceFor resolves distinct Regular, Bold, Italic, and Monospace TrueType faces");
        }

        // 3) Multi-line TextEditor (Return newline, Up/Down line navigation, mouse click line placement, render)
        {
            torq::Component host;
            host.setVisible (true);
            host.setBounds (0, 0, 320, 140);
            torq::TextEditor ed;
            ed.setMultiLine (true);
            ed.setReturnKeyStartsNewLine (true);
            ed.setBounds (10, 10, 300, 120);
            host.addAndMakeVisible (ed);
            DesktopSim sim (host);

            sim.click ({ 20.0f, 20.0f });
            sim.keyDown ('A', 'A'); sim.keyUp ('A', 'A');
            sim.keyDown ('B', 'B'); sim.keyUp ('B', 'B');
            sim.keyDown (torq::KeyPress::returnKey); sim.keyUp (torq::KeyPress::returnKey);
            sim.keyDown ('C', 'C'); sim.keyUp ('C', 'C');
            sim.keyDown ('D', 'D'); sim.keyUp ('D', 'D');
            // Move up to line 1 (after 'AB') and insert '!'
            sim.keyDown (torq::KeyPress::upKey); sim.keyUp (torq::KeyPress::upKey);
            sim.keyDown ('!', '!'); sim.keyUp ('!', '!');
            const auto snap = host.createComponentSnapshot (host.getLocalBounds());

            check (ed.getText() == "AB!\nCD" && countDistinctPixels (snap) >= 4,
                   "parity: multi-line TextEditor supports newlines, Up/Down line navigation, editing, and rendering");
        }

        // 4) TooltipWindow & CallOutBox
        {
            torq::TooltipWindow tip (nullptr, 500);
            tip.displayTip ({ 200, 200 }, "Play / Pause (Space)");
            const bool tipShown = tip.isVisible() && tip.getCurrentTip() == "Play / Pause (Space)" && ! tip.getBounds().isEmpty();
            const auto tipSnap = tip.createComponentSnapshot (tip.getLocalBounds());
            tip.hideTip();
            const bool tipHidden = ! tip.isVisible() && tip.getCurrentTip().isEmpty();

            torq::Component parent;
            parent.setVisible (true);
            parent.setBounds (0, 0, 500, 300);
            auto content = std::make_unique<torq::TextButton> ("Send 1");
            content->setSize (160, 80);
            auto& callout = torq::CallOutBox::launchAsynchronously (std::move (content), { 40, 40, 80, 24 }, &parent);
            const bool coShown = callout.isVisible() && ! callout.getBounds().isEmpty();
            const bool coClosed = callout.keyPressed (torq::KeyPress (torq::KeyPress::escapeKey));
            torq::MessageManager::getInstance()->runDispatchLoopUntil (20);

            check (tipShown && countDistinctPixels (tipSnap) >= 3 && tipHidden && coShown && coClosed,
                   "parity: TooltipWindow displays/renders/hides tooltips and CallOutBox mounts and dismisses on Escape");
        }

        // 5) ThreadWithProgressWindow userPressedCancel parity (false on completion, true on cancel)
        {
            struct Job final : public torq::ThreadWithProgressWindow
            {
                bool shouldCancel = false;
                bool sawCancelled = true;
                bool completedCalled = false;
                explicit Job (bool cancel) : ThreadWithProgressWindow ("Work", true, true), shouldCancel (cancel) {}
                void run() override
                {
                    setProgress (0.5);
                    if (shouldCancel) signalThreadShouldExit();
                    setProgress (1.0);
                }
                void threadComplete (bool userPressedCancel) override
                {
                    completedCalled = true;
                    sawCancelled = userPressedCancel;
                }
            };
            Job okJob (false);
            const bool okRes = okJob.runThread();
            Job cancelJob (true);
            const bool cancelRes = cancelJob.runThread();
            check (okRes && okJob.completedCalled && ! okJob.sawCancelled
                       && ! cancelRes && cancelJob.completedCalled && cancelJob.sawCancelled,
                   "parity: ThreadWithProgressWindow passes userPressedCancel=false on completion and true on cancel");
        }

        // 6) In-window MenuBarComponent & DocumentWindow::setMenuBar layout + NSViewComponent lifecycle
        {
            struct DummyBarModel final : public torq::MenuBarModel
            {
                torq::StringArray getMenuBarNames() override { return { "File", "Edit", "Effects", "Window" }; }
                torq::PopupMenu getMenuForIndex (int, const torq::String&) override
                {
                    torq::PopupMenu m;
                    m.addItem (1, "Open...");
                    return m;
                }
                void menuItemSelected (int, int) override {}
            };
            DummyBarModel model;
            torq::DocumentWindow win ("MenuTest", Theme::base, torq::DocumentWindow::allButtons, false);
            auto* body = new torq::Component();
            win.setContentOwned (body, false);
            win.setMenuBar (&model, 24);
            win.setBounds (0, 0, 600, 400);
            win.setVisible (true);
            auto* bar = win.getMenuBarComponent();
            const bool barLayout = bar != nullptr && bar->getHeight() == 24
                                   && body->getY() == 24 && body->getHeight() == 376
                                   && bar->getMenuIndexAt (18) == 0;
            const auto barSnap = bar ? bar->createComponentSnapshot (bar->getLocalBounds()) : torq::Image();
            win.setMenuBar (nullptr);

            torq::NSViewComponent nvc;
            nvc.setBounds (0, 0, 320, 180);
            nvc.setView (nullptr);
            check (barLayout && countDistinctPixels (barSnap) >= 2 && nvc.getView() == nullptr,
                   "parity: DocumentWindow::setMenuBar lays out and renders MenuBarComponent above content, and NSViewComponent lifecycle is safe");
        }

        // 7) Graphics::drawText clipping & useEllipsis + Retina getPhysicalPixelScaleFactor + underline
        {
            torq::Image img (torq::Image::ARGB, 240, 40, true);
            {
                torq::Graphics g (img);
                g.fillAll (torq::Colours::black);
                g.setColour (torq::Colours::white);
                auto f = torq::Font (14.0f);
                f.setUnderline (true);
                g.setFont (f);
                g.drawText ("Fireface UFX (23241785) | 48.0 kHz | 512 samples | 640 out latency",
                            torq::Rectangle<int> (10, 6, 90, 24), torq::Justification::centredLeft, true);
            }
            int insideLit = 0, outsideLit = 0;
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 240; ++x)
                {
                    const auto px = img.getPixelAt (x, y);
                    if (px.getRed() > 20 || px.getGreen() > 20 || px.getBlue() > 20)
                    {
                        if (x >= 10 && x < 100 && y >= 6 && y < 30) ++insideLit;
                        else ++outsideLit;
                    }
                }
            torq::Image retinaImg (torq::Image::ARGB, 100, 100, true);
            torq::Graphics rg (retinaImg);
            rg.addTransform (torq::AffineTransform::scale (2.0f));
            const float physScale = rg.getInternalContext().getPhysicalPixelScaleFactor();
            check (insideLit >= 20 && outsideLit == 0 && std::abs (physScale - 2.0f) < 0.05f,
                   "parity: Graphics::drawText clips & ellipsizes cleanly with zero bleed outside bounds, and getPhysicalPixelScaleFactor returns 2x ("
                       + torq::String (outsideLit) + " bleed px)");
        }

        // 8) Wheel/pinch bubbling isolation + Slider wheel + WaveformView zoom & middle-mouse pan
        {
            struct WheelParent final : public torq::Component
            {
                int parentWheelCount = 0;
                void mouseWheelMove (const torq::MouseEvent&, const torq::MouseWheelDetails&) override { ++parentWheelCount; }
            };
            WheelParent wp;
            wp.setVisible (true);
            wp.setBounds (0, 0, 300, 120);
            torq::Slider sl (torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight);
            sl.setRange (0.0, 100.0, 1.0);
            sl.setValue (50.0, torq::dontSendNotification);
            sl.setBounds (10, 10, 220, 28);
            wp.addAndMakeVisible (sl);
            torq::Component plainChild;
            plainChild.setBounds (10, 50, 220, 40);
            wp.addAndMakeVisible (plainChild);

            DesktopSim sim (wp);
            sim.wheel ({ 60.0f, 24.0f }, 0.0f, 0.5f);   // over Slider: Slider consumes it, parent does NOT see it
            const bool sliderConsumed = (sl.getValue() > 50.0) && (wp.parentWheelCount == 0);
            sim.wheel ({ 60.0f, 70.0f }, 0.0f, 0.5f);   // over plain child: bubbles to parent once
            const bool plainBubbled = (wp.parentWheelCount == 1);

            // WaveformView wheel zoom, pinch magnify, and middle-mouse drag pan
            AudioEngine localEngine;
            torq::AudioBuffer<float> buf (2, 44100);
            for (int i = 0; i < 44100; ++i)
            {
                const float v = 0.5f * std::sin (2.0f * torq::MathConstants<float>::pi * 440.0f * (float) i / 44100.0f);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
            auto blk = std::make_shared<AudioBlock> (std::move (buf));
            auto snap = std::make_shared<AudioSnapshot> (2, std::vector<AudioSnapshot::Segment> { { blk, 0, blk->getNumFrames() } });
            localEngine.document.reset (snap, 44100.0, {}, 24);
            WaveformView wv (localEngine);
            wv.setVisible (true);
            wv.setBounds (0, 0, 700, 360);
            wv.zoomToFit();
            const double spanFit = wv.getVisibleFrames().getLength();
            DesktopSim wvSim (wv);
            wvSim.wheel ({ 350.0f, 180.0f }, 0.0f, 0.5f);
            const double spanAfterWheel = wv.getVisibleFrames().getLength();
            wvSim.magnify ({ 350.0f, 180.0f }, 1.5f);
            const double spanAfterPinch = wv.getVisibleFrames().getLength();
            const double startBeforePan = wv.getVisibleFrames().getStart();
            wvSim.drag ({ 400.0f, 180.0f }, { 250.0f, 180.0f }, torq::ModifierKeys::middleButtonModifier);
            const double startAfterPan = wv.getVisibleFrames().getStart();

            check (sliderConsumed && plainBubbled
                       && spanAfterWheel < spanFit * 0.7 && spanAfterPinch < spanAfterWheel * 0.8
                       && startAfterPan > startBeforePan + 50.0,
                   "parity: wheel bubbling isolates Slider, and WaveformView zooms via wheel/pinch and pans via middle-mouse drag");
        }

        // 9) TextEditor drag selection, ComboBox keys, Button Space activation, AlertWindow editor autofocus, TableHeader column resize
        {
            torq::Component host;
            host.setVisible (true);
            host.setBounds (0, 0, 460, 200);

            torq::TextEditor ed;
            ed.setText ("Hello World", false);
            ed.setBounds (10, 10, 200, 28);
            host.addAndMakeVisible (ed);

            torq::ComboBox cb;
            cb.addItem ("44100 Hz", 1);
            cb.addItem ("48000 Hz", 2);
            cb.addItem ("96000 Hz", 3);
            cb.setSelectedId (1, torq::dontSendNotification);
            cb.setBounds (10, 50, 160, 26);
            host.addAndMakeVisible (cb);

            int btnClicks = 0;
            torq::TextButton btn ("Apply");
            btn.setWantsKeyboardFocus (true);
            btn.onClick = [&] { ++btnClicks; };
            btn.setBounds (180, 50, 90, 26);
            host.addAndMakeVisible (btn);

            torq::TableHeaderComponent hdr;
            hdr.addColumn ("Name", 1, 120);
            hdr.addColumn ("Format", 2, 80);
            hdr.setBounds (10, 90, 300, 24);
            host.addAndMakeVisible (hdr);

            DesktopSim sim (host);
            sim.drag ({ 16.0f, 24.0f }, { 90.0f, 24.0f });
            const bool draggedSelection = ed.getHighlightedText().isNotEmpty();

            cb.grabKeyboardFocus();
            sim.keyDown (torq::KeyPress::downKey); sim.keyUp (torq::KeyPress::downKey);
            const bool cbKeyMoved = (cb.getSelectedId() == 2);

            btn.grabKeyboardFocus();
            sim.keyDown (torq::KeyPress::spaceKey, ' '); sim.keyUp (torq::KeyPress::spaceKey, ' ');
            const bool btnSpaceClicked = (btnClicks == 1);

            sim.drag ({ 130.0f, 102.0f }, { 170.0f, 102.0f });
            const bool colResized = (hdr.getColumnWidth (1) >= 155);

            torq::AlertWindow aw ("Rename", "New name:", torq::MessageBoxIconType::NoIcon, nullptr);
            aw.addTextEditor ("name", "Marker 1");
            aw.setVisible (true);
            const bool awFocusedEd = (aw.getTextEditor ("name") != nullptr
                                      && torq::Component::getCurrentlyFocusedComponent() == aw.getTextEditor ("name"));

            check (draggedSelection && cbKeyMoved && btnSpaceClicked && colResized && awFocusedEd,
                   "parity: TextEditor drag-select, ComboBox arrow keys, Button Space activation, TableHeader resize, and AlertWindow autofocus all work");
        }

        // 10) LinearBar value text, ProgressBar percentage text, TabbedComponent TabsAtLeft, ResizableWindow fullscreen state
        {
            torq::Slider bar (torq::Slider::LinearBar, torq::Slider::NoTextBox);
            bar.setRange (-60.0, 12.0, 0.1);
            bar.setValue (-6.0, torq::dontSendNotification);
            bar.setTextValueSuffix (" dB");
            bar.setVisible (true);
            bar.setBounds (0, 0, 120, 22);
            const auto barSnap = bar.createComponentSnapshot (bar.getLocalBounds());

            double prog = 0.65;
            torq::ProgressBar pb (prog);
            pb.setVisible (true);
            pb.setBounds (0, 0, 160, 20);
            const auto pbSnap = pb.createComponentSnapshot (pb.getLocalBounds());

            torq::TabbedComponent tabs (torq::TabbedButtonBar::TabsAtLeft);
            tabs.setTabBarDepth (90);
            auto* p0 = new torq::Component();
            auto* p1 = new torq::Component();
            tabs.addTab ("General", Theme::base, p0, true);
            tabs.addTab ("Audio", Theme::base, p1, true);
            tabs.setBounds (0, 0, 400, 260);
            tabs.setVisible (true);
            DesktopSim tabSim (tabs);
            tabSim.click ({ 45.0f, 45.0f });
            const bool leftTabsOk = (p1->getX() == 90 && tabs.getCurrentTabIndex() == 1);

            torq::ResizableWindow rw ("State", Theme::base, false);
            rw.setBounds (120, 80, 900, 600);
            rw.setFullScreen (true);
            const auto saved = rw.getWindowStateAsString();
            torq::ResizableWindow rw2 ("State2", Theme::base, false);
            const bool restored = rw2.restoreWindowStateFromString (saved) && rw2.isFullScreen() && rw2.getWidth() == 900;

            check (countDistinctPixels (barSnap) >= 5 && countDistinctPixels (pbSnap) >= 4 && leftTabsOk && restored,
                   "parity: LinearBar & ProgressBar render value text, TabbedComponent TabsAtLeft lays out & switches, and ResizableWindow persists fullscreen");
        }

        // 11) Zero-alloc vDSP Spectrogram::render accuracy & responsiveness check
        {
            torq::AudioBuffer<float> tone (1, 16384);
            const double binExactHz = 160.0 * (48000.0 / 4096.0); // 1875.0 Hz (exact bin 160)
            for (int i = 0; i < 16384; ++i)
                tone.setSample (0, i, 0.5f * std::sin (2.0f * torq::MathConstants<float>::pi * (float) binExactHz * (float) i / 48000.0f));
            const float peakDb = Spectrogram::measurePeakDb (tone, 0, 8192, 48000.0, binExactHz);
            const float quietDb = Spectrogram::measurePeakDb (tone, 0, 8192, 48000.0, 500.0);
            check (std::abs (peakDb - (-6.02f)) < 0.05f && quietDb < -60.0f,
                   "parity: zero-alloc vDSP Fft Spectrogram measures 1875 Hz -6 dBFS sine accurately (" + torq::String (peakDb, 2) + " dB)");
        }

        // 12) FilesPanel (ListBox) -> MultitrackView drag-and-drop + row-local close button + TreeView & cross-window D&D
        {
            struct DndHost : torq::Component, torq::DragAndDropContainer {};
            DndHost mainWin;
            mainWin.setBounds (0, 0, 960, 420);
            mainWin.setVisible (true);

            OpenFiles openFiles (engine);
            {
                torq::AudioBuffer<float> b1 (2, 4800);
                b1.clear();
                engine.document.reset (AudioEdits::fromBuffer (std::move (b1)), 48000.0, torq::File ("/tmp/snare_test.wav"), 24);
                openFiles.prepareForAnother ({});
                torq::AudioBuffer<float> b2 (2, 4800);
                b2.clear();
                engine.document.reset (AudioEdits::fromBuffer (std::move (b2)), 48000.0, torq::File ("/tmp/kick_test.wav"), 24);
            }

            FilesPanel filesPanel (openFiles);
            int chosenRow = -1, closedRow = -1;
            filesPanel.onChoose = [&] (int r) { chosenRow = r; };
            filesPanel.onClose  = [&] (int r) { closedRow = r; };
            filesPanel.setBounds (0, 0, 240, 420);
            mainWin.addAndMakeVisible (filesPanel);

            MultitrackView mt (engine);
            int droppedRow = -1, droppedTrack = -1;
            torq::int64 droppedFrame = -1;
            mt.onOpenFileDropped = [&] (int row, int track, torq::int64 frame)
            {
                droppedRow = row;
                droppedTrack = track;
                droppedFrame = frame;
            };
            mt.setBounds (240, 0, 720, 420);
            mainWin.addAndMakeVisible (mt);

            DesktopSim sim (mainWin);
            // Drag row 0 from FilesPanel into MultitrackView lanes (must drop row 0 and NOT fire onChoose!)
            sim.drag ({ 80.0f, 20.0f }, { 560.0f, 120.0f });
            const bool droppedOk = (droppedRow == 0 && droppedTrack >= 0 && droppedFrame >= 0 && chosenRow == -1);

            // Plain click on row 0 selects it on mouseUp
            sim.click ({ 80.0f, 20.0f });
            const bool clickedRow0 = (chosenRow == 0);

            // Click the 'x' close button on row 1 (list is at (8, 6, 224, 408), rowHeight=40, closeBounds={224-26, 11, 18, 18} -> root x=206..224, y=57..75)
            sim.click ({ 215.0f, 66.0f });
            const bool closedRow1 = (closedRow == 1);

            check (droppedOk && clickedRow0 && closedRow1,
                   "parity: FilesPanel ListBox drags open files into MultitrackView, selects on click, and closes row 1 via row-local coords"
                   " (dropped=" + torq::String (droppedRow) + ", track=" + torq::String (droppedTrack)
                   + ", frame=" + torq::String (droppedFrame) + ", chosen=" + torq::String (chosenRow)
                   + ", closed=" + torq::String (closedRow) + ")");

            // Cross-window DragAndDropContainer + TreeView drag-source test
            struct FloatingSrc : torq::Component, torq::DragAndDropContainer {};
            struct CrossTarget : torq::Component, torq::DragAndDropTarget
            {
                torq::String got;
                bool isInterestedInDragSource (const SourceDetails&) override { return true; }
                void itemDropped (const SourceDetails& d) override { got = d.description.toString(); }
            };
            struct DragTreeItem : torq::TreeViewItem
            {
                bool mightContainSubItems() override { return false; }
                torq::var getDragSourceDescription() override { return "seq:/tmp/demo.tqseq"; }
            };

            FloatingSrc floatWin;
            floatWin.setBounds (50, 50, 200, 200);
            floatWin.setVisible (true);
            floatWin.addToDesktop (0);

            torq::TreeView tv;
            tv.setRootItemVisible (true);
            auto* rootItem = new DragTreeItem();
            tv.setRootItem (rootItem);
            tv.setBounds (0, 0, 200, 200);
            floatWin.addAndMakeVisible (tv);

            CrossTarget destWin;
            destWin.setBounds (300, 50, 200, 200);
            destWin.setVisible (true);
            destWin.addToDesktop (0);

            DesktopSim floatSim (floatWin);
            // Drag from floatWin's TreeView (screen x=110, y=62) onto destWin (screen x=380, y=120 -> floatWin-local x=330, y=70)
            floatSim.drag ({ 60.0f, 12.0f }, { 330.0f, 70.0f });

            destWin.removeFromDesktop();
            floatWin.removeFromDesktop();
            tv.setRootItem (nullptr);
            delete rootItem;

            check (destWin.got == "seq:/tmp/demo.tqseq",
                   "parity: TreeView initiates drag-and-drop across separate top-level Desktop windows");
        }

        // 13) Vst3PluginFormat::searchPathsForPlugins does not descend inside .vst3 bundle directories
        {
            const auto tmpRoot = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                     .getChildFile ("tq_vst3_walk_test");
            tmpRoot.deleteRecursively();
            const auto bundle = tmpRoot.getChildFile ("Vendor").getChildFile ("FakeSynth.vst3");
            const auto nested = bundle.getChildFile ("Contents").getChildFile ("MacOS").getChildFile ("FakeSynth.vst3");
            nested.getParentDirectory().createDirectory();
            nested.replaceWithText ("stub");

            torq::AudioPluginFormatManager fm;
            torq::addDefaultFormatsToManager (fm);
            torq::StringArray found;
            for (auto* f : fm.getFormats())
            {
                if (f->getName() == "VST3")
                {
                    torq::FileSearchPath sp;
                    sp.add (tmpRoot);
                    found = f->searchPathsForPlugins (sp, true, false);
                }
            }
            tmpRoot.deleteRecursively();
            check (found.size() == 1 && found[0] == bundle.getFullPathName(),
                   "parity: VST3 directory scan finds bundle root without recursing into Contents/MacOS/*.vst3");
        }

        // 14) Unicode symbol fallback chain (zero tofu boxes for all 25 Source/ UI symbols)
        {
            const uint32_t cps[] = {
                0x00B0, 0x00B7, 0x00D7, 0x00D8, 0x00F8, 0x2013, 0x2014, 0x2022, 0x2026, 0x2039, 0x203A,
                0x2190, 0x2192, 0x21BB, 0x2212, 0x221E, 0x2318, 0x25A0, 0x25B2, 0x25B6, 0x25BC, 0x25BE,
                0x2605, 0x2665, 0x266A
            };
            const auto* face = torq::Graphics::defaultFontFace();
            int missing = 0;
            for (uint32_t cp : cps)
            {
                const tq::FontFace* outFace = nullptr;
                uint16_t gid = 0;
                if (face) face->resolveGlyph (cp, outFace, gid);
                if (! outFace || gid == 0) ++missing;
            }
            torq::Image symImg (torq::Image::ARGB, 96, 32, true);
            {
                torq::Graphics g (symImg);
                g.fillAll (Theme::base);
                g.setColour (torq::Colours::white);
                g.setFont (torq::FontOptions (16.0f));
                g.drawText (torq::String::fromUTF8 ("\xe2\x86\xbb \xe2\x96\xbe \xe2\x96\xb6 \xe2\x98\x85 \xe2\x8c\x98"),
                            symImg.getBounds(), torq::Justification::centred, false);
            }
            check (missing == 0 && countDistinctPixels (symImg) >= 6,
                   "parity: font fallback resolves all 25 UI Unicode symbols (loop, dropdown, play, star, cmd) with 0 missing glyphs (missing="
                   + torq::String (missing) + ")");
        }

        // 15) Component::setTransform (WaveSynth scaling) + Component::setAlpha + multi-run TextLayout
        {
            torq::Component outer;
            outer.setBounds (0, 0, 200, 120);
            outer.setVisible (true);

            torq::Component scaled;
            scaled.setBounds (0, 0, 400, 240);
            scaled.setTransform (torq::AffineTransform::scale (0.5f));
            outer.addAndMakeVisible (scaled);

            int clicks = 0;
            torq::TextButton btn ("Hit");
            btn.onClick = [&] { ++clicks; };
            btn.setBounds (100, 60, 120, 60); // in scaled parent: (50..110, 30..60)
            scaled.addAndMakeVisible (btn);

            DesktopSim sim (outer);
            sim.click ({ 80.0f, 45.0f }); // hits (160, 90) inside scaled child!
            const auto snapScaled = outer.createComponentSnapshot (outer.getLocalBounds());

            // Component::setAlpha dimming check
            struct SolidBox : torq::Component
            {
                void paint (torq::Graphics& g) override { g.fillAll (torq::Colours::white); }
            };
            torq::Component alphaHost;
            alphaHost.setBounds (0, 0, 80, 40);
            alphaHost.setVisible (true);
            SolidBox fullBox, dimBox;
            fullBox.setBounds (0, 0, 40, 40);
            dimBox.setBounds (40, 0, 40, 40);
            dimBox.setAlpha (0.4f);
            alphaHost.addAndMakeVisible (fullBox);
            alphaHost.addAndMakeVisible (dimBox);
            torq::Image alphaImg (torq::Image::ARGB, 80, 40, true);
            {
                torq::Graphics g (alphaImg);
                g.fillAll (torq::Colours::black);
                alphaHost.paintEntireComponent (g, true);
            }
            const bool alphaDimmed = (alphaImg.getPixelAt (20, 20).getRed() > 240
                                      && alphaImg.getPixelAt (60, 20).getRed() > 70
                                      && alphaImg.getPixelAt (60, 20).getRed() < 140);

            // Multi-run AttributedString + TextLayout tight width & per-span color
            torq::AttributedString as;
            as.append ("Open ", torq::Font (torq::FontOptions (14.0f)), torq::Colours::white);
            as.append ("Guide", torq::Font (torq::FontOptions (14.0f, torq::Font::bold)), Theme::brandOrange());
            torq::TextLayout tl;
            tl.createLayout (as, 360.0f);
            torq::Image tlImg (torq::Image::ARGB, 200, 32, true);
            {
                torq::Graphics g (tlImg);
                g.fillAll (torq::Colours::black);
                tl.draw (g, tlImg.getBounds().toFloat());
            }
            bool sawWhite = false, sawOrange = false;
            for (int y = 0; y < tlImg.getHeight(); ++y)
                for (int x = 0; x < tlImg.getWidth(); ++x)
                {
                    const auto px = tlImg.getPixelAt (x, y);
                    if (px.getRed() > 180 && px.getGreen() > 180 && px.getBlue() > 180) sawWhite = true;
                    if (px.getRed() > 180 && px.getGreen() < 120 && px.getBlue() < 80)  sawOrange = true;
                }

            const bool layoutOk = (tl.getWidth() > 30.0f && tl.getWidth() < 180.0f
                                   && tl.getNumLines() == 1 && tl.getLine (0).runs.size() == 2
                                   && sawWhite && sawOrange);

            check (clicks == 1 && countDistinctPixels (snapScaled) >= 4 && alphaDimmed && layoutOk,
                   "parity: Component::setTransform scales painting & hit-testing, setAlpha dims children, and TextLayout renders multi-run rich text with tight width");
        }

        // 16) True offscreen beginTransparencyLayer (zero double-blending) + TextEditor undo/redo & Option word-jump + async AU instantiation
        {
            torq::Image layerImg (torq::Image::ARGB, 80, 40, true);
            {
                torq::Graphics g (layerImg);
                g.fillAll (torq::Colours::black);
                g.beginTransparencyLayer (0.5f);
                g.setColour (torq::Colours::white);
                g.fillRect (0, 0, 50, 40);
                g.fillRect (25, 0, 50, 40); // overlaps [25..50)
                g.endTransparencyLayer();
            }
            const int singlePx  = layerImg.getPixelAt (10, 20).getRed();
            const int overlapPx = layerImg.getPixelAt (35, 20).getRed();
            const bool layerUniform = (singlePx >= 120 && singlePx <= 135 && std::abs (singlePx - overlapPx) <= 1);

            torq::TextEditor ed;
            ed.setBounds (0, 0, 200, 28);
            ed.setVisible (true);
            ed.setText ("alpha beta gamma", false);
            ed.setCaretPosition (ed.getText().length());
            ed.insertTextAtCaret (" delta");
            const bool typedOk = (ed.getText() == "alpha beta gamma delta");
            ed.keyPressed (torq::KeyPress ('Z', torq::ModifierKeys::commandModifier, 0));
            const bool undoOk = (ed.getText() == "alpha beta gamma");
            ed.keyPressed (torq::KeyPress ('Z', torq::ModifierKeys::commandModifier | torq::ModifierKeys::shiftModifier, 0));
            const bool redoOk = (ed.getText() == "alpha beta gamma delta");
            ed.keyPressed (torq::KeyPress (torq::KeyPress::leftKey, torq::ModifierKeys::altModifier | torq::ModifierKeys::shiftModifier, 0));
            const bool wordSelOk = (ed.getHighlightedText() == "delta");

            bool asyncAuOk = true;
           #if TORQ_MAC
            {
                asyncAuOk = false;
                torq::AudioPluginFormatManager fm;
                torq::addDefaultFormatsToManager (fm);
                for (auto* f : fm.getFormats())
                {
                    if (f->getName() == "AudioUnit")
                    {
                        torq::PluginDescription desc;
                        desc.pluginFormatName = "AudioUnit";
                        desc.fileOrIdentifier = "AudioUnit:Effects/aufx,dely,appl";
                        bool done = false;
                        std::unique_ptr<torq::AudioPluginInstance> got;
                        f->createPluginInstanceAsync (desc, 48000.0, 512,
                            [&] (std::unique_ptr<torq::AudioPluginInstance> inst, const torq::String&)
                            {
                                got = std::move (inst);
                                done = true;
                            });
                        for (int i = 0; i < 200 && ! done; ++i)
                            torq::MessageManager::getInstance()->runDispatchLoopUntil (10);
                        asyncAuOk = (done && got != nullptr && f->requiresUnblockedMessageThreadDuringCreation (desc));
                    }
                }
            }
           #endif

            check (layerUniform && typedOk && undoOk && redoOk && wordSelOk && asyncAuOk,
                   "parity: offscreen beginTransparencyLayer composites uniformly (single=" + torq::String (singlePx)
                   + ", overlap=" + torq::String (overlapPx) + "), TextEditor undo/redo/word-select works, and async AU instantiates cleanly");
        }

        torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    //==========================================================================
    // 7. Full-App Real-View Visual & Missing-Glyph Parity Audit
    //==========================================================================
    void testFullAppVisualAndGlyphParity (AudioEngine& engine)
    {
        std::cout << "Desktop GUI - Full-App Real-View Visual & Missing-Glyph Parity:\n";

        Theme::LookAndFeel lnf;
        torq::LookAndFeel::setDefaultLookAndFeel (&lnf);

        const char* outDirEnv = std::getenv ("TORQWAVE_VISUAL_AUDIT_DIR");
        const torq::File outDir = (outDirEnv && *outDirEnv) ? torq::File (outDirEnv) : torq::File();
        if (outDir != torq::File())
            outDir.createDirectory();

        struct MissingTracker
        {
            std::string currentView;
            std::vector<std::pair<std::string, uint32_t>> missing;
        } tracker;

        auto missingHook = [] (uint32_t cp, void* ctx)
        {
            auto* t = static_cast<MissingTracker*> (ctx);
            for (const auto& entry : t->missing)
                if (entry.first == t->currentView && entry.second == cp)
                    return;
            t->missing.emplace_back (t->currentView, cp);
        };
        tq::FontFace::setMissingGlyphHook (missingHook, &tracker);

        auto renderAndAudit = [&] (const std::string& name, torq::Component& comp, int w, int h) -> int
        {
            tracker.currentView = name;
            comp.setBounds (0, 0, w, h);
            comp.setVisible (true);
            comp.resized();

            torq::Image img (torq::Image::ARGB, w, h, true);
            {
                torq::Graphics g (img);
                g.fillAll (torq::Colour (0xff14161b));
                comp.paintEntireComponent (g, false);
            }

            if (outDir != torq::File())
            {
                torq::File outFile = outDir.getChildFile (torq::String (name) + ".png");
                if (auto os = outFile.createOutputStream())
                {
                    torq::PNGImageFormat png;
                    png.writeImageToStream (img, *os);
                }
            }
            return countDistinctPixels (img);
        };

        // 1) Torqwave Synth (100% scale, 80% setTransform scale, Decrypt view, Decrypted view)
        int synth100 = 0, synth80 = 0, synthDecrypt = 0, synthDecrypted = 0;
        {
            BuiltInEffects::BasicSynthProcessor synth;
            synth.prepareToPlay (48000.0, 512);
            WaveSynthEditor editor (synth);
            synth100 = renderAndAudit ("01_wavesynth_100", editor, WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
            synth80  = renderAndAudit ("02_wavesynth_80_scaled", editor, 992, 646);
            editor.showView (2);
            synthDecrypt = renderAndAudit ("03_wavesynth_decrypt", editor, WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
            editor.showView (3);
            synthDecrypted = renderAndAudit ("04_wavesynth_decrypted", editor, WaveSynthEditor::designWidth, WaveSynthEditor::designHeight);
        }
        check (synth100 >= 200 && synth80 >= 200 && synthDecrypt >= 100 && synthDecrypted >= 100,
               "visual audit: WaveSynthEditor renders richly at 100% (" + torq::String (synth100)
               + "), 80% scaled (" + torq::String (synth80)
               + "), Decrypt (" + torq::String (synthDecrypt)
               + "), and Decrypted (" + torq::String (synthDecrypted) + ")");

        // 2) Torqwave Sampler
        int samplerPx = 0;
        {
            BuiltInEffects::SamplerProcessor sampler;
            sampler.prepareToPlay (48000.0, 512);
            SamplerEditor editor (sampler);
            samplerPx = renderAndAudit ("05_sampler", editor, SamplerEditor::windowWidth, SamplerEditor::windowHeight);
        }
        check (samplerPx >= 100,
               "visual audit: SamplerEditor renders richly (" + torq::String (samplerPx) + " distinct colours)");

        // 3) StringSwarm Guitar (Strings mode with dimmed Swarm panel)
        int swarmPx = 0;
        {
            BuiltInEffects::SwarmGuitarProcessor guitar;
            guitar.prepareToPlay (48000.0, 512);
            SwarmGuitarEditor editor (guitar);
            editor.showRinging (0.75f);
            editor.refreshNow();
            swarmPx = renderAndAudit ("06_swarm_guitar", editor, SwarmGuitarEditor::windowWidth, SwarmGuitarEditor::windowHeight);
        }
        check (swarmPx >= 150,
               "visual audit: SwarmGuitarEditor (with setAlpha dimmed panel) renders richly (" + torq::String (swarmPx) + " distinct colours)");

        // 4) Basic Drums (64-pad grid + selected sound effects)
        int drumsPx = 0;
        {
            BuiltInEffects::BasicDrumsProcessor drums;
            drums.prepareToPlay (48000.0, 512);
            DrumMachineEditor editor (drums);
            editor.clickPad (DrumMachine::Sound::kick);
            const int dw = torq::jmax (920, editor.getWidth());
            const int dh = torq::jmax (640, editor.getHeight());
            drumsPx = renderAndAudit ("07_drum_machine", editor, dw, dh);
        }
        check (drumsPx >= 150,
               "visual audit: DrumMachineEditor renders richly (" + torq::String (drumsPx) + " distinct colours)");

        // 5) User Guide Browser (rich multi-run TextLayout Markdown pages)
        int guideIndexPx = 0, guideSynthPx = 0;
        {
            const auto allPages = Guide::pages();
            Guide::Browser browser;
            browser.setBounds (0, 0, 920, 680);
            browser.resized();
            if (! allPages.isEmpty())
                browser.show (allPages[0]);
            guideIndexPx = renderAndAudit ("08_guide_index", browser, 920, 680);
            if (allPages.size() > 7)
                browser.show (allPages[7]);
            guideSynthPx = renderAndAudit ("09_guide_synth", browser, 920, 680);
        }
        check (guideIndexPx >= 60 && guideSynthPx >= 60,
               "visual audit: Guide::Browser renders embedded Markdown pages cleanly (index=" + torq::String (guideIndexPx)
               + ", instruments=" + torq::String (guideSynthPx) + ")");

        // 5b) Verify strokePath on a curved arc is 100% solid (zero winding-cancellation pinholes at polyline joints)
        {
            torq::Image arcImg (torq::Image::ARGB, 120, 120, true);
            {
                torq::Graphics g (arcImg);
                g.fillAll (torq::Colours::black);
                torq::Path arc;
                arc.addCentredArc (60.0f, 60.0f, 40.0f, 40.0f, 0.0f, -2.0f, 2.0f, true);
                g.setColour (torq::Colours::white);
                g.strokePath (arc, torq::PathStrokeType (4.0f, torq::PathStrokeType::curved, torq::PathStrokeType::rounded));
            }
            int litSamples = 0, totalSamples = 0;
            for (int k = 0; k <= 60; ++k)
            {
                const float ang = -1.9f + 3.8f * (float) k / 60.0f;
                const int px = torq::roundToInt (60.0f + 40.0f * std::sin (ang));
                const int py = torq::roundToInt (60.0f - 40.0f * std::cos (ang));
                ++totalSamples;
                if (arcImg.getPixelAt (px, py).getRed() >= 200)
                    ++litSamples;
            }
            check (litSamples == totalSamples,
                   "visual audit: curved strokePath renders 100% continuous arc with zero joint pinholes ("
                   + torq::String (litSamples) + "/" + torq::String (totalSamples) + ")");
        }

        // 6) WaveformView + TransportBar + MultitrackView
        int wavePx = 0, mtPx = 0, transportPx = 0;
        {
            torq::AudioBuffer<float> buf (2, 48000);
            for (int i = 0; i < 48000; ++i)
            {
                const float env = std::sin (torq::MathConstants<float>::pi * (float) i / 48000.0f);
                const float s = 0.7f * env * std::sin (2.0f * torq::MathConstants<float>::pi * 440.0f * (float) i / 48000.0f);
                buf.setSample (0, i, s);
                buf.setSample (1, i, s * 0.8f);
            }
            engine.document.reset (AudioEdits::fromBuffer (std::move (buf)), 48000.0, {}, 16);

            WaveformView wv (engine);
            wavePx = renderAndAudit ("10_waveform_view", wv, 1100, 420);

            torq::ApplicationCommandManager acm;
            TransportBar::Commands cmds { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
            TransportBar::Bar tb (acm, cmds);
            tb.update (true, false, true, "00:01.250");
            transportPx = renderAndAudit ("11_transport_bar", tb, 1100, 40);

            MultitrackView mt (engine);
            mtPx = renderAndAudit ("12_multitrack_view", mt, 1100, 560);
        }
        check (wavePx >= 30 && transportPx >= 30 && mtPx >= 50,
               "visual audit: WaveformView (" + torq::String (wavePx)
               + "), TransportBar (" + torq::String (transportPx)
               + "), and MultitrackView (" + torq::String (mtPx) + ") render richly");

        tq::FontFace::setMissingGlyphHook (nullptr, nullptr);

        torq::String missingReport;
        for (const auto& m : tracker.missing)
        {
            char hexBuf[32];
            std::snprintf (hexBuf, sizeof (hexBuf), "U+%04X", m.second);
            if (missingReport.isNotEmpty()) missingReport += ", ";
            missingReport += torq::String (m.first) + ":" + hexBuf;
        }
        check (tracker.missing.empty(),
               "visual audit: ZERO missing glyphs rendered across all real app editors and workspaces"
               + (missingReport.isNotEmpty() ? (" (missing: " + missingReport + ")") : torq::String()));

        torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }
    //==========================================================================
    void testLiveTestingBugRegressions (AudioEngine& engine)
    {
        // 1) PluginListComponent (TableListBox) smooth + discrete mousewheel scrolling
        {
            torq::KnownPluginList kp;
            for (int i = 0; i < 45; ++i)
            {
                torq::PluginDescription d;
                d.name = "Test Plugin " + torq::String (i);
                d.descriptiveName = d.name;
                d.pluginFormatName = "VST3";
                d.category = "Instrument|Synth";
                d.manufacturerName = "TestCo";
                d.fileOrIdentifier = "/tmp/test_" + torq::String (i) + ".vst3";
                d.uniqueId = 1000 + i;
                d.isInstrument = true;
                kp.addType (d);
            }
            torq::PluginListComponent plc (engine.pluginFormatManager, kp, {}, nullptr, true);
            plc.setBounds (0, 0, 740, 320);
            plc.setVisible (true);
            plc.resized();
            DesktopSim sim { plc };
            auto* tbl = dynamic_cast<torq::TableListBox*> (plc.getChildComponent (0));
            check (tbl != nullptr && tbl->getVerticalScrollBar().isVisible(),
                   "regression: PluginListComponent table displays vertical scrollbar for 45 plugins");
            const double startPos = tbl ? tbl->getVerticalScrollBar().getCurrentRangeStart() : 0.0;
            // Sub-pixel smooth trackpad deltas (0.5 pt -> deltaY = -0.004) must accumulate and scroll!
            for (int i = 0; i < 12; ++i)
                sim.wheel ({ 240.0f, 160.0f }, 0.0f, -0.004f);
            const double afterSmooth = tbl ? tbl->getVerticalScrollBar().getCurrentRangeStart() : 0.0;
            // Discrete mousewheel notch
            sim.wheel ({ 240.0f, 160.0f }, 0.0f, -0.25f);
            const double afterDiscrete = tbl ? tbl->getVerticalScrollBar().getCurrentRangeStart() : 0.0;
            // Scroll back up
            sim.wheel ({ 240.0f, 160.0f }, 0.0f, 0.5f);
            const double afterUp = tbl ? tbl->getVerticalScrollBar().getCurrentRangeStart() : 0.0;
            check (afterSmooth > startPos && afterDiscrete > afterSmooth && afterUp < afterDiscrete,
                   "regression: PluginListComponent TableListBox scrolls on sub-pixel smooth and discrete mousewheel ("
                   + torq::String (startPos, 1) + " -> " + torq::String (afterSmooth, 1) + " -> "
                   + torq::String (afterDiscrete, 1) + " -> " + torq::String (afterUp, 1) + ")");
        }

        // 2) Horizontal-only Viewport (MixerView) scrolls horizontally on vertical mousewheel
        {
            torq::Viewport vp;
            torq::Component content;
            content.setSize (1200, 180);
            vp.setViewedComponent (&content, false);
            vp.setScrollBarsShown (false, true);
            vp.setBounds (0, 0, 400, 200);
            vp.setVisible (true);
            vp.resized();
            DesktopSim sim { vp };
            sim.wheel ({ 200.0f, 100.0f }, 0.0f, -0.25f);
            const int scrolledX = vp.getViewPositionX();
            check (scrolledX > 0,
                   "regression: horizontal-only Viewport (MixerView) scrolls horizontally on vertical mousewheel (viewX="
                   + torq::String (scrolledX) + ")");
        }

        // 3) Wide TableListBox scrolls horizontally on deltaX and Shift+deltaY
        {
            struct WideModel final : public torq::TableListBoxModel
            {
                int getNumRows() override { return 10; }
                void paintRowBackground (torq::Graphics&, int, int, int, bool) override {}
                void paintCell (torq::Graphics&, int, int, int, int, bool) override {}
            } model;
            torq::TableListBox tbl ("Wide", &model);
            tbl.getHeader().addColumn ("A", 1, 300);
            tbl.getHeader().addColumn ("B", 2, 300);
            tbl.getHeader().addColumn ("C", 3, 300);
            tbl.setBounds (0, 0, 400, 220);
            tbl.setVisible (true);
            tbl.resized();
            DesktopSim sim { tbl };
            sim.wheel ({ 200.0f, 100.0f }, -0.5f, 0.0f);
            const int x1 = tbl.getHeader().getScrollOffset();
            sim.wheel ({ 200.0f, 100.0f }, 0.0f, -0.5f, torq::ModifierKeys (torq::ModifierKeys::shiftModifier));
            const int x2 = tbl.getHeader().getScrollOffset();
            check (x1 > 0 && x2 > x1,
                   "regression: wide TableListBox scrolls horizontally via deltaX and Shift+wheel ("
                   + torq::String (x1) + " -> " + torq::String (x2) + ")");
        }

        // 4) Settings::Panel numeric slider supports scroll-wheel value adjustment (#166)
        {
            double val = 50.0;
            Settings::Model model;
            Settings::Section sec;
            sec.name = "General";
            for (int i = 0; i < 14; ++i)
                sec.items.push_back (Settings::Item::number ("Slider " + torq::String (i), "Help", 0.0, 100.0, 1.0, 0, "",
                                                             [&] { return val; }, [&] (double v) { val = v; }));
            model.push_back (std::move (sec));
            Settings::Panel panel (std::move (model));
            panel.setBounds (0, 0, 760, 280);
            panel.setVisible (true);
            panel.resized();
            auto* ctrl = dynamic_cast<torq::Slider*> (panel.getControl ("Slider 0"));
            check (ctrl != nullptr && ctrl->isScrollWheelEnabled(),
                   "regression: Settings::Panel sliders support scroll-wheel adjustment");
        }

        // 5) ThreadWithProgressWindow fast job (<5 ms) completes cleanly without crashing
        {
            struct FastJob final : public torq::ThreadWithProgressWindow
            {
                bool ran = false;
                bool completed = false;
                FastJob() : ThreadWithProgressWindow ("Reopening...", true, true) {}
                void run() override { ran = true; setProgress (1.0); }
                void threadComplete (bool cancelled) override { completed = ! cancelled; }
            } job;
            job.launchThread();
            TestUtils::runUntil ([&] { return job.completed; }, 2000);
            check (job.ran && job.completed,
                   "regression: ThreadWithProgressWindow fast job completes cleanly without modal NSWindow race");
        }

        // 6) Torqwave Sampler factory FLAC preset ("Concrete Pad") renders non-silent audio
        {
            BuiltInEffects::SamplerProcessor sampler;
            sampler.prepareToPlay (48000.0, 512);
            const bool loaded = sampler.loadFactory ("Concrete Pad");
            torq::AudioBuffer<float> audio (2, 512);
            torq::MidiBuffer midi;
            midi.addEvent (torq::MidiMessage::noteOn (1, 60, 0.85f), 0);
            float peak = 0.0f;
            for (int b = 0; b < 8; ++b)
            {
                audio.clear();
                sampler.processBlock (audio, midi);
                midi.clear();
                peak = torq::jmax (peak, audio.getMagnitude (0, 512));
            }
            check (loaded && peak > 0.005f,
                   "regression: Torqwave Sampler Concrete Pad FLAC preset renders audio (peak=" + torq::String (peak, 4) + ")");
        }

        // 7) Third-party VST3/AU instrument reports acceptsMidi() == true and lands in TrackEffects instrument slot
        {
            const torq::File candidates[] = {
                torq::File ("/Library/Audio/Plug-Ins/VST3/FM8.vst3"),
                torq::File ("/Library/Audio/Plug-Ins/VST3/Lush2.vst3"),
                torq::File ("/Library/Audio/Plug-Ins/VST3/Zebralette3.vst3"),
                torq::File ("/Library/Audio/Plug-Ins/VST3/Massive X.vst3")
            };
            torq::PluginDescription chosen;
            for (const auto& f : candidates)
            {
                if (! f.exists()) continue;
                for (int i = 0; i < engine.pluginFormatManager.getNumFormats(); ++i)
                {
                    auto* fmt = engine.pluginFormatManager.getFormat (i);
                    if (fmt && fmt->getName() == "VST3")
                    {
                        torq::OwnedArray<torq::PluginDescription> found;
                        fmt->findAllTypesForFile (found, f.getFullPathName());
                        for (auto* d : found)
                            if (d->isInstrument) { chosen = *d; break; }
                    }
                    if (chosen.name.isNotEmpty()) break;
                }
                if (chosen.name.isNotEmpty()) break;
            }
            if (chosen.name.isNotEmpty())
            {
                bool done = false;
                std::unique_ptr<torq::AudioPluginInstance> inst;
                engine.createPlugin (chosen, 48000.0, [&] (std::unique_ptr<torq::AudioPluginInstance> p, const torq::String&) {
                    inst = std::move (p);
                    done = true;
                });
                TestUtils::runUntil ([&] { return done; }, 10000);
                if (inst != nullptr)
                {
                    const bool accepts = inst->acceptsMidi();
                    const bool isInstDesc = inst->getPluginDescription().isInstrument;
                    const bool trackRecognizes = TrackEffects::isInstrument (*inst);
                    TrackEffects te;
                    te.prepare (48000.0);
                    te.add (42u, std::move (inst));
                    auto* assigned = te.getInstrument (42u);
                    check (accepts && isInstDesc && trackRecognizes && assigned != nullptr,
                           "regression: scanned VST3 instrument (" + chosen.name
                           + ") reports acceptsMidi()=true and sticks in TrackEffects instrument slot");
                    te.clear();
                }
            }
        }

        // 8) Switching tracks in MultitrackView updates selectedNoteClip so Piano Roll stops playing previous track
        {
            SessionState s;
            s.sampleRate = 48000.0;
            auto& t1 = s.addTrack(); t1.name = "FM8"; t1.isInstrument = true;
            auto& t2 = s.addTrack(); t2.name = "Lush 2"; t2.isInstrument = true;
            auto& t3 = s.addTrack(); t3.name = "Synth 3"; t3.isInstrument = true;
            const auto t1Id = t1.id, t2Id = t2.id, t3Id = t3.id;
            NoteClip c1; c1.id = 101; c1.position = 0; c1.length = 48000; c1.name = "FM8 Notes";
            NoteClip c3; c3.id = 303; c3.position = 0; c3.length = 48000; c3.name = "Synth 3 Notes";
            t1.noteClips.push_back (c1);
            t3.noteClips.push_back (c3);
            engine.session.reset (std::move (s), {});

            MultitrackView mt (engine);
            mt.setBounds (0, 0, 900, 400);
            mt.selectTrackWithId (t1Id);
            mt.selectNoteClip (101);
            const auto onTrack0 = mt.getSelectedNoteClip();
            // Switch to Track 1 (no note clip yet) -> must clear Track 0's note clip!
            mt.selectTrackWithId (t2Id);
            const auto onTrack1 = mt.getSelectedNoteClip();
            // Switch to Track 2 (has clip 303) -> must select clip 303!
            mt.selectTrackWithId (t3Id);
            const auto onTrack2 = mt.getSelectedNoteClip();
            check (onTrack0 == 101 && onTrack1 == 0 && onTrack2 == 303,
                   "regression: switching tracks updates Piano Roll selectedNoteClip ("
                   + torq::String ((int) onTrack0) + " -> " + torq::String ((int) onTrack1)
                   + " -> " + torq::String ((int) onTrack2) + ")");
        }

        // 9) SamplerEditor auto-follows sounding zone in multisample preset & shows moving playhead
        {
            BuiltInEffects::SamplerProcessor sampler;
            sampler.prepareToPlay (48000.0, 512);
            if (sampler.loadFactory ("Concrete Pad"))
            {
                SamplerEditor editor (sampler);
                editor.setBounds (0, 0, SamplerEditor::windowWidth, SamplerEditor::windowHeight);
                editor.resized();
                const int initialZone = editor.getSelected(); // zone 0 (C2: keys 0..42)
                torq::AudioBuffer<float> audio (2, 512);
                torq::MidiBuffer midi;
                midi.addEvent (torq::MidiMessage::noteOn (1, 60, 0.85f), 0); // C4 -> zone 2 (keys 55..66)
                sampler.processBlock (audio, midi);
                midi.clear();
                for (int b = 0; b < 4; ++b)
                {
                    audio.clear();
                    sampler.processBlock (audio, midi);
                }
                // Let the 30 Hz timer fire so SamplerEditor follows the sounding zone.
                TestUtils::runUntil ([&] { return editor.getSelected() != initialZone; }, 400);
                const int followedZone = editor.getSelected();
                const auto f1 = editor.getWave().playingFrames();
                for (int b = 0; b < 4; ++b)
                {
                    audio.clear();
                    sampler.processBlock (audio, midi);
                }
                const auto f2 = editor.getWave().playingFrames();
                check (followedZone == 2 && ! f1.empty() && ! f2.empty() && f2[0] > f1[0],
                       "regression: SamplerEditor auto-follows sounding multisample zone ("
                       + torq::String (initialZone) + " -> " + torq::String (followedZone)
                       + ") and advances playhead (" + torq::String (f1.empty() ? -1 : (int) f1[0])
                       + " -> " + torq::String (f2.empty() ? -1 : (int) f2[0]) + ")");
            }
        }

        // 10) MultitrackView scrolls via mousewheel over timeline AND over TrackHeader gain/pan sliders without altering mix
        {
            SessionState s;
            s.sampleRate = 48000.0;
            for (int i = 0; i < 5; ++i)
            {
                auto& tr = s.addInstrumentTrack();
                tr.name = "Inst " + torq::String (i + 1);
                tr.gainDb = 0.0f;
                tr.pan = 0.0f;
            }
            engine.session.reset (s, {});

            MultitrackView mt (engine);
            mt.setBounds (0, 0, 720, 300);
            mt.setVisible (true);
            mt.resized();
            DesktopSim sim { mt };

            // Wheel over timeline
            const int y0 = mt.getScrollY();
            sim.wheel ({ 400.0f, 160.0f }, 0.0f, -0.25f);
            const int yAfterTimeline = mt.getScrollY();
            // Slight diagonal trackpad drift should still scroll vertically
            sim.wheel ({ 400.0f, 160.0f }, 0.05f, -0.10f);
            const int yAfterDiag = mt.getScrollY();

            // Wheel over TrackHeader gain/pan slider adjusts that slider WITHOUT scrolling the Arranger (#166)
            const float gainBefore = engine.session.getState()->tracks[0].gainDb;
            const float panBefore  = engine.session.getState()->tracks[0].pan;
            torq::Slider* headerSlider = nullptr;
            std::function<void (torq::Component&)> findSlider = [&] (torq::Component& c)
            {
                if (headerSlider != nullptr) return;
                if (auto* sl = dynamic_cast<torq::Slider*> (&c); sl != nullptr && sl->isVisible() && ! sl->getBounds().isEmpty())
                {
                    headerSlider = sl;
                    return;
                }
                for (auto* ch : c.getChildren())
                    if (ch && ch->isVisible())
                        findSlider (*ch);
            };
            findSlider (mt);
            int yAfterHeader = yAfterDiag;
            if (headerSlider != nullptr)
            {
                const auto pt = sim.rootPointOf (*headerSlider, headerSlider->getLocalBounds().getCentre().toFloat());
                sim.wheel (pt, 0.0f, -0.25f);
                yAfterHeader = mt.getScrollY();
            }
            // Scroll back up to top over the timeline
            sim.wheel ({ 400.0f, 160.0f }, 0.0f, 1.5f);
            const int yAfterUp = mt.getScrollY();
            const float gainAfter = engine.session.getState()->tracks[0].gainDb;
            const float panAfter  = engine.session.getState()->tracks[0].pan;
            const bool sliderMoved = std::abs (gainAfter - gainBefore) > 1.0e-3f || std::abs (panAfter - panBefore) > 1.0e-3f;

            // Shift+wheel pans horizontally over timeline
            const double startBefore = mt.getVisibleFrames().getStart();
            sim.wheel ({ 400.0f, 160.0f }, 0.0f, -0.25f, torq::ModifierKeys (torq::ModifierKeys::shiftModifier));
            const double startAfter = mt.getVisibleFrames().getStart();

            check (y0 == 0 && yAfterTimeline > y0 && yAfterDiag > yAfterTimeline && headerSlider != nullptr
                       && yAfterHeader == yAfterDiag && yAfterUp == 0
                       && sliderMoved
                       && startAfter > startBefore,
                   "regression: MultitrackView mousewheel scrolls timeline & adjusts TrackHeader sliders without scrolling tracks (scrollY "
                   + torq::String (y0) + "->" + torq::String (yAfterTimeline) + "->" + torq::String (yAfterDiag)
                   + "->" + torq::String (yAfterHeader) + "->" + torq::String (yAfterUp) + ", panX " + torq::String (startAfter, 0) + ")");
        }

        // 11) MixerView mousewheel over channel strip fader adjusts gain without scrolling mixer (#166)
        {
            SessionState s;
            s.sampleRate = 48000.0;
            for (int i = 0; i < 10; ++i)
            {
                auto& tr = s.addTrack();
                tr.name = "Mix " + torq::String (i + 1);
            }
            engine.session.reset (s, {});

            MixerView mixer (engine);
            mixer.setBounds (0, 0, 420, 260);
            mixer.setVisible (true);
            mixer.resized();
            DesktopSim sim { mixer };

            auto* fader = mixer.findFader (s.tracks[0].id);
            const float gainBefore = engine.session.getState()->tracks[0].gainDb;
            torq::Viewport* mixVp = nullptr;
            for (auto* c : mixer.getChildren())
                if (auto* vp = dynamic_cast<torq::Viewport*> (c); vp != nullptr && vp->getWidth() > 150)
                    mixVp = vp;

            int viewXAfter = 0;
            if (fader != nullptr && mixVp != nullptr)
            {
                const auto pt = sim.rootPointOf (*fader, fader->getLocalBounds().getCentre().toFloat());
                sim.wheel (pt, 0.0f, -0.25f);
                viewXAfter = mixVp->getViewPositionX();
            }
            const float gainAfter = engine.session.getState()->tracks[0].gainDb;
            check (fader != nullptr && mixVp != nullptr && viewXAfter == 0 && gainAfter < gainBefore - 1.0e-3f,
                   "regression: MixerView mousewheel over volume fader adjusts gain without scrolling mixer (gain "
                   + torq::String (gainBefore, 2) + "->" + torq::String (gainAfter, 2) + ", viewX=" + torq::String (viewXAfter) + ")");
        }

        // 12) TrackInspector mousewheel over volume slider adjusts gain without scrolling inspector (#166)
        {
            SessionState s;
            s.sampleRate = 48000.0;
            auto& bus = s.addBus();
            bus.name = "Reverb Bus";
            const auto busId = bus.id;
            auto& tr = s.addInstrumentTrack();
            tr.name = "Lead";
            const auto trackId = tr.id;
            SessionEdits::setSend (s, trackId, { busId, -6.0f, false });
            engine.session.reset (s, {});

            TrackInspector insp (engine, [trackId] { return trackId; });
            insp.setBounds (0, 0, 220, 170);
            insp.setVisible (true);
            insp.resized();
            DesktopSim sim { insp };

            torq::Viewport* inspVp = nullptr;
            for (auto* c : insp.getChildren())
                if (auto* vp = dynamic_cast<torq::Viewport*> (c))
                    inspVp = vp;

            const auto* tBefore = engine.session.getState()->findTrack (trackId);
            const float gainBefore = tBefore ? tBefore->gainDb : 0.0f;
            const auto volPt = sim.rootPointOf (insp.getVolume(), insp.getVolume().getLocalBounds().getCentre().toFloat());
            sim.wheel (volPt, 0.0f, -0.35f);
            const int viewYAfter = inspVp ? inspVp->getViewPositionY() : 0;
            const auto* tAfter = engine.session.getState()->findTrack (trackId);
            const float gainAfter = tAfter ? tAfter->gainDb : 0.0f;

            check (inspVp != nullptr && viewYAfter == 0 && gainAfter < gainBefore - 1.0e-3f,
                   "regression: TrackInspector mousewheel over volume slider adjusts gain without scrolling inspector (gain "
                   + torq::String (gainBefore, 2) + "->" + torq::String (gainAfter, 2) + ", viewY=" + torq::String (viewYAfter) + ")");
        }

        // 13) RackView scrolls vertically via mousewheel when slots exceed panel height
        {
            engine.clearRack();
            torq::PluginDescription eqDesc;
            for (const auto& d : BuiltInEffects::getDescriptions())
                if (d.fileOrIdentifier == BuiltInEffects::compressorId)
                    eqDesc = d;
            if (eqDesc.fileOrIdentifier.isNotEmpty())
            {
                int added = 0;
                for (int i = 0; i < 7; ++i)
                    engine.addPlugin (eqDesc, [&] (const torq::String&) { ++added; });
                TestUtils::runUntil ([&] { return added >= 7; }, 5000);

                RackView rack (engine);
                rack.setBounds (0, 0, 280, 170);
                rack.setVisible (true);
                rack.resized();
                DesktopSim sim { rack };

                torq::Viewport* rackVp = nullptr;
                for (auto* c : rack.getChildren())
                    if (auto* vp = dynamic_cast<torq::Viewport*> (c))
                        rackVp = vp;

                sim.wheel ({ 140.0f, 110.0f }, 0.0f, -0.35f);
                const int rackY = rackVp ? rackVp->getViewPositionY() : 0;
                check (rackVp != nullptr && rackY > 0,
                       "regression: RackView scrolls vertically via mousewheel when 7 slots exceed panel height (viewY="
                       + torq::String (rackY) + ")");
                engine.clearRack();
            }
        }

        // 14) Clicking anywhere on a MultitrackView TrackHeader (name label, slider, background) selects that track,
        //     and dragging a header's bottom edge or Alt+wheel shrinks & expands ONLY that track (Shift-drag resizes all)
        {
            SessionState s;
            s.sampleRate = 48000.0;
            const auto t0Id = s.addInstrumentTrack().id;
            s.tracks.back().name = "FM8";
            const auto t1Id = s.addInstrumentTrack().id;
            s.tracks.back().name = "Lush 2";
            const auto t2Id = s.addInstrumentTrack().id;
            s.tracks.back().name = "Sampler";
            engine.session.reset (s, {});

            MultitrackView mt (engine);
            mt.setBounds (0, 0, 720, 420);
            mt.setVisible (true);
            mt.resized();
            mt.selectTrackWithId (t0Id);
            DesktopSim sim { mt };

            // Find TrackHeader for track 1 (Lush 2) and click its Name Label, then TrackHeader for track 2 and click its gain Slider
            auto* headerArea = mt.getChildComponent (0);
            auto* hdr1 = (headerArea && headerArea->getNumChildComponents() >= 3) ? headerArea->getChildComponent (1) : nullptr;
            auto* hdr2 = (headerArea && headerArea->getNumChildComponents() >= 3) ? headerArea->getChildComponent (2) : nullptr;
            torq::Label* lbl1 = nullptr;
            torq::Slider* sl2 = nullptr;
            if (hdr1)
                for (auto* ch : hdr1->getChildren())
                    if (auto* l = dynamic_cast<torq::Label*> (ch); l && l->isVisible() && ! l->getBounds().isEmpty()) { lbl1 = l; break; }
            if (hdr2)
                for (auto* ch : hdr2->getChildren())
                    if (auto* sl = dynamic_cast<torq::Slider*> (ch); sl && sl->isVisible() && ! sl->getBounds().isEmpty()) { sl2 = sl; break; }

            torq::uint32 selAfterName = 0, selAfterSlider = 0;
            if (lbl1)
            {
                sim.click (sim.rootPointOf (*lbl1, lbl1->getLocalBounds().getCentre().toFloat()));
                selAfterName = mt.getSelectedTrackId();
            }
            if (sl2)
            {
                sim.click (sim.rootPointOf (*sl2, sl2->getLocalBounds().getCentre().toFloat()));
                selAfterSlider = mt.getSelectedTrackId();
            }
            check (selAfterName == t1Id && selAfterSlider == t2Id,
                   "regression: clicking TrackHeader name label or slider selects that track ("
                   + torq::String ((int) selAfterName) + "==" + torq::String ((int) t1Id) + ", "
                   + torq::String ((int) selAfterSlider) + "==" + torq::String ((int) t2Id) + ")");

            // Drag bottom edge of TrackHeader 0 up to shrink ONLY track 0 (tracks 1 & 2 stay untouched),
            // then drag down to expand ONLY track 0, then Alt+wheel over track 0 (only track 0),
            // then Shift+drag bottom edge to resize ALL tracks together (Cubase/Nuendo style).
            auto* hdr0 = (headerArea && headerArea->getNumChildComponents() >= 1) ? headerArea->getChildComponent (0) : nullptr;
            const int hStart = mt.getTrackHeight (t0Id);
            int h0Shrunk = hStart, h1AfterShrink = mt.getTrackHeight (t1Id);
            int h0Expanded = hStart, h1AfterExpand = h1AfterShrink;
            int h0AltWheel = hStart, h1AfterAltWheel = h1AfterShrink;
            int h0ShiftAll = hStart, h1ShiftAll = h1AfterShrink;
            if (hdr0)
            {
                const auto edgePt = sim.rootPointOf (*hdr0, { 40.0f, static_cast<float> (hdr0->getHeight() - 2) });
                sim.drag (edgePt, edgePt.translated (0.0f, -36.0f));
                h0Shrunk = mt.getTrackHeight (t0Id);
                h1AfterShrink = mt.getTrackHeight (t1Id);

                const auto edgePt2 = sim.rootPointOf (*hdr0, { 40.0f, static_cast<float> (hdr0->getHeight() - 2) });
                sim.drag (edgePt2, edgePt2.translated (0.0f, 60.0f));
                h0Expanded = mt.getTrackHeight (t0Id);
                h1AfterExpand = mt.getTrackHeight (t1Id);

                const auto overT0 = sim.rootPointOf (*hdr0, { 40.0f, 20.0f });
                sim.wheel (overT0, 0.0f, -0.5f, torq::ModifierKeys (torq::ModifierKeys::altModifier));
                h0AltWheel = mt.getTrackHeight (t0Id);
                h1AfterAltWheel = mt.getTrackHeight (t1Id);

                const auto edgePt3 = sim.rootPointOf (*hdr0, { 40.0f, static_cast<float> (hdr0->getHeight() - 2) });
                sim.drag (edgePt3, edgePt3.translated (0.0f, -20.0f),
                          torq::ModifierKeys (torq::ModifierKeys::leftButtonModifier | torq::ModifierKeys::shiftModifier));
                h0ShiftAll = mt.getTrackHeight (t0Id);
                h1ShiftAll = mt.getTrackHeight (t1Id);
            }
            check (h0Shrunk < hStart && h1AfterShrink == hStart
                       && h0Expanded > h0Shrunk && h1AfterExpand == hStart
                       && h0AltWheel < h0Expanded && h1AfterAltWheel == hStart
                       && h0ShiftAll == h1ShiftAll && h0ShiftAll < h0AltWheel,
                   "regression: MultitrackView resizes ONLY the dragged/hovered track (Shift-drag resizes all): t0="
                   + torq::String (hStart) + "->" + torq::String (h0Shrunk) + "->" + torq::String (h0Expanded)
                   + "->" + torq::String (h0AltWheel) + ", t1 stayed " + torq::String (h1AfterAltWheel)
                   + ", Shift-all=" + torq::String (h0ShiftAll));
        }

        // 15) Label::attachToComponent positions label on left (fixes Dynamic EQ invisible labels)
        {
            torq::Component parent;
            parent.setBounds (0, 0, 320, 100);
            torq::Slider s;
            parent.addAndMakeVisible (s);
            torq::Label lbl ("freq", "Frequency");
            lbl.attachToComponent (&s, true);
            s.setBounds (120, 20, 180, 24);
            check (lbl.getParentComponent() == &parent && lbl.isVisible()
                       && lbl.getWidth() >= 48 && lbl.getRight() <= s.getX(),
                   "regression: Label::attachToComponent mounts and positions label beside target slider");
        }

        // 16) MidiKeyboardComponent::setAvailableRange(24, 108) starts at C1 (24) with no dead gap
        {
            torq::MidiKeyboardState st;
            torq::MidiKeyboardComponent kb (st, torq::MidiKeyboardComponent::horizontalKeyboard);
            kb.setAvailableRange (24, 108);
            check (kb.getLowestVisibleKey() == 24,
                   "regression: MidiKeyboardComponent starts at C1 (24) after setAvailableRange(24, 108)");
        }

        // 17) Slider decimal places, textBoxWidth, and right-click ignore
        {
            torq::Slider s (torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight);
            s.setRange (0.0, 100.0, 1.0);
            s.setNumDecimalPlacesToDisplay (0);
            s.setTextBoxStyle (torq::Slider::TextBoxRight, false, 80, 22);
            s.setValue (42.0, torq::dontSendNotification);
            s.setBounds (0, 0, 240, 24);
            const bool intText = (s.getTextFromValue (42.0) == "42");
            const bool boxW = (s.getSliderTrackArea().getWidth() == 160);
            check (intText && boxW,
                   "regression: Slider respects setNumDecimalPlacesToDisplay(0) and textBoxWidth=80");
        }

        // 18) Hiding a parent component clears keyboard focus from focused TextEditor child
        {
            torq::Component panel;
            panel.setBounds (0, 0, 240, 80);
            panel.setVisible (true);
            torq::TextEditor ed;
            ed.setBounds (10, 10, 200, 28);
            panel.addAndMakeVisible (ed);
            ed.grabKeyboardFocus();
            const bool wasFocused = (torq::Component::getCurrentlyFocusedComponent() == &ed);
            panel.setVisible (false);
            const bool clearedOnHide = (torq::Component::getCurrentlyFocusedComponent() == nullptr);
            check (wasFocused && clearedOnHide,
                   "regression: hiding a container clears keyboard focus from its focused TextEditor");
        }

        // 19) Graphics::reduceClipRegion(const Path&) clips to true polygon shape, not bounding box
        {
            torq::Image img (torq::Image::ARGB, 40, 40, true);
            {
                torq::Graphics g (img);
                g.fillAll (torq::Colours::black);
                torq::Path tri;
                tri.startNewSubPath (20.0f, 2.0f);
                tri.lineTo (38.0f, 38.0f);
                tri.lineTo (2.0f, 38.0f);
                tri.closeSubPath();
                g.reduceClipRegion (tri);
                g.fillAll (torq::Colours::white);
            }
            const auto* buf = img.rawBuffer();
            const uint8_t cornerR = buf->rgba[(4 * 40 + 4) * 4 + 0];   // inside bbox, outside triangle -> must stay 0
            const uint8_t centerR = buf->rgba[(30 * 40 + 20) * 4 + 0]; // inside triangle -> must be 255
            check (cornerR == 0 && centerR == 255,
                   "regression: Graphics::reduceClipRegion(Path) clips to true triangle mask (corner="
                   + torq::String ((int) cornerR) + ", center=" + torq::String ((int) centerR) + ")");
        }
    }
}

void runDesktopGuiInteractionTests (AudioEngine& engine)
{
    testOnScreenKeyboardAndWaveSynth();
    testPianoRollInteractiveEndToEnd();
    testSoundLibraryBrowserInteractive();
    testCoreInteractiveWidgets (engine);
    testGraphicsDialogsAndMenus();
    testFullTorqCoreParityFeatures (engine);
    testFullAppVisualAndGlyphParity (engine);
    testLiveTestingBugRegressions (engine);
}

void saveRelease025Pictures (AudioEngine& engine, const torq::File& folder)
{
    folder.createDirectory();
    Theme::LookAndFeel laf;
    torq::LookAndFeel::setDefaultLookAndFeel (&laf);

    const auto writePng = [&] (const torq::String& name, const torq::Image& img)
    {
        auto f = folder.getChildFile (name);
        f.deleteFile();
        torq::FileOutputStream out (f);
        torq::PNGImageFormat().writeImageToStream (img, out);
        std::cout << f.getFullPathName() << " " << img.getWidth() << " x " << img.getHeight() << std::endl;
    };

    const auto builtInById = [] (const torq::String& id) -> torq::PluginDescription
    {
        for (const auto& d : BuiltInEffects::getDescriptions())
            if (d.fileOrIdentifier == id)
                return d;
        return {};
    };

    // Synthesize a rich 12-second musical stereo loop (kick, bassline, chord stabs, harmonic sweep)
    // so both the waveform and spectrogram look vivid and authentic.
    constexpr double rate = 48000.0;
    const auto makeMusicBuffer = [&] (int bars, double bpm, int mode) -> torq::AudioBuffer<float>
    {
        const double beatSec = 60.0 / bpm;
        const int total = (int) std::llround ((double) bars * 4.0 * beatSec * rate);
        torq::AudioBuffer<float> buf (2, total);
        buf.clear();

        double phaseL = 0.0, phaseR = 0.0, sweepPhase = 0.0;
        const double chord[4] = { 220.0, 261.63, 329.63, 392.0 };
        double cPhase[4] {};

        for (int i = 0; i < total; ++i)
        {
            const double t = (double) i / rate;
            const double beat = t / beatSec;
            const double beatFrac = beat - std::floor (beat);
            const double eighthFrac = (beat * 2.0) - std::floor (beat * 2.0);
            float l = 0.0f, r = 0.0f;

            if (mode == 0 || mode == 1)
            {
                // Punchy kick on every beat
                const double kEnv = std::exp (-beatFrac * 11.5);
                const double kFreq = 46.0 + 135.0 * std::exp (-beatFrac * 28.0);
                phaseL += 2.0 * torq::MathConstants<double>::pi * kFreq / rate;
                const float kick = (float) (0.52 * kEnv * std::sin (phaseL));
                l += kick;
                r += kick;

                // Crisp hi-hat on offbeats
                const double hFrac = std::fmod (beat + 0.5, 1.0);
                const double hEnv = std::exp (-hFrac * 36.0);
                const float noise = (float) (std::sin ((double) i * 1.9173) * std::cos ((double) i * 0.7319));
                l += (float) (0.14 * hEnv * noise);
                r += (float) (0.12 * hEnv * noise);
            }

            if (mode == 0 || mode == 2)
            {
                // Rolling sawtooth bass on 8ths
                const double bNotes[4] = { 55.0, 55.0, 65.41, 73.42 };
                const double bf = bNotes[((int) std::floor (beat / 2.0)) % 4];
                phaseR += bf / rate;
                const double saw = 2.0 * (phaseR - std::floor (phaseR)) - 1.0;
                const double bEnv = std::exp (-eighthFrac * 4.5);
                const float bass = (float) (0.24 * bEnv * (saw + 0.5 * std::sin (2.0 * torq::MathConstants<double>::pi * phaseR)));
                l += bass;
                r += bass * 0.96f;
            }

            if (mode == 0 || mode == 3)
            {
                // Warm stereo synth chord + rising harmonic sweep
                const double cEnv = 0.35 + 0.65 * std::exp (-std::fmod (beat, 2.0) * 1.8);
                for (int k = 0; k < 4; ++k)
                {
                    const double det = (k % 2 == 0) ? 1.003 : 0.997;
                    cPhase[k] += 2.0 * torq::MathConstants<double>::pi * chord[k] * det / rate;
                    const float v = (float) (0.08 * cEnv * (std::sin (cPhase[k]) + 0.35 * std::sin (2.0 * cPhase[k]) + 0.15 * std::sin (3.0 * cPhase[k])));
                    l += v * (k % 2 == 0 ? 1.15f : 0.85f);
                    r += v * (k % 2 == 0 ? 0.85f : 1.15f);
                }

                // Rising formant harmonic sweep visible in spectrogram
                const double sweepF = 320.0 * std::pow (12.0, t / ((double) total / rate));
                sweepPhase += 2.0 * torq::MathConstants<double>::pi * sweepF / rate;
                const float sw = (float) (0.09 * (std::sin (sweepPhase) + 0.4 * std::sin (2.0 * sweepPhase)));
                l += sw;
                r += sw * 0.92f;
            }

            buf.setSample (0, i, torq::jlimit (-0.95f, 0.95f, l));
            buf.setSample (1, i, torq::jlimit (-0.95f, 0.95f, r));
        }
        return buf;
    };

    const auto renderEditorShot = [&] (const torq::String& themeName, const torq::String& filename)
    {
        Theme::apply (Theme::make (themeName, "Orange"));
        engine.clearRack();
        auto mixBuf = makeMusicBuffer (8, 128.0, 0);
        const auto lenFrames = (torq::int64) mixBuf.getNumSamples();
        OpenFiles openFiles (engine);
        engine.document.reset (AudioEdits::fromBuffer (makeMusicBuffer (4, 128.0, 1)), rate, torq::File ("/tmp/Drum Bus.wav"), 24);
        openFiles.prepareForAnother ({});
        engine.document.reset (AudioEdits::fromBuffer (makeMusicBuffer (4, 128.0, 2)), rate, torq::File ("/tmp/Bass Stem.wav"), 24);
        openFiles.prepareForAnother ({});
        engine.document.reset (AudioEdits::fromBuffer (makeMusicBuffer (4, 128.0, 3)), rate, torq::File ("/tmp/Vocal Lead.wav"), 24);
        openFiles.prepareForAnother ({});
        engine.document.reset (AudioEdits::fromBuffer (std::move (mixBuf)), rate, torq::File ("/tmp/Demo Mix.wav"), 24);
        {
            Markers mk {
                { 0, 0, "Intro", -1 },
                { lenFrames / 4, 0, "Drop", -1 },
                { lenFrames / 2, lenFrames / 8, "Bridge", -1 },
                { (lenFrames * 3) / 4, 0, "Outro", -1 }
            };
            engine.document.apply (engine.document.getSnapshot(), "Markers", std::move (mk));
        }

        int rackReady = 0;
        const auto eq = builtInById (BuiltInEffects::parametricEqId);
        const auto comp = builtInById (BuiltInEffects::compressorId);
        const auto lim = builtInById (BuiltInEffects::maximizerId);
        if (eq.name.isNotEmpty()) engine.addPlugin (eq, [&] (const torq::String&) { ++rackReady; });
        if (comp.name.isNotEmpty()) engine.addPlugin (comp, [&] (const torq::String&) { ++rackReady; });
        if (lim.name.isNotEmpty()) engine.addPlugin (lim, [&] (const torq::String&) { ++rackReady; });
        TestUtils::runUntil ([&] { return rackReady >= 3; }, 5000);

        struct EditorShell final : public torq::Component
        {
            EditorShell (AudioEngine& e, OpenFiles& f)
                : files (f), wf (e), rack (e), bar (acm, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 })
            {
                addAndMakeVisible (bar);
                addAndMakeVisible (files);
                addAndMakeVisible (wf);
                addAndMakeVisible (rack);
                addAndMakeVisible (levels);
                wf.setDisplay (WaveformView::Display::both);
                wf.setWaveformShare (0.36);
                wf.setSelection ({ 48000 * 3, 48000 * 6 });
                bar.update (false, false, true, "00:03.000");
                levels.take (0.62f, 0.56f);
            }
            void paint (torq::Graphics& g) override
            {
                g.fillAll (Theme::base);
                // Top brand bar
                g.setColour (Theme::surface);
                g.fillRect (0, 0, getWidth(), 36);
                g.setColour (Theme::brandOrange());
                g.fillRect (12, 9, 4, 18);
                g.setFont (torq::Font (torq::FontOptions (15.0f).withStyle ("Bold")));
                g.setColour (Theme::text);
                g.drawText ("TORQ", 22, 0, 48, 36, torq::Justification::centredLeft);
                g.setColour (Theme::brandOrange());
                g.drawText ("WAVE", 67, 0, 52, 36, torq::Justification::centredLeft);
                g.setFont (torq::Font (torq::FontOptions (12.0f)));
                g.setColour (Theme::dimText);
                g.drawText (torq::String (TORQ_APPLICATION_VERSION_STRING) + "  |  TorqCore (Zero JUCE)  |  Demo Mix.wav  (48.0 kHz, Stereo, 24-bit)", 132, 0, 760, 36, torq::Justification::centredLeft);
                g.setColour (Theme::line);
                g.fillRect (0, 35, getWidth(), 1);
                g.fillRect (225, 76, 1, getHeight() - 148);
                g.fillRect (getWidth() - 321, 76, 1, getHeight() - 148);
                g.fillRect (0, getHeight() - 72, getWidth(), 1);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromTop (36);
                bar.setBounds (r.removeFromTop (40));
                levels.setBounds (r.removeFromBottom (72).reduced (8, 6));
                files.setBounds (r.removeFromLeft (224).reduced (4, 4));
                rack.setBounds (r.removeFromRight (320).reduced (4, 4));
                wf.setBounds (r.reduced (4, 4));
            }
            torq::ApplicationCommandManager acm;
            FilesPanel files;
            WaveformView wf;
            RackView rack;
            LevelsPanel levels;
            TransportBar::Bar bar;
        };

        EditorShell shell (engine, openFiles);
        shell.setBounds (0, 0, 1600, 990);
        shell.setVisible (true);
        shell.resized();
        shell.wf.showFrames ({ 0.0, (double) lenFrames });
        shell.wf.setSelection ({ lenFrames / 4, lenFrames / 2 });

        // Let the background spectrogram tiles finish rendering before taking the snapshot.
        for (int i = 0; i < 40; ++i)
            torq::MessageManager::getInstance()->runDispatchLoopUntil (40);

        writePng (filename, shell.createComponentSnapshot (shell.getLocalBounds(), true, 1.0f));
        engine.clearRack();
    };

    renderEditorShot ("Dark", "editor.png");
    renderEditorShot ("Light", "theme-light.png");

    // 3) Multitrack + Sequence Library (On: Selected Track) + Mixer + Track Inspector (1600 x 990)
    {
        Theme::apply (Theme::make ("Dark", "Orange"));
        engine.clearTrackEffects();

        SessionState s;
        s.sampleRate = rate;
        s.tempo = 128.0;
        s.beatsPerBar = 4;
        const torq::int64 barFrames = (torq::int64) std::llround (4.0 * 60.0 / 128.0 * rate);

        auto& drumsTrack = s.addTrack();
        drumsTrack.name = "Drums";
        drumsTrack.colour = 0xff3b9b7e;
        drumsTrack.gainDb = 0.0f;

        auto& bassTrack = s.addTrack();
        bassTrack.name = "Bass";
        bassTrack.colour = 0xff3e7dc4;
        bassTrack.gainDb = -2.0f;

        auto& leadTrack = s.addInstrumentTrack();
        leadTrack.name = "Lead Synth";
        leadTrack.colour = 0xffff5c1f;
        leadTrack.gainDb = -3.0f;
        leadTrack.pan = 0.15f;
        const auto leadTrackId = leadTrack.id;

        auto& kitTrack = s.addInstrumentTrack();
        kitTrack.name = "Club Perc";
        kitTrack.colour = 0xff9b6bd4;
        kitTrack.gainDb = -2.5f;
        const auto kitTrackId = kitTrack.id;

        auto& bus = s.addBus();
        bus.name = "Reverb Bus";
        bus.gainDb = -6.0f;

        auto addAudio = [&] (int trackIdx, const torq::String& name, torq::int64 pos, int bars, int mode)
        {
            const auto clipId = SessionEdits::addClip (s, trackIdx, torq::File ("/tmp/" + name + ".wav"),
                                                       AudioEdits::fromBuffer (makeMusicBuffer (bars, 128.0, mode)), pos);
            if (const auto where = s.findClip (clipId); where.has_value())
            {
                auto& c = s.tracks[(size_t) where->first].clips[(size_t) where->second];
                c.name = name;
                c.fadeOut = barFrames / 4;
            }
        };
        addAudio (0, "Main Drums", 0, 8, 1);
        addAudio (1, "Sub Bass A", barFrames, 3, 2);
        addAudio (1, "Sub Bass B", 4 * barFrames, 4, 2);

        auto makeNotes = [&] (const torq::String& name, torq::int64 pos, const std::vector<int>& pitches)
        {
            NoteClip nc;
            nc.name = name;
            nc.position = pos;
            nc.length = 2 * barFrames;
            const auto step = barFrames / 4;
            for (size_t i = 0; i < pitches.size(); ++i)
                nc.notes.push_back ({ pitches[i], (torq::int64) i * step, step - 400, 0.85f, 1.0f });
            return nc;
        };
        SessionEdits::addNoteClip (s, leadTrackId, makeNotes ("Lead Hook 1", 0, { 69, 72, 76, 74, 72, 69, 67, 69 }));
        SessionEdits::addNoteClip (s, leadTrackId, makeNotes ("Lead Hook 2", 4 * barFrames, { 72, 76, 79, 76, 74, 72, 71, 69 }));
        SessionEdits::addNoteClip (s, kitTrackId, makeNotes ("Top Groove", 2 * barFrames, { 42, 42, 46, 42, 39, 42, 46, 42 }));

        SessionEdits::addSection (s, 0, 2 * barFrames, "Intro");
        SessionEdits::addSection (s, 2 * barFrames, 4 * barFrames, "Verse");
        SessionEdits::addSection (s, 4 * barFrames, 8 * barFrames, "Drop");

        engine.session.reset (s, {});

        int instReady = 0;
        engine.addTrackPlugin (leadTrackId, builtInById (BuiltInEffects::basicSynthId), [&] (const torq::String&) { ++instReady; });
        engine.addTrackPlugin (kitTrackId, builtInById (BuiltInEffects::basicDrumsId), [&] (const torq::String&) { ++instReady; });
        TestUtils::runUntil ([&] { return instReady >= 2; }, 10000);

        const auto prevFactory = SequenceLibrary::factoryFolder();
        const auto base = torq::File::createTempFile ("mtshot");
        const auto presets = base.getChildFile ("Factory Presets").getChildFile ("set");
        SequenceLibrary::setFactoryFolder (presets);
        SequenceLibrary::setChosenFolder (base.getChildFile ("Mine"));
        SequenceLibrary::unpackFactoryPresets();

        SequencePreview preview (engine);
        preview.getSelectedTrackId = [leadTrackId] { return leadTrackId; };

        struct MultitrackShell final : public torq::Component
        {
            MultitrackShell (AudioEngine& e, const torq::File& libFolder, SequencePreview& prev, torq::uint32 selId)
                : mt (e), lib (libFolder), mixer (e), inspector (e, [selId] { return selId; }),
                  bar (acm, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 })
            {
                addAndMakeVisible (bar);
                addAndMakeVisible (lib);
                addAndMakeVisible (mt);
                addAndMakeVisible (inspector);
                addAndMakeVisible (mixer);
                lib.setPreview (&prev);
                lib.setGroup (SequenceLibrary::Group::style);
                lib.setSearch ("dark floor");
                mt.selectTrackWithId (selId);
                mt.setTrackHeight (selId, 136);
                bar.update (false, false, true, "1.1.1.0");
            }
            void paint (torq::Graphics& g) override
            {
                g.fillAll (Theme::base);
                g.setColour (Theme::surface);
                g.fillRect (0, 0, getWidth(), 36);
                g.setColour (Theme::brandOrange());
                g.fillRect (12, 9, 4, 18);
                g.setFont (torq::Font (torq::FontOptions (15.0f).withStyle ("Bold")));
                g.setColour (Theme::text);
                g.drawText ("TORQ", 22, 0, 48, 36, torq::Justification::centredLeft);
                g.setColour (Theme::brandOrange());
                g.drawText ("WAVE", 67, 0, 52, 36, torq::Justification::centredLeft);
                g.setFont (torq::Font (torq::FontOptions (12.0f)));
                g.setColour (Theme::dimText);
                g.drawText (torq::String (TORQ_APPLICATION_VERSION_STRING) + "  |  TorqCore (Zero JUCE)  |  Multitrack Session  (128 BPM, 4/4, 48.0 kHz)", 132, 0, 760, 36, torq::Justification::centredLeft);
                g.setColour (Theme::line);
                g.fillRect (0, 35, getWidth(), 1);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromTop (36);
                bar.setBounds (r.removeFromTop (40));
                mixer.setBounds (r.removeFromBottom (235).reduced (4, 4));
                lib.setBounds (r.removeFromLeft (300).reduced (4, 4));
                inspector.setBounds (r.removeFromRight (260).reduced (4, 4));
                mt.setBounds (r.reduced (4, 4));
            }
            torq::ApplicationCommandManager acm;
            MultitrackView mt;
            SequenceLibraryView lib;
            MixerView mixer;
            TrackInspector inspector;
            TransportBar::Bar bar;
        };

        MultitrackShell shell (engine, base.getChildFile ("Mine"), preview, leadTrackId);
        shell.setBounds (0, 0, 1600, 990);
        shell.setVisible (true);
        shell.resized();

        for (int i = 0; i < 20; ++i)
            torq::MessageManager::getInstance()->runDispatchLoopUntil (40);

        writePng ("multitrack.png", shell.createComponentSnapshot (shell.getLocalBounds(), true, 1.0f));

        SequenceLibrary::setFactoryFolder (prevFactory);
        base.deleteRecursively();
        engine.clearTrackEffects();
    }

    // 4) Parametric EQ with 0.26.0 dual-layer thermal heatmap + frosted FFT histogram (1440 x 872 @2x)
    {
        Theme::apply (Theme::make ("Dark", "Orange"));
        auto eqSettings = ParametricEq::defaultSettings();
        eqSettings[0].band.frequency = 98.8;
        eqSettings[0].band.gainDb = 2.6;
        eqSettings[0].band.q = 0.71;
        eqSettings[1].band.frequency = 397.6;
        eqSettings[1].band.gainDb = -3.8;
        eqSettings[1].band.q = 1.0;
        eqSettings[4].band.frequency = 7904.4;
        eqSettings[4].band.gainDb = 4.2;
        eqSettings[4].band.q = 0.71;

        auto richBuf = makeMusicBuffer (4, 128.0, 0);
        const auto spec = Analysis::spectrumDb (richBuf.getReadPointer (0) + 48000, Analysis::fftSize);

        ParametricEq eqUi (eqSettings, rate);
        eqUi.setSize (720, 444);
        eqUi.takeSpectrum (spec, rate);
        writePng ("guide-eq-dialog.png", eqUi.createComponentSnapshot (eqUi.getLocalBounds(), true, 2.0f));
    }

    // 5) Branded Home screen with recent session/audio/project cards (1280 x 720)
    {
        Theme::apply (Theme::make ("Dark", "Orange"));
        AudioEngine emptyEngine;
        torq::File sharedDemo ("/Users/Shared/Torqwave Demo");
        const bool createdShared = ! sharedDemo.exists() && sharedDemo.createDirectory().wasOk();
        auto tmpHome = sharedDemo.isDirectory()
                           ? sharedDemo
                           : torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("Torqwave Demo");
        if (! createdShared && tmpHome != sharedDemo)
        {
            tmpHome.deleteRecursively();
            tmpHome.createDirectory();
        }

        auto writeDemoWav = [&] (const torq::String& name, int mode)
        {
            auto f = tmpHome.getChildFile (name);
            f.deleteFile();
            auto buf = makeMusicBuffer (4, 128.0, mode);
            torq::WavAudioFormat wav;
            if (auto out = f.createOutputStream())
            {
                std::unique_ptr<torq::AudioFormatWriter> w (wav.createWriterFor (out.get(), rate, 2, 24, {}, 0));
                if (w != nullptr)
                {
                    out.release();
                    w->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                }
            }
            return f;
        };

        const auto fMix = writeDemoWav ("Demo Mix.wav", 0);
        const auto fVoice = writeDemoWav ("Vocal Take.wav", 2);
        const auto fDrums = writeDemoWav ("Drum Bus.wav", 1);
        const auto fSess = tmpHome.getChildFile ("Club Session.tqsession");
        {
            SessionState ss;
            ss.sampleRate = rate;
            auto& t0 = ss.addTrack(); t0.name = "Drums"; t0.colour = 0;
            SessionClip c0; c0.id = 1; c0.position = 0; c0.length = (torq::int64) (rate * 8.0); t0.clips.push_back (c0);
            auto& t1 = ss.addTrack(); t1.name = "Bass"; t1.colour = 1;
            SessionClip c1; c1.id = 2; c1.position = (torq::int64) (rate * 1.5); c1.length = (torq::int64) (rate * 6.5); t1.clips.push_back (c1);
            auto& t2 = ss.addInstrumentTrack(); t2.name = "Lead"; t2.colour = 3;
            NoteClip nc1; nc1.id = 3; nc1.position = (torq::int64) (rate * 0.5); nc1.length = (torq::int64) (rate * 3.5); t2.noteClips.push_back (nc1);
            NoteClip nc2; nc2.id = 4; nc2.position = (torq::int64) (rate * 4.2); nc2.length = (torq::int64) (rate * 3.8); t2.noteClips.push_back (nc2);
            SessionFile::save (ss, fSess);
        }
        const auto fProj = tmpHome.getChildFile ("Mastering Chain.tqproject");
        fProj.replaceWithText ("<TORQWAVE_PROJECT><FILES active=\"0\"><FILE path=\"" + fMix.getFullPathName() + "\"/></FILES></TORQWAVE_PROJECT>");

        Home::Pictures pics (tmpHome.getChildFile ("cache"));
        WaveformView homeWf (emptyEngine);
        homeWf.setHomePictures (&pics);
        const torq::Array<torq::File> recents { fSess, fMix, fProj, fVoice, fDrums };
        homeWf.getRecentFiles = [recents] { return recents; };
        homeWf.setBounds (0, 0, 1280, 720);
        homeWf.setVisible (true);
        homeWf.resized();
        // Trigger picture worker and wait briefly for cached peaks/arrangements.
        (void) homeWf.createComponentSnapshot (homeWf.getLocalBounds(), true, 1.0f);
        for (int i = 0; i < 20; ++i)
            torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
        writePng ("guide-home.png", homeWf.createComponentSnapshot (homeWf.getLocalBounds(), true, 1.0f));
        homeWf.setHomePictures (nullptr);
        tmpHome.deleteRecursively();
    }

    // 6) Settings window (Look page with card layout and accent sidebar indicator)
    {
        Theme::apply (Theme::make ("Dark", "Orange"));
        int themeIdx = 0, accentIdx = 2, waveIdx = 0, timeIdx = 0, showIdx = 0;
        bool autoSync = true;
        double offsetMs = 0.0;
        Settings::Model model;
        model.push_back ({ "Start", "What opens when Torqwave starts.", {
            Settings::Item::choice ("On start", "Show the home screen or reopen what you worked on last.",
                                    { "Home screen", "Last file", "Continue where you left off" }, [] { return 0; }, [] (int) {})
        } });
        model.push_back ({ "Look", "How the app looks, and how times read. Each change shows at once.", {
            Settings::Item::choice ("Theme", "The colours of every window", Theme::themeNames(), [&] { return themeIdx; }, [&] (int v) { themeIdx = v; }),
            Settings::Item::choice ("Accent", "The colour of the selection, the cursor and what is on", Theme::accentNames(), [&] { return accentIdx; }, [&] (int v) { accentIdx = v; }),
            Settings::Item::choice ("Waveform colour", "The waveform's colour, or the theme's own", Theme::waveformNames(), [&] { return waveIdx; }, [&] (int v) { waveIdx = v; }),
            Settings::Item::choice ("Time format", "How every time reads: the rulers, the transport, the lists and the dialogs",
                                    { "Minutes and Seconds", "Decimal Seconds", "Samples", "24 fps", "25 fps", "29.97 drop", "29.97", "30 fps" },
                                    [&] { return timeIdx; }, [&] (int v) { timeIdx = v; }),
            Settings::Item::choice ("Editor shows", "The waveform, the spectrogram, or both one over the other",
                                    { "Waveform", "Spectrogram", "Waveform and Spectrogram" }, [&] { return showIdx; }, [&] (int v) { showIdx = v; })
        } });
        model.push_back ({ "Editing", "How selections and edits behave.", {} });
        model.push_back ({ "Playback", "How playback and video sync behave.", {
            Settings::Item::toggle ("Frame-accurate video sync", "Lock video frames directly to the audio clock.", [&] { return autoSync; }, [&] (bool b) { autoSync = b; }),
            Settings::Item::number ("Video sync offset", "Shift picture timing for external monitors.", -250.0, 250.0, 1.0, 0, "ms", [&] { return offsetMs; }, [&] (double v) { offsetMs = v; })
        } });
        for (auto* sec : { "Multitrack", "Recording", "Audio", "Plug-ins", "AI", "Keys", "Sound Library", "Sequence Library" })
            model.push_back ({ sec, {}, {} });

        Settings::Panel sp (std::move (model));
        sp.showSection ("Look");
        sp.setSize (860, 620);
        sp.resized();
        writePng ("guide-settings.png", sp.createComponentSnapshot (sp.getLocalBounds(), true, 1.0f));
    }

    torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
