#include <torq/TorqHeader.h>
#include "../Source/EditorBar.h"
#include "../Source/CopyLine.h"
#include "../Source/AudioEdits.h"
#include "../Source/Theme.h"
#include "TestUtils.h"
#include "EditorBarTests.h"

namespace
{
    using TestUtils::check;

    /** A mono file holding a sine at a level, 0.1 s at 48 kHz. */
    void loadSine (AudioEngine& engine, float level)
    {
        torq::AudioBuffer<float> b (1, 4800);

        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, level * std::sin ((float) i * 0.05f));

        engine.document.reset (AudioEdits::fromBuffer (std::move (b)), 48000.0, {}, 24);
    }

    /** How far above the wave area's middle the waveform's colour reaches, at most, over 60
        columns from x (more than a cycle of the sine). */
    int reach (WaveformView& view, int x)
    {
        const auto image = view.createComponentSnapshot (view.getLocalBounds());
        const auto area = view.getWaveArea();
        const auto mid = area.getCentreY();
        int most = 0;

        for (int column = x; column < x + 60; ++column)
            for (int y = area.getY(); y < mid; ++y)
                if (image.getPixelAt (column, y) == Theme::waveform)
                {
                    most = torq::jmax (most, mid - y);
                    break;
                }

        return most;
    }

    void testVerticalZoom()
    {
        check (std::abs (WaveformView::edgeLevelDb (1.0)) < 1.0e-9 && std::abs (WaveformView::edgeLevelDb (2.0) + 6.0206) < 1.0e-3
                   && std::abs (WaveformView::edgeLevelDb (64.0) + 36.1236) < 1.0e-3,
               "vertical zoom: a lane's edges stand for 0 dB at 1x, -6.02 dB at 2x and -36.12 dB at 64x");

        AudioEngine engine;
        loadSine (engine, 0.25f);   // -12 dB
        WaveformView view (engine);
        view.setDisplay (WaveformView::Display::waveform);
        view.setBounds (0, 0, 800, 400);
        view.zoomToFit();

        const auto x = view.getWaveArea().getCentreX();
        const auto at1 = reach (view, x);
        view.zoomInVertically();
        const auto at2 = reach (view, x);
        view.zoomInVertically();
        const auto at4 = reach (view, x);
        view.setVerticalZoom (8.0);
        const auto at8 = reach (view, x);
        view.setVerticalZoom (16.0);
        const auto at16 = reach (view, x);

        check (at1 > 10 && std::abs (at2 - 2 * at1) <= 2 && std::abs (at4 - 4 * at1) <= 4 && at8 == at16 && at8 >= at4,
               "vertical zoom: a -12 dB sine reaches 2 and 4 times as far from the middle at 2x and 4x (" + torq::String (at1) + ", "
                   + torq::String (at2) + ", " + torq::String (at4) + " pixels), where it fills the lane, and beyond that stops at the lane's edge ("
                   + torq::String (at8) + " at 8x and 16x)");

        view.setVerticalZoom (500.0);
        const auto high = view.getVerticalZoom();
        view.setVerticalZoom (0.1);
        check (torq::exactlyEqual (high, WaveformView::maxVerticalZoom) && torq::exactlyEqual (view.getVerticalZoom(), 1.0),
               "vertical zoom: kept from 1x to 64x");

        const auto now = torq::Time::getCurrentTime();
        const auto at = view.getWaveArea().getCentre().toFloat();
        const torq::MouseEvent plain (torq::Desktop::getInstance().getMainMouseSource(), at, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &view, &view, now, at, now, 1, false);
        torq::MouseWheelDetails up {};
        up.deltaY = 0.5f;
        const auto framesBefore = view.getVisibleFrames().getLength();
        view.mouseWheelMove (plain, up);
        const auto plainZoom = view.getVerticalZoom();
        const auto framesAfter = view.getVisibleFrames().getLength();
        const torq::MouseEvent withOption (torq::Desktop::getInstance().getMainMouseSource(), at, torq::ModifierKeys::altModifier, 1.0f, 0.0f, 0.0f,
                                     0.0f, 0.0f, &view, &view, now, at, now, 1, false);
        view.mouseWheelMove (withOption, up);
        check (torq::exactlyEqual (plainZoom, 1.0) && framesAfter < framesBefore && std::abs (view.getVerticalZoom() - 2.0) < 1.0e-9,
               "vertical zoom: Option-scrolling zooms vertically (here to 2x), plain scrolling zooms in time only");
    }

    void testBar()
    {
        AudioEngine engine;
        loadSine (engine, 0.5f);
        WaveformView view (engine);
        view.setBounds (0, 0, 800, 300);
        torq::ApplicationCommandManager commands;
        EditorBar bar (commands, view, engine.document, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 });
        torq::Array<int> ran;
        bar.run = [&] (int id) { ran.add (id); };
        bar.setBounds (0, 0, 800, EditorBar::height);
        view.setVerticalZoom (2.0);   // so that every button is on
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);

        for (int id = 1; id <= 6; ++id)
            bar.getButton (id).triggerClick();

        torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
        bool leftToRight = true;

        for (int id = 1; id < 6; ++id)
            leftToRight = leftToRight && bar.getButton (id).getRight() <= bar.getButton (id + 1).getX();

        check (ran == torq::Array<int> { 1, 2, 3, 4, 5, 6 } && leftToRight && bar.getButton (6).getRight() <= bar.getWidth(),
               "editor bar: zoom out, in and fit, then vertical out, in and full scale, left to right, each running its command");

        view.setVerticalZoom (1.0);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto atOne = bar.getShownVertical() == "1x" && ! bar.getButton (4).isEnabled() && ! bar.getButton (6).isEnabled() && bar.getButton (5).isEnabled();
        view.setVerticalZoom (8.0);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto atEight = bar.getShownVertical() == "8x" && bar.getButton (4).isEnabled() && bar.getButton (6).isEnabled();
        view.setVerticalZoom (64.0);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        check (atOne && atEight && bar.getShownVertical() == "64x" && ! bar.getButton (5).isEnabled(),
               "editor bar: shows the vertical zoom as it changes (1x, 8x, 64x), with out and full scale off at 1x and in off at 64x");

        // The tools: left of the times, the one in hand lit; each runs its command; Heal is off
        // until there is a drawing or a box of frequencies.
        using Tool = EditorBar::Tool;
        ran.clear();
        const auto lit = [&] { torq::String s; for (auto t : { Tool::time, Tool::box, Tool::lasso, Tool::brush, Tool::heal }) s << (bar.getToolButton (t).getToggleState() ? "1" : "0"); return s; };
        const auto timeLit = lit();
        view.setSpectralTool (WaveformView::SpectralTool::lasso);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        const auto lassoLit = lit();
        const auto healOff = ! bar.getToolButton (Tool::heal).isEnabled();

        for (auto t : { Tool::time, Tool::box, Tool::lasso, Tool::brush, Tool::heal })
            bar.getToolButton (t).triggerClick();   // Heal is off, so it does nothing

        torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
        auto place = view.getPlace();
        SpectralEdit::Stroke stroke;
        stroke.lasso = { { 1000.0, 9.0 }, { 5000.0, 9.0 }, { 5000.0, 11.0 }, { 1000.0, 11.0 } };
        place.shape.strokes.push_back (stroke);
        place.selection = { 1000, 5000 };
        view.setPlace (place);
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
        bar.getToolButton (Tool::heal).triggerClick();
        torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
        const auto fields = bar.getFields();
        const auto toolsFirst = bar.getToolButton (Tool::heal).getRight() < (fields.empty() || fields[0].bounds.isEmpty() ? bar.getWidth() : fields[0].bounds.getX())
                                && bar.getToolButton (Tool::time).getX() < bar.getToolButton (Tool::box).getX()
                                && bar.getToolButton (Tool::box).getX() < bar.getToolButton (Tool::lasso).getX()
                                && bar.getToolButton (Tool::lasso).getX() < bar.getToolButton (Tool::brush).getX()
                                && bar.getToolButton (Tool::brush).getRight() < bar.getToolButton (Tool::heal).getX();
        check (timeLit == "10000" && lassoLit == "00100" && healOff && ran == torq::Array<int> { 9, 10, 11, 12, 13 } && toolsFirst
                   && bar.getToolButton (Tool::heal).isEnabled() && ! bar.getToolButton (Tool::heal).getToggleState(),
               "editor bar: the tool buttons sit left of the times in order (Time, Box, Lasso, Brush, then Heal), the tool in hand is lit (" + timeLit + " then "
                   + lassoLit + "), each runs its command, and Heal does nothing until there is a drawing");
        // The hand: its button after Heal, lit when in hand; a drag moves the view along and selects nothing.
        {
            ran.clear();
            bar.getToolButton (Tool::hand).triggerClick();
            torq::MessageManager::getInstance()->runDispatchLoopUntil (30);
            const auto runs = ran == torq::Array<int> { 14 } && bar.getToolButton (Tool::heal).getRight() < bar.getToolButton (Tool::hand).getX();
            view.setSpectralTool (WaveformView::SpectralTool::hand);
            torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
            const auto handLit = bar.getToolButton (Tool::hand).getToggleState() && lit() == "00000";
            auto zoomed = view.getPlace();
            zoomed.selection = {};
            zoomed.shape = {};
            view.setPlace (zoomed);
            view.zoomToFit();
            view.zoomIn();
            view.zoomIn();
            const auto mouse = [&view] (float x, float downX)
            {
                return torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), { x, 150.0f }, torq::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         &view, &view, torq::Time::getCurrentTime(), { downX, 150.0f }, torq::Time::getCurrentTime(), 1, std::abs (x - downX) > 0.5f);
            };
            const auto before = view.getVisibleFrames();
            view.mouseDown (mouse (400.0f, 400.0f));
            view.mouseDrag (mouse (300.0f, 400.0f));
            view.mouseUp (mouse (300.0f, 400.0f));
            const auto after = view.getVisibleFrames();
            const auto moved = std::abs ((after.getStart() - before.getStart()) - 100.0 * before.getLength() / 800.0) < 1.0 && view.getSelection().isEmpty();
            view.setSpectralTool (WaveformView::SpectralTool::time);
            check (runs && handLit && moved,
                   "editor bar: the Hand button sits after Heal and runs its command; with the hand, a drag 100 pixels left moves the view 100 pixels along and selects nothing");
        }

        check (EditorBar::verticalText (1.5) == "1.5x" && EditorBar::verticalText (2.0) == "2x" && EditorBar::verticalText (12.0) == "12x",
               "editor bar: zooms read 1.5x, 2x, 12x");
    }
}

