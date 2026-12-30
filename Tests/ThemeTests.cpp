#include <torq/TorqHeader.h>
#include "../Source/Theme.h"
#include "../Source/PaletteEditor.h"
#include "../Source/WaveformView.h"
#include "../Source/AudioEdits.h"
#include "../Source/AudioEngine.h"
#include "../Source/TransportBar.h"
#include "../Source/OpenFiles.h"
#include "../Source/Dock.h"
#include "../Source/EffectDialog.h"
#include "../Source/SoundControls.h"
#include "TestUtils.h"
#include "ThemeTests.h"

namespace
{
    using TestUtils::check;

    void testContrast()
    {
        check (std::abs (Theme::contrast (torq::Colours::black, torq::Colours::white) - 21.0) < 1.0e-9
                   && std::abs (Theme::contrast (Theme::base, Theme::base) - 1.0) < 1.0e-9,
               "theme: contrast runs from 1 (the same colour) to 21 (black on white)");

        // Every theme with every accent: text is checked as text (WCAG 4.5:1, body text 7:1), and
        // lines, handles, the cursor and the waveform as graphics (3:1).
        torq::StringArray failures;
        auto leastBody = 100.0, leastDim = 100.0;

        for (auto& name : Theme::themeNames())
            for (auto& accentName : Theme::accentNames())
            {
                const auto p = Theme::make (name, accentName);
                const auto fail = [&] (const torq::String& what, double ratio, double needed)
                {
                    if (ratio < needed)
                        failures.add (name + "/" + accentName + " " + what + " " + torq::String (ratio, 2));
                };

                for (auto back : { p.inset, p.base, p.surface, p.raised, p.hover })
                {
                    leastBody = torq::jmin (leastBody, Theme::contrast (p.text, back));
                    fail ("text", Theme::contrast (p.text, back), 7.0);
                }

                for (auto back : { p.inset, p.base, p.surface, p.raised })
                {
                    leastDim = torq::jmin (leastDim, Theme::contrast (p.dimText, back));
                    fail ("secondary text", Theme::contrast (p.dimText, back), 4.5);
                }

                fail ("text on a button that is on", Theme::contrast (p.textStrong, p.accentDeep), 4.5);
                fail ("text on a selected row", Theme::contrast (p.textStrong, p.surface.overlaidWith (p.selection)), 4.5);
                fail ("the clock", Theme::contrast (p.accentLight, p.inset), 4.5);
                fail ("disabled text", Theme::contrast (p.faintText, p.surface), 3.0);
                fail ("the accent", Theme::contrast (p.accent, p.base), 3.0);
                fail ("the cursor", Theme::contrast (p.cursor, p.canvas), 3.0);
                fail ("the waveform", Theme::contrast (p.waveform, p.canvas), 3.0);
                fail ("danger", Theme::contrast (p.danger, p.base), 3.0);
                fail ("button edges", Theme::contrast (p.lineStrong, p.raised), 1.5);
            }

        check (failures.isEmpty(), "theme: in all " + torq::String (Theme::themeNames().size()) + " themes with all " + torq::String (Theme::accentNames().size()) + " accents, body text reads at 7:1 or better (least "
                                       + torq::String (leastBody, 1) + "), secondary text at 4.5:1 (least " + torq::String (leastDim, 1)
                                       + "), and the accent, cursor, waveform and edges stand out" + (failures.isEmpty() ? torq::String() : ": " + failures.joinIntoString ("; ")));

        const auto unknown = Theme::make ("Sepia", "Plaid");
        check (unknown.name == "Dark" && unknown.accent == Theme::make ("Dark", "Blue").accent && Theme::make ("Light", "Teal").light
                   && Theme::make ("Light", "Teal").overlay == torq::Colours::black && Theme::make ("Darker", "Teal").overlay == torq::Colours::white,
               "theme: an unknown theme or accent falls back to Dark and Blue, and overlays are black on Light and white on the dark themes");
    }

    void testWaveformColours()
    {
        torq::StringArray failures;
        auto least = 100.0;

        for (auto& name : Theme::themeNames())
            for (auto& waveform : Theme::waveformNames())
            {
                const auto p = Theme::make (name, "Blue", waveform);

                for (auto back : { p.canvas, p.lane, p.laneAlternate })
                {
                    const auto ratio = Theme::contrast (p.waveform, back);
                    least = torq::jmin (least, ratio);

                    if (ratio < 3.0)
                        failures.add (name + "/" + waveform + " " + torq::String (ratio, 2));
                }
            }

        check (failures.isEmpty() && Theme::waveformNames().size() == 7 && Theme::waveformNames()[0] == "Theme" && Theme::waveformNames()[1] == "Match Accent",
               "theme: each of the 7 waveform colours (including Match Accent) stands out at 3:1 or better on the canvas and lanes of all " + torq::String (Theme::themeNames().size()) + " themes (least "
                   + torq::String (least, 1) + ")" + (failures.isEmpty() ? torq::String() : ": " + failures.joinIntoString ("; ")));

        const auto own = Theme::make ("Light", "Teal");
        const auto amberLight = Theme::make ("Light", "Teal", "Amber"), amberDark = Theme::make ("Dark", "Teal", "Amber");
        check (Theme::make ("Light", "Teal", "Theme").waveform == own.waveform && Theme::make ("Light", "Teal", "Plaid").waveform == own.waveform
                   && amberLight.waveform != own.waveform && amberLight.waveform != amberDark.waveform && amberLight.accent == own.accent,
               "theme: a chosen waveform colour replaces the theme's own, in a darker tone on Light; Theme or an unknown name keeps the theme's");
    }

    void testSwitching()
    {
        Theme::LookAndFeel look;
        torq::Label label;
        label.setLookAndFeel (&look);
        Theme::follow (label, torq::Label::textColourId, Theme::dimText);
        auto gone = std::make_unique<torq::Label>();
        Theme::follow (*gone, torq::Label::textColourId, Theme::text);
        gone.reset();   // a follower that has gone is passed over

        Theme::apply (Theme::make ("Light", "Orange"));
        const auto light = Theme::make ("Light", "Orange");
        const auto switched = Theme::base == light.base && Theme::accent == light.accent && Theme::current().name == "Light"
                              && label.findColour (torq::Label::textColourId) == light.dimText
                              && look.findColour (torq::TextButton::buttonColourId) == light.raised
                              && look.findColour (torq::PopupMenu::highlightedBackgroundColourId) == light.accentDeep;

        AudioEngine engine;
        torq::AudioBuffer<float> b (1, 4800);
        b.clear();
        engine.document.reset (AudioEdits::fromBuffer (std::move (b)), 48000.0, {}, 24);
        WaveformView view (engine);
        view.setBounds (0, 0, 600, 300);
        view.zoomToFit();
        const auto area = view.getWaveArea();
        const auto drawnLight = view.createComponentSnapshot (view.getLocalBounds()).getPixelAt (area.getCentreX(), area.getY() + 30);

        Theme::apply (Theme::make ("Dark", "Blue"));
        view.sendLookAndFeelChange();
        const auto drawnDark = view.createComponentSnapshot (view.getLocalBounds()).getPixelAt (area.getCentreX(), area.getY() + 30);
        const auto back = Theme::base == Theme::make ("Dark", "Blue").base && label.findColour (torq::Label::textColourId) == Theme::dimText;
        label.setLookAndFeel (nullptr);

        check (switched && back, "theme: switching sets every colour, the controls' look and the colours controls follow, and switching back restores them");
        check (drawnLight == light.canvas && drawnDark == Theme::canvas,
               "theme: the waveform view draws its background in the theme in use, redrawn when the theme changes");
    }