namespace
{
    void testTimes()
    {
        AudioEngine engine;
        loadSine (engine, 0.5f);   // 4,800 frames at 48 kHz: 0.1 s
        WaveformView view (engine);
        view.setBounds (0, 0, 800, 300);
        view.zoomToFit();
        torq::ApplicationCommandManager commands;
        EditorBar bar (commands, view, engine.document, { 1, 2, 3, 4, 5, 6, 7, 8 });
        torq::Array<int> ran;
        bar.run = [&] (int id) { ran.add (id); };
        bar.setBounds (0, 0, 1100, EditorBar::height);   // room for all three: Windows' monospaced font (Courier New) is wider than the Mac's

        const auto& f = bar.getFields();
        const auto settle = [] (std::function<bool()> done)
        {
            for (int i = 0; i < 50 && ! done(); ++i)
                torq::MessageManager::getInstance()->runDispatchLoopUntil (20);
        };

        torq::MessageManager::getInstance()->runDispatchLoopUntil (100);   // the file's arrival, which puts the cursor at the start
        view.setCursor (1200);
        settle ([&] { return f[0].text == "0:00.025"; });
        const auto dash = torq::String::fromUTF8 ("\xe2\x80\x93");
        const auto before = f[0].text + " | " + f[1].text + " | " + f[2].text;

        view.setSelection ({ 960, 2400 });
        settle ([&] { return f[1].text != "none"; });
        check (f.size() == 3 && f[0].name == "Cursor" && before == "0:00.025 | none | 0:00.000 " + dash + " 0:00.100"
                   && f[1].text == "0:00.020 " + dash + " 0:00.050  (0:00.030)" && f[0].text == "0:00.020",
               "editor bar: shows the cursor, the selection and the view (0:00.025, none, the whole 0.1 s; then with a selection 0:00.020 to 0:00.050, "
               "0:00.030 long, and the cursor at its start): " + before + " / " + f[0].text + " | " + f[1].text);

        bool ordered = true;

        for (size_t i = 0; i < f.size(); ++i)
            ordered = ordered && ! f[i].bounds.isEmpty() && (i == 0 || f[i - 1].bounds.getRight() < f[i].bounds.getX())
                      && f[i].bounds.getRight() < bar.getButton (1).getX();

        const auto now = torq::Time::getCurrentTime();
        const auto clickAt = [&] (torq::Point<int> p)
        {
            bar.mouseUp (torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), p.toFloat(), {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                           &bar, &bar, now, p.toFloat(), now, 1, false));
        };