    void testControls()
    {
        Theme::LookAndFeel look;
        torq::TextButton button ("Open...");
        button.setLookAndFeel (&look);
        button.setSize (90, 26);
        const auto offSnap = button.createComponentSnapshot (button.getLocalBounds());
        const auto offTop = offSnap.getPixelAt (45, 4);
        const auto offBot = offSnap.getPixelAt (45, 22);
        button.setToggleState (true, torq::dontSendNotification);
        const auto onSnap = button.createComponentSnapshot (button.getLocalBounds());
        const auto on = onSnap.getPixelAt (45, 13);
        const auto edge = onSnap.getPixelAt (45, 0);
        check (offTop.getBrightness() > offBot.getBrightness() && std::abs ((int) offTop.getRed() - (int) Theme::raised.getRed()) <= 20
                   && on.getBlue() > offTop.getBlue() && edge.getBlue() > edge.getRed() + 40,
               "theme: a button renders with a machined top-to-bottom bevel, and lights up in the accent when on");

        torq::ComboBox box;
        box.setLookAndFeel (&look);
        box.addItem ("Analog 1 / Analog 2", 1);
        box.setSelectedId (1);
        box.setSize (200, 26);
        torq::TextEditor field;
        field.setLookAndFeel (&look);
        field.setSize (200, 24);
        torq::ScrollBar bar (true);
        bar.setLookAndFeel (&look);
        bar.setSize (10, 200);
        bar.setRangeLimits (0.0, 100.0);
        bar.setCurrentRange (0.0, 25.0);
        const auto fieldPixel = field.createComponentSnapshot (field.getLocalBounds()).getPixelAt (100, 12);
        const auto boxSnap = box.createComponentSnapshot (box.getLocalBounds());
        const auto boxTop = boxSnap.getPixelAt (10, 4);
        const auto boxBot = boxSnap.getPixelAt (10, 22);
        const auto thumb = bar.createComponentSnapshot (bar.getLocalBounds()).getPixelAt (5, 20);
        check (fieldPixel == Theme::inset && boxTop.getBrightness() >= boxBot.getBrightness()
                   && std::abs ((int) boxTop.getRed() - (int) Theme::raised.getRed()) <= 20
                   && thumb == Theme::lineStrong.brighter (0.22f),
               "theme: text fields sit in the inset colour, menus use a machined raised bevel, and scroll bars a quiet grey");

        const auto tip = look.getTooltipBounds ("Show or hide the panel metering what goes to the outputs", { 100, 100 }, { 0, 0, 1000, 800 });
        check (tip.getWidth() > 100 && tip.getWidth() <= 360 + 2 * Theme::gap + 2 && tip.getX() > 100 && tip.getY() > 100,
               "theme: a tooltip sits beside the mouse, its lines kept to a readable width");

        for (auto* c : std::initializer_list<torq::Component*> { &button, &box, &field, &bar })
            c->setLookAndFeel (nullptr);

        // Hardware console sliders (horizontal, bipolar, vertical, bar, rotary), primary button, LED pill toggle, and EffectDialog.
        const auto distinctPixels = [] (const torq::Image& img)
        {
            std::set<torq::uint32> colours;
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                {
                    const auto c = img.getPixelAt (x, y);
                    colours.insert (((torq::uint32) c.getAlpha() << 24) | ((torq::uint32) c.getRed() << 16)
                                    | ((torq::uint32) c.getGreen() << 8) | (torq::uint32) c.getBlue());
                }
            return (int) colours.size();
        };

        torq::Slider horiz (torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight);
        horiz.setLookAndFeel (&look);
        horiz.setRange (0.0, 60.0, 0.5);
        horiz.setValue (18.0, torq::dontSendNotification);
        horiz.setDoubleClickReturnValue (true, 12.0);
        horiz.setTextBoxStyle (torq::Slider::TextBoxRight, false, 80, 24);
        horiz.setSize (320, 28);

        torq::Slider bip (torq::Slider::LinearHorizontal, torq::Slider::TextBoxRight);
        bip.setLookAndFeel (&look);
        bip.setRange (-12.0, 12.0, 0.5);
        bip.setValue (6.0, torq::dontSendNotification);
        bip.setDoubleClickReturnValue (true, 0.0);
        bip.setTextBoxStyle (torq::Slider::TextBoxRight, false, 70, 24);
        bip.setSize (300, 28);

        torq::Slider vert (torq::Slider::LinearVertical, torq::Slider::NoTextBox);
        vert.setLookAndFeel (&look);
        vert.setRange (-60.0, 12.0, 0.1);
        vert.setValue (0.0, torq::dontSendNotification);
        vert.setDoubleClickReturnValue (true, 0.0);
        vert.setSize (32, 140);

        torq::Slider volBar (torq::Slider::LinearBar, torq::Slider::NoTextBox);
        volBar.setLookAndFeel (&look);
        volBar.setRange (-60.0, 12.0, 0.1);
        volBar.setValue (0.0, torq::dontSendNotification);
        volBar.setSize (140, 22);

        torq::Slider rot (torq::Slider::RotaryVerticalDrag, torq::Slider::NoTextBox);
        rot.setLookAndFeel (&look);
        rot.setRange (-100.0, 100.0, 1.0);
        rot.setValue (40.0, torq::dontSendNotification);
        rot.setSize (48, 48);

        torq::TextButton primary ("Reduce");
        primary.setLookAndFeel (&look);
        Theme::markPrimary (primary);
        primary.setSize (104, 28);

        torq::ToggleButton pill ("Preview");
        pill.setLookAndFeel (&look);
        Theme::markPill (pill);
        pill.setSize (90, 26);
        const auto pillOffSnap = pill.createComponentSnapshot (pill.getLocalBounds());
        pill.setToggleState (true, torq::dontSendNotification);
        const auto pillOnSnap = pill.createComponentSnapshot (pill.getLocalBounds());

        const auto volSnap = volBar.createComponentSnapshot (volBar.getLocalBounds());
        const auto volLeftFill = volSnap.getPixelAt (16, 11);
        const auto primaryPx = primary.createComponentSnapshot (primary.getLocalBounds()).getPixelAt (52, 14);

        EffectDialog::Options dlgOpts;
        dlgOpts.message = "Test helper copy.";
        dlgOpts.fields = { { "reduction", "Reduction (dB)", 12.0, 1, {}, 0.0, 60.0, 0.5 },
                           { "threshold", "Threshold (dB)", 3.0, 1, {}, -10.0, 20.0, 0.5 } };
        dlgOpts.applyText = "Reduce";
        dlgOpts.drawPreview = [] (torq::Graphics& g, torq::Rectangle<float> well, const EffectDialog::Values&, bool)
        {
            torq::Path p;
            p.startNewSubPath (well.getX() + 6.0f, well.getCentreY());
            p.lineTo (well.getRight() - 6.0f, well.getCentreY() - 8.0f);
            SoundControls::drawGlowingCurve (g, p, Theme::accent, well, true);
        };
        EffectDialog dlg (dlgOpts);
        dlg.setLookAndFeel (&look);
        const auto dlgSnap = dlg.createComponentSnapshot (dlg.getLocalBounds());

        check (distinctPixels (horiz.createComponentSnapshot (horiz.getLocalBounds())) >= 10
                   && distinctPixels (bip.createComponentSnapshot (bip.getLocalBounds())) >= 10
                   && distinctPixels (vert.createComponentSnapshot (vert.getLocalBounds())) >= 10
                   && distinctPixels (rot.createComponentSnapshot (rot.getLocalBounds())) >= 10
                   && volLeftFill != Theme::inset
                   && primaryPx != Theme::raised
                   && distinctPixels (pillOffSnap) >= 5 && distinctPixels (pillOnSnap) >= 6
                   && distinctPixels (dlgSnap) >= 12,
               "theme: hardware console sliders, asymmetric volume bar fill, primary CTA, LED pill toggle and EffectDialog render cleanly");

        for (auto* c : std::initializer_list<torq::Component*> { &horiz, &bip, &vert, &volBar, &rot, &primary, &pill, &dlg })
            c->setLookAndFeel (nullptr);
    }

    void testDensity()
    {
        torq::ApplicationCommandManager commands;
        TransportBar::Bar bar (commands, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
        bar.setBounds (0, 0, bar.getIdealWidth(), TransportBar::Bar::height);
        const auto last = bar.getButton (10).getBounds();
        check (last.getRight() <= bar.getWidth() && bar.getWidth() - last.getRight() <= 4 && last.getHeight() == TransportBar::Bar::height
                   && bar.getButton (1).getX() == 0,
               "layout: the transport bar's ideal width holds its ten buttons and the time with no more than a gap to spare, each button as tall as the bar");
        check (Dock::Area::tabHeight == 22 && FileTabs::height == 24 && TransportBar::Bar::height == 28,
               "layout: panel tabs 22 pixels high, file tabs 24 and the transport 28");
    }
    void testCustomPalettesAndEditor()
    {
        // 1. All 12 curated studio palettes pass every Theme::audit() WCAG check.
        const auto& allPresets = Theme::presets();
        bool presetsOk = allPresets.size() == 12 && allPresets[0].id == "torqwave-orange";
        for (const auto& pr : allPresets)
        {
            const auto pal = Theme::make (Theme::CustomSpec::fromPreset (pr));
            const auto checks = Theme::audit (pal);
            if (checks.size() != 9)
                presetsOk = false;
            for (const auto& c : checks)
                if (! c.pass())
                    presetsOk = false;
        }
        check (presetsOk, "theme: all 12 curated studio palettes pass all 9 WCAG contrast checks in Theme::audit()");

        // 2. Wordmark follows chosen accent by default, or locks to brandOrange() when toggled off.
        {
            auto s = Theme::CustomSpec::fromPreset (*Theme::findPreset ("studio-blue"));
            s.wordmarkFollowsAccent = true;
            Theme::apply (s);
            const bool follows = Theme::wordmarkColour() == Theme::accent && Theme::wordmarkColour() != Theme::brandOrange();
            s.wordmarkFollowsAccent = false;
            Theme::apply (s);
            const bool fixed = Theme::wordmarkColour() == Theme::brandOrange();
            check (follows && fixed, "theme: wordmarkColour() follows user accent when enabled and locks to brandOrange() when disabled");
        }

        // 3. Auto-derived surface ramp from custom Base (both dark and light) + all 28 per-token overrides.
        {
            Theme::CustomSpec darkSpec;
            darkSpec.setOverride (Theme::Token::base, torq::Colour (0xff18121fu));
            const auto dp = Theme::make (darkSpec);
            const bool darkDerived = ! dp.light && dp.base == torq::Colour (0xff18121fu) && dp.inset.getBrightness() < dp.base.getBrightness()
                                     && dp.raised.getBrightness() > dp.surface.getBrightness() && dp.overlay == torq::Colours::white;

            Theme::CustomSpec lightSpec;
            lightSpec.setOverride (Theme::Token::base, torq::Colour (0xffe8f0f5u));
            const auto lp = Theme::make (lightSpec);
            const bool lightDerived = lp.light && lp.base == torq::Colour (0xffe8f0f5u) && lp.overlay == torq::Colours::black;

            Theme::CustomSpec fullSpec;
            for (int i = 0; i < Theme::tokenCount; ++i)
            {
                const auto tok = static_cast<Theme::Token> (i);
                const torq::Colour testCol (0xff102030u + static_cast<torq::uint32> (i * 0x00030201u));
                fullSpec.setOverride (tok, tok == Theme::Token::selection ? testCol.withAlpha (0.4f) : testCol);
            }
            const auto fp = Theme::make (fullSpec);
            bool all28 = fullSpec.overrideCount() == Theme::tokenCount && Theme::tokenCount == 28;
            for (int i = 0; i < Theme::tokenCount; ++i)
            {
                const auto tok = static_cast<Theme::Token> (i);
                const auto expected = *fullSpec.overrides[static_cast<size_t> (i)];
                if (Theme::getToken (fp, tok) != expected)
                    all28 = false;
            }
            check (darkDerived && lightDerived && all28,
                   "theme: custom Base auto-derives dark/light surface ramps and all 28 palette tokens override independently");
        }

        // 4. autoFixContrast() repairs broken low-contrast custom overrides to pass all 9 checks.
        {
            Theme::CustomSpec bad;
            bad.baseTheme = "Dark";
            bad.setOverride (Theme::Token::accent, torq::Colour (0xff101318u));
            bad.setOverride (Theme::Token::waveform, torq::Colour (0xff12151bu));
            bad.setOverride (Theme::Token::cursor, torq::Colour (0xff11141au));
            const auto before = Theme::audit (Theme::make (bad));
            bool hadFail = false;
            for (const auto& c : before)
                if (! c.pass())
                    hadFail = true;

            const auto fixed = Theme::autoFixContrast (bad);
            const auto after = Theme::audit (Theme::make (fixed));
            bool allFixed = true;
            for (const auto& c : after)
                if (! c.pass())
                    allFixed = false;

            check (hadFail && allFixed, "theme: autoFixContrast() repairs low-contrast custom accent, waveform and cursor overrides to pass WCAG");
        }

        // 5. .tqtheme JSON round-trip + strict malformed/oversized/traversal rejection + user store CRUD.
        {
            Theme::CustomSpec orig;
            orig.name = "Midnight Mint";
            orig.presetId = {};
            orig.baseTheme = "Midnight";
            orig.accentName = "Emerald";
            orig.waveformName = "Match Accent";
            orig.wordmarkFollowsAccent = false;
            orig.setOverride (Theme::Token::accent, torq::Colour (0xff33cc99u));
            orig.setOverride (Theme::Token::selection, torq::Colour (0x5533cc99u));
            orig.setOverride (Theme::Token::cursor, torq::Colour (0xffffe066u));

            const auto json = Theme::toJson (orig, false);
            torq::String err;
            const auto round = Theme::fromJson (json, &err);
            const bool roundOk = round.has_value() && *round == orig && err.isEmpty();

            const bool badRejected = ! Theme::fromJson ("not json", &err).has_value()
                                     && ! Theme::fromJson ("{\"schema\":\"wrong.v9\"}", &err).has_value()
                                     && ! Theme::fromJson ("{\"schema\":\"torqwave.theme.v1\",\"tokens\":{\"accent\":\"#ZZZZZZ\"}}", &err).has_value()
                                     && ! Theme::fromJson (torq::String::repeatedString ("a", 300 * 1024), &err).has_value();

            const auto tmpDir = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                    .getChildFile ("torqwave-palette-test-" + torq::String::toHexString (torq::Random::getSystemRandom().nextInt64()));
            tmpDir.createDirectory();
            const bool saved = Theme::saveUserPalette (tmpDir, orig, &err);
            const auto loaded = Theme::loadUserPalettes (tmpDir);
            const auto found = Theme::findSavedPalette (tmpDir, "Midnight Mint");
            // Built-in overwrite and path-traversal names must be refused cleanly.
            auto builtInClash = orig;
            builtInClash.name = "Torqwave Orange";
            const bool clashRefused = ! Theme::saveUserPalette (tmpDir, builtInClash, &err);
            auto emptySlug = orig;
            emptySlug.name = "../..///";
            const bool traversalRefused = ! Theme::saveUserPalette (tmpDir, emptySlug, &err);
            const bool deleted = Theme::deleteUserPalette (tmpDir, "Midnight Mint") && Theme::loadUserPalettes (tmpDir).empty();
            tmpDir.deleteRecursively();

            check (roundOk && badRejected && saved && loaded.size() == 1 && found.has_value() && *found == orig
                       && clashRefused && traversalRefused && deleted,
                   "theme: .tqtheme JSON round-trips, rejects malformed/oversized input, and local palette store saves/loads/deletes safely");
        }

        // 6. PaletteEditor headless smoke & interaction test (desktop + narrow iPad widths).
        {
            Theme::CustomSpec active = Theme::CustomSpec::fromPreset (*Theme::findPreset ("torqwave-orange"));
            Theme::apply (active);
            const auto tmpDir = torq::File::getSpecialLocation (torq::File::tempDirectory)
                                    .getChildFile ("torqwave-palette-ui-" + torq::String::toHexString (torq::Random::getSystemRandom().nextInt64()));
            tmpDir.createDirectory();

            int heightNotifications = 0;
            PaletteEditor::Callbacks cbs;
            cbs.getSpec = [&] { return active; };
            cbs.applySpec = [&] (const Theme::CustomSpec& next) { active = next; Theme::apply (next); };
            cbs.getUserPalettesFolder = [&] { return tmpDir; };
            cbs.onHeightChanged = [&] { ++heightNotifications; };

            Theme::LookAndFeel look;
            PaletteEditor editor (std::move (cbs));
            editor.setLookAndFeel (&look);
            const int hDesktop = editor.preferredHeightForWidth (640);
            const int hIpad = editor.preferredHeightForWidth (340);
            editor.setSize (640, hDesktop);

            editor.openTokenPicker (Theme::Token::accent);
            const int hWithPicker = editor.preferredHeightForWidth (640);
            const bool hexApplied = editor.setPickerHex ("#33CC99") && Theme::accent == torq::Colour (0xff33cc99u);
            editor.setAdvancedOpen (true);
            const int hWithAdvanced = editor.preferredHeightForWidth (640);
            const auto snapDesktop = editor.createComponentSnapshot (editor.getLocalBounds());
            editor.setSize (340, editor.preferredHeightForWidth (340));
            const auto snapIpad = editor.createComponentSnapshot (editor.getLocalBounds());

            editor.setPickerHex ("#0C0F14");
            editor.triggerAutoFix();
            const bool fixedOk = editor.getAuditSummaryText().contains ("WCAG PASS");

            editor.setLookAndFeel (nullptr);
            tmpDir.deleteRecursively();

            check (hDesktop > 300 && hIpad > hDesktop && hWithPicker > hDesktop && hWithAdvanced > hWithPicker
                       && hexApplied && fixedOk && heightNotifications > 0
                       && snapDesktop.isValid() && snapIpad.isValid(),
                   "theme: PaletteEditor renders on desktop and iPad widths, edits tokens via HSV/Hex picker, expands all 28 tokens, and runs Auto-Fix");
        }

        // Restore clean baseline theme for any subsequent tests.
        Theme::apply (Theme::CustomSpec::fromPreset (*Theme::findPreset ("torqwave-orange")));
    }
}

void runThemeTests()
{
    testDensity();
    testContrast();
    testWaveformColours();
    testSwitching();
    testControls();
    testCustomPalettesAndEditor();
}