        clickAt (f[0].bounds.getCentre());
        clickAt (f[1].bounds.getCentre());
        clickAt (f[2].bounds.getCentre());
        torq::String placed;

        for (const auto& field : f)
            placed << field.bounds.getX() << "+" << field.bounds.getWidth() << " ";

        check (ordered && ran == torq::Array<int> { 7, 8 },
               "editor bar: the fields sit left to right before the zoom controls; a click on the cursor runs Go to Time, on the selection Set Selection, and on the view nothing"
               " (fields at " + placed + "before " + torq::String (bar.getButton (1).getX()) + ")");

        // Narrowing it a pixel at a time: the fields go from the right, and those left stay clear of the zoom controls.
        int viewGone = 0, selectionGone = 0, cursorGone = 0;
        bool clear = true;

        for (int w = 1000; w > 200; --w)
        {
            bar.setSize (w, EditorBar::height);

            for (auto& field : f)
                clear = clear && (field.bounds.isEmpty() || field.bounds.getRight() < bar.getButton (1).getX());

            if (viewGone == 0 && f[2].bounds.isEmpty())      viewGone = w;
            if (selectionGone == 0 && f[1].bounds.isEmpty()) selectionGone = w;
            if (cursorGone == 0 && f[0].bounds.isEmpty())    cursorGone = w;
        }

        check (clear && viewGone > selectionGone && selectionGone > cursorGone && cursorGone > 0,
               "editor bar: narrowed, the view's field goes first (at " + torq::String (viewGone) + " pixels), then the selection's ("
                   + torq::String (selectionGone) + "), then the cursor's (" + torq::String (cursorGone) + "), and none overlaps the zoom controls");

        view.setVerticalZoom (1.0);
    }
}

namespace
{
    /** A block of text whose last line copies its value when clicked, with either button, and
        reads "Copied" for a moment; a drag, or a click on the text above, copies nothing. */
    void testCopyLine()
    {
        CopyLine line ("Some words above the value, enough of them to wrap onto a second line at this width.", "value-1", 300);
        const auto wasShown = line.getShownText();
        const auto tall = line.getHeight() > 40 && line.getValueArea().getY() > 30 && line.getValueArea().getHeight() > 10;
        const auto on = line.getValueArea().getCentre().toFloat();
        torq::SystemClipboard::copyTextToClipboard ("before");
        const auto event = [&line] (torq::Point<float> at, torq::Point<float> down, torq::ModifierKeys mods, bool dragged)
        {
            return torq::MouseEvent (torq::Desktop::getInstance().getMainMouseSource(), at, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &line, &line, torq::Time::getCurrentTime(), down, torq::Time::getCurrentTime(), 1, dragged);
        };
        line.mouseUp (event ({ 10.0f, 10.0f }, { 10.0f, 10.0f }, torq::ModifierKeys::leftButtonModifier, false));
        const auto aboveNothing = torq::SystemClipboard::getTextFromClipboard() == "before" && ! line.isShowingCopied();
        line.mouseUp (event (on, on, torq::ModifierKeys::leftButtonModifier, false));
        const auto copiedLeft = torq::SystemClipboard::getTextFromClipboard() == "value-1" && line.isShowingCopied() && line.getShownText() == "Copied";
        torq::MessageManager::getInstance()->runDispatchLoopUntil (1700);
        const auto back = ! line.isShowingCopied() && line.getShownText() == wasShown;
        torq::SystemClipboard::copyTextToClipboard ("before");
        line.mouseUp (event (on, on, torq::ModifierKeys::rightButtonModifier, false));
        const auto copiedRight = torq::SystemClipboard::getTextFromClipboard() == "value-1";
        torq::MessageManager::getInstance()->runDispatchLoopUntil (1700);
        torq::SystemClipboard::copyTextToClipboard ("before");
        line.mouseUp (event (on + torq::Point<float> (30.0f, 0.0f), on, torq::ModifierKeys::leftButtonModifier, true));
        const auto dragNothing = torq::SystemClipboard::getTextFromClipboard() == "before" && ! line.isShowingCopied();
        const auto all = wasShown == "value-1" && tall && aboveNothing && copiedLeft && back && copiedRight && dragNothing;
        check (all, "copy line: the text laid out above the value (wrapped at the width), a click on the value with either button copies it and reads Copied for a moment, "
                    "then the value again; a drag, or a click on the text above, copies nothing"
               + torq::String (all ? "" : " (failed:") + torq::String (wasShown == "value-1" ? "" : " shown") + torq::String (tall ? "" : " layout")
               + torq::String (aboveNothing ? "" : " above") + torq::String (copiedLeft ? "" : " left") + torq::String (back ? "" : " back")
               + torq::String (copiedRight ? "" : " right") + torq::String (dragNothing ? "" : " drag") + torq::String (all ? "" : ")"));
    }
}

void runEditorBarTests()
{
    testVerticalZoom();
    testBar();
    testTimes();
    testCopyLine();
}
