// Integration checks against the real machine: document editing and file I/O, the plug-in scanner
// worker, the audio device (including multi-output interfaces) and rack save/restore with real plug-ins.
// The player is never started, so nothing is heard.

#include <torq/TorqHeader.h>
#include "../Source/Sampler.h"
#include "../Source/SequenceLibrary.h"
#include "../Source/AudioEngine.h"
#include "../Source/PluginScanner.h"
#include "../Source/AudioEdits.h"
#include "../Source/PluginMenu.h"
#include "../Source/RackView.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/EffectDialog.h"
#include "../Source/SoundControls.h"
#include "DocumentTests.h"
#include "RecorderTests.h"
#include "MarkerTests.h"
#include "ConverterTests.h"
#include "SpectralTests.h"
#include "LoudnessTests.h"
#include "SoundLibraryTests.h"
#include "EqTests.h"
#include "DynamicsTests.h"
#include "ModulationTests.h"
#include "ReverbTests.h"
#include "ConvolverTests.h"
#include "EffectPresetsTests.h"
#include "GraphicEqTests.h"
#include "DockTests.h"
#include "OpenFilesTests.h"
#include "SettingsPanelTests.h"
#include "PanelTests.h"
#include "ThemeTests.h"
#include "EditorBarTests.h"
#include "NavigationTests.h"
#include "RestorationTests.h"
#include "GeneratorTests.h"
#include "InstrumentTests.h"
#include "WaveSynthBankTests.h"
#include "../Source/WaveSynth.h"
#include "../Source/DrumMachine.h"
#include "SwarmGuitarTests.h"
#include "PatternEditorTests.h"
#include "Vst2HostTests.h"
#include "SamplerTests.h"
#include "SamplerContent.h"
#include "InstrumentKeysTests.h"
#include "SoundDemos.h"
#include "SignalConsoleTests.h"
#include "DecryptTests.h"
#include "BatteryKitTests.h"
#include "MaschineKitTests.h"
#include "FlpImportTests.h"
#include "DawProjectTests.h"
#include "Release024Tests.h"
#include "DecryptReal.h"
#include "WaveSynthTests.h"
#include "SynthClickTests.h"
#include "Release023Tests.h"
#include "DrumMachineTests.h"
#include "PresetTests.h"
#include "SoundControlsTests.h"
#include "InstrumentTrackTests.h"
#include "NoteEditorTests.h"
#include "DesktopGuiInteractionTests.h"
#include "MidiInputTests.h"
#include "LossyFilesTests.h"
#include "FfmpegTests.h"
#include "FileInfoTests.h"
#include "SpectralShapeTests.h"
#include "DuckingTests.h"
#include "FadeHandleTests.h"
#include "TimeViewStripTests.h"
#include "MultibandTests.h"
#include "DynamicEqTests.h"
#include "ExciterTests.h"
#include "MaximizerTests.h"
#include "TransientShaperTests.h"
#include "MatchEqTests.h"
#include "TonalBalanceTests.h"
#include "DitherTests.h"
#include "DialogueIsolationTests.h"
#include "AdaptiveDenoiseTests.h"
#include "PlosiveTests.h"
#include "BreathTests.h"
#include "SpillTests.h"
#include "WowFlutterTests.h"
#include "SpectralRecoveryTests.h"
#include "RebalanceTests.h"
#include "AmbienceTests.h"
#include "DialogueContourTests.h"
#include "AzimuthTests.h"
#include "GuideTests.h"
#include "HomeTests.h"
#include "ResumeTests.h"
#include "AiTests.h"
#include "AiEval.h"
#include "CodecPreviewTests.h"
#include "BuiltInEffectsTests.h"
#include "EffectPreviewTests.h"
#include "NoiseTests.h"
#include "DereverbTests.h"
#include "LevellerTests.h"
#include "CentreChannelTests.h"
#include "PhaseCorrectionTests.h"
#include "PitchCorrectionTests.h"
#include "ScrubberTests.h"
#include "ClickTests.h"
#include "SessionTests.h"
#include "TrackEffectsTests.h"
#include "BusTests.h"
#include "SidechainTests.h"
#include "BatchTests.h"
#include "SequencesTests.h"
#include "SurroundTests.h"
#include "SurroundSessionTests.h"
#include "SurroundEffectsTests.h"
#include "SpatialAdmTests.h"
#include "AdmComplianceTests.h"
#include "SpatialBaselineTests.h"
#include "SpatialRenderComplianceTests.h"
#include "SessionScrubTests.h"
#include "VideoTests.h"
#include "ProjectTests.h"
#include "AutomationTests.h"
#include "MultitrackViewTests.h"
#include "MixDownTests.h"
#include "EffectAutomationTests.h"
#include "TrackRecordingTests.h"
#include "CompTests.h"
#include "ArrangerTests.h"
#include "AutomationModeTests.h"
#include "DrumGridTests.h"
#include "MidiOutTests.h"
#include "ControlSurfaceTests.h"
#include "TempoFollowTests.h"
#include "StressTests.h"
#include "SequenceTests.h"
#include "CrossfadeTests.h"
#include "SoundDesignTests.h"
#include "PictureTests.h"
#include "SmallPiecesTests.h"
#include "MetronomeTests.h"
#include "MixerTests.h"
#include "BounceTests.h"
#include "AuditionTests.h"
#include "PluginTests.h"
#include "CommandAuditTests.h"
#include "PlayheadTests.h"
#include "StatisticsTests.h"
#include "ExtremeStretchTests.h"
#include "TimeFormatTests.h"
#include "TestPlugins.h"
#include "TestUtils.h"
#include "../Source/EditorBar.h"
#include "../Source/Statistics.h"
#include "../Source/TonalBalance.h"
#include "../Source/MultitrackView.h"
#include "../Source/MarkerTable.h"
#include "../Source/TimeFormat.h"
#include "../Source/Theme.h"
#include "../Source/Session.h"

namespace
{
    using TestUtils::check;
    using TestUtils::runUntil;

    torq::AudioPluginFormat* findFormat (AudioEngine& engine, const torq::String& name)
    {
        for (auto* f : engine.pluginFormatManager.getFormats())
            if (f->getName() == name)
                return f;

        return nullptr;
    }

    void testScanner (AudioEngine& engine, torq::Array<torq::PluginDescription>& found)
    {
        // The built app is the worker, exactly as in production.
        OutOfProcessScanner scanner (TestUtils::appExecutable);

        if (auto* au = findFormat (engine, "AudioUnit"))
        {
            // Apple's AUDelay ships with macOS: type aufx, subtype dely, manufacturer appl.
            torq::OwnedArray<torq::PluginDescription> results;
            const auto ok = scanner.findPluginTypesFor (*au, results, "AudioUnit:Effects/aufx,dely,appl");
            check (ok && results.size() == 1, "out-of-process scan finds Apple AUDelay (" + torq::String (results.size()) + ")");

            for (auto* d : results)
                found.add (*d);
        }

        if (auto* vst3 = findFormat (engine, "VST3"))
        {
            torq::StringArray candidates;

           #if TORQ_WINDOWS
            const auto env = [] (const char* name) { return torq::SystemStats::getEnvironmentVariable (name, {}); };
            const torq::Array<torq::File> dirs { torq::File (env ("CommonProgramFiles") + "/VST3"),
                                                 torq::File (env ("LOCALAPPDATA") + "/Programs/Common/VST3") };
           #else
            const torq::Array<torq::File> dirs { torq::File ("/Library/Audio/Plug-Ins/VST3"),
                                                 torq::File::getSpecialLocation (torq::File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/VST3") };
           #endif

            for (auto& dir : dirs)
                for (auto& f : dir.findChildFiles (torq::File::findDirectories, false, "*.vst3"))
                    candidates.add (f.getFullPathName());

            candidates.sort (true);
            int scanned = 0, withTypes = 0;

            for (auto& path : candidates)
            {
                if (scanned == 8)
                    break;

                torq::OwnedArray<torq::PluginDescription> results;
                const auto ok = scanner.findPluginTypesFor (*vst3, results, path);
                ++scanned;
                std::cout << "      VST3 " << torq::File (path).getFileName() << ": "
                          << (ok ? torq::String (results.size()) + " type(s)" : torq::String ("worker failed")) << std::endl;

                if (ok && ! results.isEmpty())
                {
                    ++withTypes;

                    for (auto* d : results)
                        if (! d->isInstrument)
                            found.add (*d);
                }
            }

           #if ! TORQ_MAC
            if (candidates.isEmpty())   // macOS always has some; a fresh Windows machine none
                std::cout << "      (no VST3 plug-ins installed; scan of installed bundles skipped)" << std::endl;
            else
           #endif
            check (withTypes > 0, "out-of-process scan reads VST3 bundles (" + torq::String (withTypes) + "/" + torq::String (scanned) + ")");
        }

        scanner.scanFinished();
    }

    void testDevice (AudioEngine& engine)
    {
        const auto error = engine.openDevice (nullptr);
        check (error.isEmpty(), "device opens" + (error.isEmpty() ? torq::String() : ": " + error));

        auto* device = engine.deviceManager.getCurrentAudioDevice();

        if (device == nullptr)
            return;

        {
            // The probe at launch asks for the same device the engine opens, off the message thread,
            // and for a saved one that has gone, the default.
            torq::String probed, savedProbed, goneProbed;
            torq::XmlElement saved ("DEVICESETUP"), gone ("DEVICESETUP");
            saved.setAttribute ("audioOutputDeviceName", device->getName());
            gone.setAttribute ("audioOutputDeviceName", "No Such Interface");
            std::thread ([&]
            {
                probed = AudioEngine::probeDevice (nullptr);
                savedProbed = AudioEngine::probeDevice (&saved);
                goneProbed = AudioEngine::probeDevice (&gone);
            }).join();
            check (probed == device->getName() && savedProbed == device->getName() && goneProbed == probed,
                   "device probe: off the message thread it finds the device the engine opens (" + probed + "), the saved one, "
                   "and the default for one that has gone");

            // A setup saved while no device was open names none; it is passed over, so the default opens.
            torq::XmlElement none ("DEVICESETUP");
            none.setAttribute ("deviceType", "");
            none.setAttribute ("audioOutputDeviceName", "");
            none.setAttribute ("audioInputDeviceName", "");
            AudioEngine fresh;
            const auto freshError = fresh.openDevice (&none);
            auto* opened = fresh.deviceManager.getCurrentAudioDevice();
            check (AudioEngine::namingADevice (&none) == nullptr && AudioEngine::namingADevice (&saved) == &saved
                       && freshError.isEmpty() && opened != nullptr && opened->getName() == probed,
                   "device: a saved setup naming no device opens the default (" + (opened != nullptr ? opened->getName() : torq::String ("none")) + ")");
        }

        const auto names = device->getOutputChannelNames();
        std::cout << "      device: " << device->getName() << ", " << names.size() << " outputs, "
                  << device->getCurrentSampleRate() << " Hz, " << device->getCurrentBufferSizeSamples() << " samples" << std::endl;

        if (names.size() >= 10)
        {
            // Route to the fifth pair (channels 9/10) and check those device channels are active.
            engine.setOutputPair (8);
            const auto active = device->getActiveOutputChannels();
            check (engine.getOutputPair() == 8 && active[8] && active[9], "output pair 9/10 selected and active");
        }

        engine.setOutputPair (0);
        const auto active = engine.deviceManager.getCurrentAudioDevice()->getActiveOutputChannels();
        check (engine.getOutputPair() == 0 && active[0] && active[1], "output pair 1/2 selected and active");

        engine.setOutputPair (10000);
        check (engine.getOutputPair() == 0, "out-of-range output pair falls back to 1/2");

        if (names.size() >= 8)
        {
            // A track out of outputs 7/8 and a bus out of 31/32, which an interface with fewer
            // outputs doesn't have: the first pair is turned on and connected, the other left out.
            SessionState s;
            s.sampleRate = 48000.0;
            const auto trackId = s.addTrack().id;
            const auto busId = s.addBus().id;
            SessionEdits::setTrackDeviceOutput (s, trackId, 6);
            SessionEdits::setTrackDeviceOutput (s, busId, 30);
            engine.getPlayer().setMode (DocumentPlayerProcessor::Mode::session);   // connected while the session plays
            engine.session.reset (s, {});
            engine.useDeviceOutputs();
            TestUtils::runUntil ([&] { return engine.playsOutOf (6) && engine.playsOutOf (7); }, 5000);
            const auto on = engine.deviceManager.getCurrentAudioDevice()->getActiveOutputChannels();
            const auto connected = engine.playsOutOf (6) && engine.playsOutOf (7) && on[6] && on[7] && ! engine.playsOutOf (5) && ! engine.playsOutOf (8);
            const auto beyond = names.size() > 31 || (! engine.playsOutOf (30) && ! engine.playsOutOf (31));

            // Back to the mix: disconnected.
            SessionEdits::setTrackOutput (s, trackId, 0);
            engine.session.apply (s, "Track Output");
            TestUtils::runUntil ([&] { return ! engine.playsOutOf (6); }, 5000);
            check (connected && beyond && ! engine.playsOutOf (6) && ! engine.playsOutOf (7),
                   "interface outputs: a track set to outputs 7/8 of the " + torq::String (names.size()) + "-output interface turns them on "
                   "and is connected to them; a pair it doesn't have is left out; back to the mix, disconnected");
            engine.session.reset (SessionState(), {});
            engine.getPlayer().setMode (DocumentPlayerProcessor::Mode::document);
            engine.useDeviceOutputs();
        }
    }

    /** Arms the device's first two inputs and records a second while the document plays,
        checking the real device's callback order gives an anchor. */
    void testOutputLatency (AudioEngine& engine)
    {
        // With the device open the graph is prepared: a preview effect with 64 frames of latency is
        // reported to the player as it joins the chain, and taken back when it leaves.
        if (engine.deviceManager.getCurrentAudioDevice() == nullptr)
            return;

        auto& player = engine.getPlayer();
        engine.setPreviewEffect (std::make_unique<TestPlugins::DelayPlugin> (64, 1.0f));
        runUntil ([&] { return player.getOutputLatency() == 64; }, 5000);
        const auto told = player.getOutputLatency() == 64 && engine.getOutputLatency() == 64;
        engine.setPreviewEffect (nullptr);
        runUntil ([&] { return player.getOutputLatency() == 0; }, 5000);
        check (told && player.getOutputLatency() == 0 && engine.getOutputLatency() == 0,
               "output latency: a preview effect's 64 frames reach the player through the graph, and go when it is cleared");
    }

    void testLiveInput (AudioEngine& engine)
    {
        auto* device = engine.deviceManager.getCurrentAudioDevice();
        const auto names = engine.getDeviceInputChannelNames();
        std::cout << "      inputs: " << names.size() << std::endl;

        if (device == nullptr || names.size() < 2)
            return;

        const auto error = engine.setInput (0, 2);
        device = engine.deviceManager.getCurrentAudioDevice();
        const auto active = device->getActiveInputChannels();
        check (error.isEmpty() && active[0] && active[1] && engine.getRecorder().isInputActive(),
               "input 1/2 armed" + (error.isEmpty() ? torq::String() : ": " + error));

        const auto rate = device->getCurrentSampleRate();
        const auto latency = engine.getRoundTripLatency();
        std::cout << "      round trip " << latency << " frames at " << rate << " Hz, "
                  << device->getCurrentBufferSizeSamples() << "-frame buffer" << std::endl;
        check (latency > 0, "round-trip latency is reported");

        torq::AudioBuffer<float> silence (2, (int) (rate * 3.0));
        silence.clear();
        engine.document.reset (AudioEdits::fromBuffer (std::move (silence)), rate, {}, 24);
        engine.getPlayer().resetSource();

        auto& recorder = engine.getRecorder();
        check (recorder.start(), "recorder starts on the live device");
        engine.getPlayer().play (0, -1);
        const auto startMs = torq::Time::getMillisecondCounterHiRes();
        runUntil ([] { return false; }, 1000);
        const auto elapsed = (torq::Time::getMillisecondCounterHiRes() - startMs) / 1000.0;
        const auto take = recorder.stop();
        engine.getPlayer().pause();

        const auto expected = elapsed * rate;
        std::cout << "      recorded " << take.clip.getNumFrames() << " frames in " << elapsed << " s, anchor "
                  << take.anchorRecorded << " -> " << take.anchorPlayed << std::endl;
        check (take.droppedFrames == 0 && std::abs ((double) take.clip.getNumFrames() - expected) < rate * 0.1,
               "live take has the expected length with nothing dropped");
        check (take.anchorPlayed >= 0 && (double) take.anchorPlayed < rate * 0.2, "live take is anchored to playback");

        engine.setInput (0, 0);
        check (! engine.getRecorder().isInputActive()
                   && engine.deviceManager.getCurrentAudioDevice()->getActiveInputChannels().isZero(),
               "inputs turn off again");
    }

    /** The plug-ins to add, as the rack and the tracks offer them: a submenu a format, then a maker. */
    void testPluginMenu (const torq::Array<torq::PluginDescription>& found)
    {
        torq::Array<torq::PluginDescription> types;

        for (auto& d : found)
            if (! d.isInstrument)
                types.add (d);

        torq::PopupMenu menu;
        PluginMenu::add (menu, types);
        torq::StringArray formats;
        std::vector<int> seen ((size_t) types.size(), 0);
        auto placed = true, sorted = true;
        int maxId = 0;

        for (torq::PopupMenu::MenuItemIterator top (menu); top.next();)
        {
            const auto& format = top.getItem();
            formats.add (format.text);
            torq::String lastMaker;
            torq::String lastFlatName;

            if (format.subMenu == nullptr)
            {
                placed = false;
                continue;
            }

            auto visitPluginItem = [&] (const torq::PopupMenu::Item& item, const torq::String& expectedMaker, torq::String& lastName)
            {
                const auto index = PluginMenu::chosen (types, item.itemID);

                if (index < 0)
                {
                    placed = false;
                    return;
                }

                const auto& d = types.getReference (index);
                seen[(size_t) index]++;
                maxId = torq::jmax (maxId, item.itemID);
                const auto actualMaker = d.manufacturerName.trim().isEmpty() ? torq::String ("Unknown maker") : d.manufacturerName.trim();
                placed = placed && d.name == item.text && PluginMenu::formatTitle (d.pluginFormatName) == format.text
                         && actualMaker.equalsIgnoreCase (expectedMaker);
                sorted = sorted && lastName.compareIgnoreCase (item.text) <= 0;
                lastName = item.text;
            };

            for (torq::PopupMenu::MenuItemIterator makers (*format.subMenu); makers.next();)
            {
                const auto& maker = makers.getItem();

                if (maker.subMenu == nullptr)
                {
                    // Flattened single-maker format (e.g. built-in Torqwave effects directly under "Torqwave").
                    visitPluginItem (maker, format.text, lastFlatName);
                    continue;
                }

                sorted = sorted && lastMaker.compareIgnoreCase (maker.text) < 0;
                lastMaker = maker.text;
                torq::String lastName;

                for (torq::PopupMenu::MenuItemIterator items (*maker.subMenu); items.next();)
                    visitPluginItem (items.getItem(), maker.text, lastName);
            }
        }

        const auto once = std::all_of (seen.begin(), seen.end(), [] (int n) { return n == 1; });
        const auto auFirst = ! formats.contains ("Audio Units") || formats[0] == "Audio Units";
        const auto vst3Next = ! formats.contains ("VST3") || formats.indexOf ("VST3") == (formats.contains ("Audio Units") ? 1 : 0);
        check (! types.isEmpty() && once && placed && sorted && auFirst && vst3Next && maxId < 1000000 && PluginMenu::chosen (types, 0) == -1
                   && PluginMenu::chosen (types, types.size() + 1) == -1,
               "plug-in menu: " + torq::String (types.size()) + " effects under " + formats.joinIntoString (", ")
                   + ", each once, under its maker, sorted; its ids stay below the track menu's slot actions");

        // Built-in Torqwave format has only maker "Torqwave": it must list effects directly under
        // "Torqwave" without a redundant "Torqwave > Torqwave" nested submenu.
        {
            torq::Array<torq::PluginDescription> builtIns;
            torq::PluginDescription d1, d2;
            d1.name = "Reverb";
            d1.pluginFormatName = "Torqwave";
            d1.manufacturerName = "Torqwave";
            d2.name = "Compressor";
            d2.pluginFormatName = "Torqwave";
            d2.manufacturerName = "Torqwave";
            builtIns.add (d1);
            builtIns.add (d2);

            torq::PopupMenu m;
            PluginMenu::add (m, builtIns);
            torq::StringArray flatNames;
            bool hasRedundantSubmenu = false;
            for (torq::PopupMenu::MenuItemIterator top (m); top.next();)
                if (top.getItem().text == "Torqwave" && top.getItem().subMenu != nullptr)
                    for (torq::PopupMenu::MenuItemIterator sub (*top.getItem().subMenu); sub.next();)
                    {
                        if (sub.getItem().subMenu != nullptr)
                            hasRedundantSubmenu = true;
                        flatNames.add (sub.getItem().text);
                    }

            check (! hasRedundantSubmenu && flatNames == torq::StringArray { "Compressor", "Reverb" },
                   "plug-in menu: Torqwave built-ins list directly under Torqwave without a redundant Torqwave > Torqwave submenu");
        }
    }

    void testRack (AudioEngine& engine, const torq::Array<torq::PluginDescription>& found)
    {
        int added = 0;

        // Apple's own effects first: third-party plug-ins may stop for a licence or activation
        // alert, which blocks an unattended run (and puts a dialog on the user's screen).
        torq::Array<torq::PluginDescription> candidates;

        for (auto& d : found)
            if (d.manufacturerName == "Apple" && ! d.isInstrument)
                candidates.add (d);

        if (candidates.isEmpty())
            candidates = found;

        for (auto& d : candidates)
        {
            if (added == 3)
                break;

            bool finished = false;
            torq::String error;
            engine.addPlugin (d, [&] (const torq::String& e) { error = e; finished = true; });
            runUntil ([&] { return finished; }, 30000);
            std::cout << "      add " << d.pluginFormatName << " " << d.name << ": " << (error.isEmpty() ? torq::String ("ok") : error) << std::endl;
            added += error.isEmpty() ? 1 : 0;
        }

        check (engine.getNumRackSlots() == added && added > 0, "plug-ins load into the rack (" + torq::String (added) + ")");

        if (added == 0)
            return;

        {
            // The device manager also announces device-list changes, which some plug-ins set off many
            // times a second; they must neither reach the engine's listeners nor rebuild the rack's
            // rows (a row replaced under the mouse loses its click).
            struct Counter final : public torq::ChangeListener
            {
                void changeListenerCallback (torq::ChangeBroadcaster*) override  { ++count; }
                int count = 0;
            } counter;

            RackView view (engine);
            view.setSize (400, 300);
            torq::Component* rowParent = &view;
            for (auto* c : view.getChildren())
                if (auto* vp = dynamic_cast<torq::Viewport*> (c); vp != nullptr && vp->getViewedComponent() != nullptr)
                    rowParent = vp->getViewedComponent();

            torq::Array<torq::Component*> before;

            for (auto* c : rowParent->getChildren())
                before.add (c);

            engine.addChangeListener (&counter);

            for (int i = 0; i < 20; ++i)
                engine.deviceManager.sendSynchronousChangeMessage();

            torq::MessageManager::getInstance()->runDispatchLoopUntil (100);
            const auto quietEngine = counter.count == 0;
            engine.sendChangeMessage();
            runUntil ([&] { return counter.count > 0; }, 1000);

            torq::Array<torq::Component*> after;

            for (auto* c : rowParent->getChildren())
                after.add (c);

            const torq::Component::SafePointer<torq::Component> row (before.getLast());   // a row is gone once rebuilt
            engine.setRackSlotBypassed (0, true);
            runUntil ([&] { return counter.count > 1; }, 1000);
            const auto rebuilt = row == nullptr;
            engine.setRackSlotBypassed (0, false);
            runUntil ([&] { return counter.count > 2; }, 1000);
            engine.removeChangeListener (&counter);

            check (quietEngine && after == before && rebuilt,
                   "rack: device-list announcements pass the engine by, an engine change that leaves the rack alone keeps its rows, "
                   "and turning a slot off rebuilds them");
        }

        // Change a parameter and bypass so restore can be told apart from defaults.
        auto* first = engine.getRackPlugin (0);
        torq::AudioProcessorParameter* param = nullptr;

        // A continuous one: a switch or a choice would snap the value set below to another.
        for (auto* p : first->getParameters())
            if (p->isAutomatable() && ! p->isBoolean() && ! p->isDiscrete())
            {
                param = p;
                break;
            }

        float setValue = -1.0f;
        torq::String paramName;   // the plug-in is destroyed by clearRack(), so keep the name, not the pointer

        if (param != nullptr)
        {
            setValue = param->getValue() < 0.5f ? 0.8f : 0.2f;
            param->setValueNotifyingHost (setValue);
            paramName = param->getName (64);
        }

        engine.setRackSlotBypassed (0, true);

        if (added > 1)
            engine.moveRackSlot (1, 0);   // order becomes [second, first]

        const auto expectedFirstName = engine.getRackPlugin (0)->getName();
        auto xml = engine.createRackXml();

        engine.clearRack();
        check (engine.getNumRackSlots() == 0, "rack clears");

        bool finished = false;
        torq::String errors;
        engine.loadRackXml (*xml, [&] (const torq::String& e) { errors = e; finished = true; });
        runUntil ([&] { return finished; }, 60000);

        check (finished && errors.isEmpty() && engine.getNumRackSlots() == added, "rack restores from XML");
        check (engine.getRackPlugin (0)->getName() == expectedFirstName, "rack order survives save/load");

        const auto restoredIndex = added > 1 ? 1 : 0;
        check (engine.isRackSlotBypassed (restoredIndex), "bypass survives save/load");

        if (paramName.isNotEmpty())
        {
            for (auto* p : engine.getRackPlugin (restoredIndex)->getParameters())
            {
                if (p->getName (64) == paramName)
                {
                    check (std::abs (p->getValue() - setValue) < 0.01f,
                           "parameter '" + p->getName (64) + "' survives save/load (" + torq::String (p->getValue(), 3) + ")");
                    break;
                }
            }
        }

        engine.clearRack();

        // The same plug-in on a session track, saved and loaded back.
        SessionState s;
        s.sampleRate = 48000.0;
        const auto trackId = s.addTrack().id;
        engine.session.reset (s, {});

        finished = false;
        engine.addTrackPlugin (trackId, candidates[0], [&] (const torq::String& e) { errors = e; finished = true; });
        runUntil ([&] { return finished; }, 30000);
        check (finished && errors.isEmpty() && engine.getTrackEffects().getNumSlots (trackId) == 1 && engine.session.isDirty(),
               "a real plug-in loads onto a session track");

        engine.setTrackPluginBypassed (trackId, 0, true);
        std::map<torq::uint32, std::shared_ptr<torq::XmlElement>> saved;
        saved[trackId] = engine.getTrackEffects().createXml (trackId);
        engine.clearTrackEffects();

        finished = false;
        engine.loadTrackEffects (saved, [&] (const torq::String& e) { errors = e; finished = true; });
        runUntil ([&] { return finished; }, 30000);
        check (finished && errors.isEmpty() && engine.getTrackEffects().getNumSlots (trackId) == 1
                   && engine.getTrackEffects().isBypassed (trackId, 0),
               "track effects restore with their bypass");
        engine.clearTrackEffects();
    }
}

/** Every factory and Complex patch, the synth's reference renders, every preset and the fixture sessions,
    rendered and compared with what 0.22.0's engine made of them (Tests/Fixtures/SynthIdentity), sample for
    sample: a change to the synth that adds to it (a parameter, a source, a destination) must leave all of
    them as they were. Optimised builds only (the fixtures are an optimised build's; a debug build rounds
    differently). With record, writes the fixtures, only where none are. */
static int runSynthIdentity (bool record)
{
   #if ! defined (__OPTIMIZE__)
    std::cout << "FAILED  synth identity: run it on an optimised build (the fixtures are one's)" << std::endl;
    return 1;
   #endif

    const auto fixtures = torq::File::getCurrentWorkingDirectory().getChildFile ("Tests/Fixtures/SynthIdentity");
    const auto work = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("torqwave-identity-" + torq::String (torq::Random().nextInt64()));
    work.createDirectory();
    std::map<torq::String, torq::StringArray> now;

    // The patches.
    writePatchHashes (work.getChildFile ("patches.txt"));
    now["patches"] = torq::StringArray::fromLines (work.getChildFile ("patches.txt").loadFileAsString().trim());

    // The reference renders, the synth's states loaded from the fixtures' copies.
    const auto states = work.getChildFile ("reference");
    states.createDirectory();
    for (const auto& f : torq::RangedDirectoryIterator (fixtures.getChildFile ("states"), false, "*.bin"))
        f.getFile().copyFileTo (states.getChildFile (f.getFile().getFileName()));
    writeSynthReference (states);
    now["reference"] = torq::StringArray::fromLines (states.getChildFile ("hashes.txt").loadFileAsString().trim());

    // The presets, each a float WAV.
    const auto clips = work.getChildFile ("presets");
    writeSequenceClips (torq::File::getCurrentWorkingDirectory().getChildFile ("Data/Presets"), clips, true);
    {
        torq::StringArray lines;
        for (const auto& f : torq::RangedDirectoryIterator (clips, false, "*.wav"))
        {
            torq::MemoryBlock bytes;
            f.getFile().loadFileAsData (bytes);
            torq::uint64 hash = 1469598103934665603ull;   // FNV-1a over the file
            for (size_t i = 0; i < bytes.getSize(); ++i)
                hash = (hash ^ (torq::uint8) bytes[i]) * 1099511628211ull;
            lines.add (f.getFile().getFileName() + "|" + torq::String::toHexString ((torq::int64) hash));
        }
        lines.sort (false);
        now["presets"] = lines;
    }

    // The sessions.
    {
        AudioEngine engine;
        const auto out = work.getChildFile ("sessions");
        if (! writeSessionReference (engine, out, false))
        {
            work.deleteRecursively();
            return 1;
        }
        now["sessions"] = torq::StringArray::fromLines (out.getChildFile ("hashes.txt").loadFileAsString().trim());
    }

    // A state file written as the reference ran is one the fixtures were missing.
    torq::StringArray newStates;
    for (const auto& f : torq::RangedDirectoryIterator (states, false, "*.bin"))
        if (! fixtures.getChildFile ("states").getChildFile (f.getFile().getFileName()).existsAsFile())
            newStates.add (f.getFile().getFileName());

    int failures = 0;

    if (record)
    {
        for (auto& [name, lines] : now)
            if (fixtures.getChildFile (name + ".txt").existsAsFile())
            {
                std::cout << "FAILED  synth identity: " << name << ".txt is there already; fixtures are never written afresh" << std::endl;
                work.deleteRecursively();
                return 1;
            }

        fixtures.getChildFile ("states").createDirectory();
        for (auto& s : newStates)
            states.getChildFile (s).copyFileTo (fixtures.getChildFile ("states").getChildFile (s));
        for (auto& [name, lines] : now)
            fixtures.getChildFile (name + ".txt").replaceWithText (lines.joinIntoString ("\n") + "\n");

        std::cout << "wrote the synth identity fixtures" << std::endl;
    }
    else
    {
        if (! newStates.isEmpty())
        {
            std::cout << "FAILED  synth identity: state fixtures missing (" << newStates.joinIntoString (", ") << ")" << std::endl;
            ++failures;
        }

        for (auto& [name, lines] : now)
        {
            // Every line the fixture has, the same now; lines it doesn't have (patches added since) pass by.
            std::map<torq::String, torq::String> byKey;
            for (auto& l : lines)
                byKey[l.upToLastOccurrenceOf ("|", false, false)] = l;

            const auto was = torq::StringArray::fromLines (fixtures.getChildFile (name + ".txt").loadFileAsString().trim());
            torq::StringArray changed;

            for (auto& l : was)
                if (l.isNotEmpty() && byKey[l.upToLastOccurrenceOf ("|", false, false)] != l)
                    changed.add (l.upToLastOccurrenceOf ("|", false, false));

            const auto ok = was.size() > 0 && changed.isEmpty();
            failures += ok ? 0 : 1;
            std::cout << (ok ? "PASS    " : "FAILED  ") << "synth identity: all " << was.size() << " " << name << " render as 0.22.0's engine rendered them, sample for sample"
                      << (changed.isEmpty() ? torq::String() : " (not: " + changed.joinIntoString (", ").substring (0, 2000) + ")") << std::endl;
        }
    }

    work.deleteRecursively();
    return failures == 0 ? 0 : 1;
}

int main (int argc, char* argv[])
{
    // The live input test opens the interface's inputs. macOS asks for microphone access for
    // every new build of this binary and blocks until someone answers, so it runs only on request.
    //   --live-input            also record from the interface
    //   --app <executable>      use this copy of the app as the scan worker
    //   --plugin-sweep <report> only scan every plug-in on this machine and write what works
    //   --library <folder>      only scan this folder of sounds into a new Sound Library index, and time it
    //   --write-check <folder>  only write categories and tags into copies of WAV files from this folder, and check them
    //   --theme-sweep <folder>  only draw a page of the main panels in each theme into this folder, as <theme>.png
    //   --synth-window <folder> only save pictures of the synth's window (a patch, the level envelopes, a Sampled table)
    //   --patch-levels          only print each factory patch's level (name|category|dB of a held chord's peak)
    //   --patch-hashes <file>   only write a hash of each factory patch's render, to compare two builds sample for sample
    //   --synth-reference <folder> only write hashes of the synth's other reference renders (warps, Sampled tables, states) there
    //   --complex               only the Complex patches' tests (also part of --synth)
    //   --synth-events          only the synth's tests of notes struck again, legato slides and CC 74 sweeping a comb (also part of --synth)
    //   --synth-identity        only render every factory and Complex patch, the reference renders, every preset and the
    //                           fixture sessions and compare them with 0.22.0's (Tests/Fixtures/SynthIdentity), sample for sample;
    //                           optimised builds; --record writes the fixtures, only where none are
    //   --session-reference <folder> only write hashes of the sessions in Tests/Fixtures/SynthSessions (the synth on their tracks)
    //                           there; --write-session-fixtures writes the fixtures first, only where none is
    //   --patch-values <file>   only write every factory and Complex patch's settings as JSON lines (Scripts/patch_sweep.py)
    //   --complex-clips <folder> only write clips of the Complex patches, alone and over a kick and hats at 132 BPM
    //   --sound-demos <folder>  only write the Sounds pages' demos (the built-in instruments' patches, presets and kits, and
    //                           the Sequence Library's factory kits and sequences) as MP3s with index.json; --only synth,kits for some
    //   --sequence-clips <folder> --into <folder>  only render each .tqseq in the first folder (and those under it) to a WAV in the
    //                           second, to hear presets by; --exact writes 32-bit float, to compare two builds sample for sample
    //   --quality-demos <folder> only write the Quality page's before-and-after clips, their spectrograms and facts.json; --also clicks,clipping for two more
    //   --console-window <folder> only save pictures of the synth's window showing the Trace view
    //   --console               only the signal console's tests (Trace: the nodes within reach of a patch)
    //   --instruments           only the tests of the built-in instruments and their controls
    //   --patch-settings        only print the synth's factory patches with their settings' hashes (Scripts/patch_settings.txt)
    //   --patch-measure <file>  only measure the synth's factory patches (or those in --patches <file>) into this file,
    //                           for Scripts/make_patch_bank.py; --part k/n measures every nth, --wav <folder> writes each note
    //   --ai                    only the AI assistance tests (a mock server; no network)
    //   --metronome             only the tests of the click, the tempo map, loop playback and snapping
    //   --maximizer             only the Maximizer's tests
    //   --clicks                only Click and Pop Repair's tests
    //   --restoration           only the tests of hum removal and Repair Clipping
    //   --tempo                 only the tests of audio that follows the tempo
    //   --sequences             only the tests of sequences and the Sequence Library
    //   --sounddesign           only the tests of sound design in the session (edit in place, clip effects, layering)
    //   --picture               only the tests of working to picture
    //   --stress                only the stress test: how many tracks the mix keeps up with (minutes; not in the suite)
    //   --small                 only the tests of mixer scenes, channel strips and hardware inserts
    //   --ai-eval <url> <model> only run the AI evaluation sentences against that server (key: TORQWAVE_AI_KEY);
    //   --decrypt-real [files]  only Decrypt on recordings not from the synth: the files, some system sounds, wet patches
    //   --decrypt-chords [files]  only what Decrypt's chord finder makes of the files, of factory patches playing notes and chords, and of noise
    //   --decrypt-variety [files] [quick]  only how different from each other the patches Decrypt shows are, and its chain's links
    //   --decrypt-repeatable    only the check that a search shows the same patches on 2 threads and on 5
    //   --decrypt-window        only Decrypt's window checks
    //   --decrypt-model         only the check that a slow or hung model never makes Decrypt's page wait or go silent
    //   --decrypt-heard         only the check that a second sound given to Decrypt is heard, the synth's audio running
    //   --decrypt-pictures <folder>  only save pictures of the synth's window on Decrypt, and print each chain
    //   --decrypt-measure       only Decrypt's two sets of ten, in 16 rounds and until settled, with times (minutes)
    //   --decrypt-eval <url> <model>  only Decrypt's ten clips, alone and helped by the model at that server
    //                           add --ai-eval-set unseen (or all) for the requests it was never tuned on, session, sequence, library, decrypt or followup (requests that follow a conversation)
    torq::StringArray args;

    for (int i = 1; i < argc; ++i)
        args.add (argv[i]);

    const auto liveInput = args.contains ("--live-input");
    const auto valueOf = [&] (const char* flag) { const auto i = args.indexOf (flag); return i >= 0 ? args[i + 1] : torq::String(); };

    if (const auto app = valueOf ("--app"); app.isNotEmpty())
        TestUtils::appExecutable = torq::File::getCurrentWorkingDirectory().getChildFile (app);

    torq::ScopedTorqInitialiser_GUI juceInit;

    // The patch tool reads and writes only what it is given: it runs before anything shared is touched.
    if (int result = 0; runPatchTool (args, result))
        return result;

    torq::Array<torq::PluginDescription> found;

    // The factory presets stay out of the tests' libraries (and out of this Mac's own copy) unless a test unpacks them.
    const auto factoryPresets = torq::File::getSpecialLocation (torq::File::tempDirectory).getChildFile ("TorqwaveTestFactoryPresets").getChildFile ("set");
    factoryPresets.getParentDirectory().deleteRecursively();
    SequenceLibrary::setFactoryFolder (factoryPresets);
    SequenceLibrary::setSearchesFile (factoryPresets.getSiblingFile ("Sequence Searches.xml"));

    // The sampler's factory samples too: unpacked into a folder of this run's own, taken away when it ends.
    struct FactorySamples
    {
        FactorySamples()
        {
            Sampler::unpackFactorySamples (folder);
            Sampler::setFactoryFolder (folder);
        }

        ~FactorySamples()       { folder.deleteRecursively(); }

        torq::File folder = torq::File::createTempFile ("factorysamples");
    } factorySamples;

    if (args.contains ("--decrypt-repeatable"))
    {
        runDecryptRepeatableTest();
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto i = args.indexOf ("--decrypt-variety"); i >= 0)
    {
        torq::StringArray files;

        for (int f = i + 1; f < args.size() && ! args[f].startsWith ("--"); ++f)
            files.add (args[f]);

        return runDecryptVariety (files);
    }

    if (const auto i = args.indexOf ("--decrypt-chords"); i >= 0)
    {
        torq::StringArray files;

        for (int f = i + 1; f < args.size() && ! args[f].startsWith ("--"); ++f)
            files.add (args[f]);

        return runDecryptChords (files);
    }

    if (const auto i = args.indexOf ("--decrypt-real"); i >= 0)
    {
        torq::StringArray files;

        for (int f = i + 1; f < args.size() && ! args[f].startsWith ("--"); ++f)
            files.add (args[f]);

        return runDecryptReal (files);
    }

    if (const auto i = args.indexOf ("--decrypt-file"); i >= 0)
        return runDecryptFile (args[i + 1]);

    if (args.contains ("--decrypt-measure"))
        return runDecryptMeasure();

    if (const auto i = args.indexOf ("--decrypt-eval"); i >= 0)
        return runDecryptEval (args[i + 1], args[i + 2], torq::SystemStats::getEnvironmentVariable ("TORQWAVE_AI_KEY", {}));

    if (const auto i = args.indexOf ("--ai-eval"); i >= 0)
        return runAiEval (args[i + 1], args[i + 2], torq::SystemStats::getEnvironmentVariable ("TORQWAVE_AI_KEY", {}), valueOf ("--ai-eval-set")) == 0 ? 0 : 1;

    if (args.contains ("--gui-interaction"))
    {
        {
            AudioEngine engine;
            runDesktopGuiInteractionTests (engine);
        }
        tq::shutdownVst3Modules();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--crossfades"))
    {
        AudioEngine engine;
        runCrossfadeTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--drums-demo"); folder.isNotEmpty())
    {
        saveDrumMachineDemos (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--drums-sounds"); folder.isNotEmpty())
    {
        saveDrumMachineSounds (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--drums-window"); folder.isNotEmpty())
    {
        saveDrumMachineWindow (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--drums-guide"); folder.isNotEmpty())
    {
        saveDrumGuidePictures (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--sequencer-guide"); folder.isNotEmpty())
    {
        AudioEngine engine;
        saveSequencerGuidePicture (engine, torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--drums-sources"); folder.isNotEmpty())
    {
        saveDrumSourceClips (torq::File (folder));
        return 0;
    }

    if (args.contains ("--drums") || args.contains ("--drums-levels"))
    {
        AudioEngine engine;
        runDrumMachineTests (engine, args.contains ("--drums-levels"));
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto list = valueOf ("--battery-kit-files"); list.isNotEmpty())
    {
        torq::StringArray files;
        files.addLines (torq::File::getCurrentWorkingDirectory().getChildFile (list).loadFileAsString());
        files.removeEmptyStrings();
        return runBatteryKitFiles (files);
    }

    if (args.contains ("--battery-kit"))
    {
        runBatteryKitTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto list = valueOf ("--maschine-kit-files"); list.isNotEmpty())
    {
        torq::StringArray files;
        files.addLines (torq::File::getCurrentWorkingDirectory().getChildFile (list).loadFileAsString());
        files.removeEmptyStrings();
        return runMaschineKitFiles (files);
    }

    if (args.contains ("--maschine-kit"))
    {
        runMaschineKitTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto list = valueOf ("--massivex-files"); list.isNotEmpty())
    {
        torq::StringArray files;
        files.addLines (torq::File (list).loadFileAsString());
        files.removeEmptyStrings();
        return runMassiveXFiles (files);
    }

    if (const auto list = valueOf ("--massivex-compare"); list.isNotEmpty())
    {
        torq::StringArray files;
        const torq::File lf (list);
        if (lf.hasFileExtension (".nksf"))
            files.add (lf.getFullPathName());
        else
            files.addLines (lf.loadFileAsString());
        files.removeEmptyStrings();
        const auto outDir = valueOf ("--out");
        return runMassiveXCompare (files, outDir.isNotEmpty() ? torq::File (outDir) : torq::File::getCurrentWorkingDirectory().getChildFile ("tmp/mx-ab"));
    }

    if (args.contains ("--024"))
    {
        runMaschineKitTests();
        runRelease024Tests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--024-pictures"); folder.isNotEmpty())
    {
        saveRelease024Pictures (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--025-pictures"); folder.isNotEmpty())
    {
        AudioEngine engine;
        saveRelease025Pictures (engine, torq::File (folder));
        return 0;
    }

    if (args.contains ("--sequences"))
    {
        AudioEngine engine;
        runSequenceTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--video"))
    {
        runVideoTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--decrypt-pictures"); folder.isNotEmpty())
    {
        saveDecryptWindow (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--console-window"); folder.isNotEmpty())
    {
        saveSignalConsoleWindow (torq::File (folder));
        return 0;
    }

    if (args.contains ("--decrypt-model"))
    {
        runDecryptModelTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--decrypt-heard"))
    {
        runDecryptHeardTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--decrypt-window"))
    {
        runDecryptWindowTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--decrypt"))
    {
        runDecryptTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--console"))
    {
        runSignalConsoleTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--synth-window"); folder.isNotEmpty())
    {
        saveSynthWindow (torq::File (folder));
        return 0;
    }

    if (args.contains ("--patch-levels"))
    {
        printPatchLevels();
        return 0;
    }

    if (const auto file = valueOf ("--patch-hashes"); file.isNotEmpty())
    {
        writePatchHashes (torq::File (file));
        return 0;
    }

    if (const auto folder = valueOf ("--synth-reference"); folder.isNotEmpty())
    {
        writeSynthReference (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        return 0;
    }

    if (args.contains ("--synth-identity"))
        return runSynthIdentity (args.contains ("--record"));

    if (const auto folder = valueOf ("--session-reference"); folder.isNotEmpty())
    {
        AudioEngine engine;
        return writeSessionReference (engine, torq::File::getCurrentWorkingDirectory().getChildFile (folder), args.contains ("--write-session-fixtures")) ? 0 : 1;
    }

    if (const auto file = valueOf ("--patch-values"); file.isNotEmpty())
    {
        writePatchValues (torq::File::getCurrentWorkingDirectory().getChildFile (file));
        return 0;
    }

    if (const auto folder = valueOf ("--complex-clips"); folder.isNotEmpty())
    {
        writeComplexClips (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--sound-demos"); folder.isNotEmpty())
    {
        writeSoundDemos (torq::File::getCurrentWorkingDirectory().getChildFile (folder), torq::StringArray::fromTokens (valueOf ("--only"), ",", ""));
        return 0;
    }

    if (const auto folder = valueOf ("--sequence-clips"); folder.isNotEmpty())
    {
        writeSequenceClips (torq::File::getCurrentWorkingDirectory().getChildFile (folder), torq::File::getCurrentWorkingDirectory().getChildFile (valueOf ("--into")), args.contains ("--exact"));
        return 0;
    }

    if (const auto folder = valueOf ("--quality-demos"); folder.isNotEmpty())
    {
        writeQualityDemos (torq::File::getCurrentWorkingDirectory().getChildFile (folder), torq::StringArray::fromTokens (valueOf ("--also"), ",", ""));
        return 0;
    }

    if (const auto folder = valueOf ("--swarm-window"); folder.isNotEmpty())
    {
        saveSwarmGuitarWindow (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--pattern-window"); folder.isNotEmpty())
    {
        AudioEngine snapEngine;
        savePatternEditorSnapshots (snapEngine, torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--sampler-window"); folder.isNotEmpty())
    {
        saveSamplerWindow (torq::File (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--sampler-folder"); folder.isNotEmpty())
        return trySamplerFolder (torq::File (folder));

    if (const auto folder = valueOf ("--sampler-content"); folder.isNotEmpty())
    {
        writeSamplerContent (torq::File (folder));
        return 0;
    }

    if (args.contains ("--voice-names"))
    {
        // The factory patches and kits a sequence preset's voice can name, for Scripts/make_presets.py.
        for (auto& patch : WaveSynth::factoryPatches())
            std::cout << "patch|" << patch.category << "|" << patch.name << std::endl;

        for (auto& kit : DrumMachine::kits())
            std::cout << "kit|" << kit.name << "|" << kit.description << std::endl;

        return 0;
    }

    if (args.contains ("--drumgrid"))
    {
        AudioEngine engine;
        runDrumGridTests (engine.formatManager);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--synth-events"))
    {
        runSynthEventTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--complex"))
    {
        runComplexPatchTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--synth"))
    {
        AudioEngine engine;
        runWaveSynthTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--swarm"))
    {
        AudioEngine engine;
        runSwarmGuitarTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--patterns"))
    {
        AudioEngine engine;
        runPatternEditorTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--vst2"))
    {
        AudioEngine engine;
        runVst2HostTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--sampler"))
    {
        AudioEngine engine;
        runSamplerTests (engine);
        runSamplerTrackTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--keys"))
    {
        runInstrumentKeysTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--effect-previews"))
    {
        AudioEngine engine;
        runEffectPreviewTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--stress"))
    {
        AudioEngine engine;
        runStressTests (engine);
        return 0;
    }

    if (args.contains ("--restoration"))
    {
        runRestorationTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--clicks"))
    {
        runClickTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--metronome"))
    {
        AudioEngine engine;
        runMetronomeTests (engine.formatManager);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--maximizer"))
    {
        runMaximizerTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--tempo"))
    {
        runTempoFollowTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--sounddesign"))
    {
        AudioEngine engine;
        runSoundDesignTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--resume-demo-unsaved"); folder.isNotEmpty())
    {
        const auto made = makeResumeDemo (torq::File::getCurrentWorkingDirectory().getChildFile (folder), true);
        std::cout << (made ? "Made " : "Could not make ") << folder << std::endl;
        return made ? 0 : 1;
    }

    if (const auto folder = valueOf ("--resume-demo"); folder.isNotEmpty())
    {
        const auto made = makeResumeDemo (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        std::cout << (made ? "Made " : "Could not make ") << folder << std::endl;
        return made ? 0 : 1;
    }

    if (args.contains ("--resume"))
    {
        runResumeTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--picture"))
    {
        AudioEngine engine;
        runPictureTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--small"))
    {
        AudioEngine engine;
        runSmallPiecesTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--instruments"))
    {
        AudioEngine engine;
        runSoundControlsTests();
        runInstrumentTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--flp"))
    {
        AudioEngine engine;
        runFlpImportTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--dawproject"))
    {
        AudioEngine engine;
        runDawProjectTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--023"))
    {
        runRelease023Tests();
        runMaschineKitTests();
        runRelease024Tests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--ai"))
    {
        runAiTests();
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--adm-compliance"))
    {
        AudioEngine engine;
        runAdmComplianceTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--spatial-adm"))
    {
        AudioEngine engine;
        runSpatialAdmTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--spatial-baseline"))
    {
        AudioEngine engine;
        runSpatialBaselineTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (args.contains ("--render-compliance"))
    {
        AudioEngine engine;
        runSpatialRenderComplianceTests (engine);
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    // A page per theme, to look at: the editor with a lasso in hand, its strip, a session, the
    // statistics, the tonal balance and the marker list. Anything a component leaves unpainted
    // shows red.
    if (const auto dir = valueOf ("--theme-sweep"); dir.isNotEmpty())
    {
        Theme::LookAndFeel look;
        torq::LookAndFeel::setDefaultLookAndFeel (&look);
        const torq::File folder (dir);
        folder.createDirectory();
        const double rate = 48000.0;

        for (const auto& name : Theme::themeNames())
        {
            Theme::apply (Theme::make (name, "Blue"));
            AudioEngine engine;
            torq::AudioBuffer<float> buf (2, (int) (2 * rate));
            torq::Random rnd (1);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < buf.getNumSamples(); ++i)
                    buf.setSample (ch, i, (float) (0.4 * std::sin (torq::MathConstants<double>::twoPi * 220.0 * i / rate) * (0.5 + 0.5 * std::sin (torq::MathConstants<double>::twoPi * 0.7 * i / rate))
                                                   + 0.05 * (rnd.nextFloat() * 2.0f - 1.0f)));

            engine.document.reset (AudioEdits::fromBuffer (torq::AudioBuffer<float> (buf)), rate, {}, 24, Markers { { 12000, 0, "Intro" }, { 48000, 30000, "Verse" } });
            WaveformView view (engine);
            view.setBounds (0, 0, 900, 420);
            view.setDisplay (WaveformView::Display::both);
            view.zoomToFit();
            view.setSelection ({ 30000, 60000 });
            torq::ApplicationCommandManager commands;
            EditorBar bar (commands, view, engine.document, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 });
            bar.setBounds (0, 0, 900, EditorBar::height);
            view.setSpectralTool (WaveformView::SpectralTool::lasso);

            Statistics::Panel stats;
            stats.setBounds (0, 0, 450, 420);
            auto snapshot = engine.document.getSnapshot();
            stats.readSource = [snapshot, rate] { return std::optional<Statistics::Panel::Source> (Statistics::Panel::Source { snapshot, 0, 96000, rate }); };
            stats.formatTime = [rate] (torq::int64 f) { return TimeFormat::format (f, rate); };
            stats.scan();

            TonalBalance::Panel tonal;
            tonal.setBounds (0, 0, 450, 200);

            SessionState s;
            s.sampleRate = rate;
            s.addTrack(); s.addTrack(); s.addBus();
            s.tracks[0].name = "Voice"; s.tracks[1].name = "Music";
            s.markers = { { 12000, 0, "Intro" }, { 48000, 30000, "Verse" } };
            SessionEdits::addClip (s, 0, torq::File ("/takes/voice.wav"), AudioEdits::fromBuffer (torq::AudioBuffer<float> (buf)), 6000);
            SessionEdits::addClip (s, 1, torq::File ("/takes/music.wav"), AudioEdits::fromBuffer (torq::AudioBuffer<float> (buf)), 40000);
            engine.session.reset (s, {});
            MultitrackView multi (engine);
            multi.setBounds (0, 0, 900, 300);
            multi.zoomToRange ({ 0, 160000 });
            MarkerTable markers (engine.session, { {}, {}, {} });
            markers.setBounds (0, 0, 450, 160);
            TestUtils::runUntil ([&] { return ! stats.isScanning(); }, 5000);
            torq::MessageManager::getInstance()->runDispatchLoopUntil (200);

            torq::Image page (torq::Image::RGB, 1360, 1000, true);
            torq::Graphics g (page);
            g.fillAll (torq::Colours::red);
            g.drawImageAt (view.createComponentSnapshot (view.getLocalBounds()), 0, 0);
            g.drawImageAt (bar.createComponentSnapshot (bar.getLocalBounds()), 0, 424);
            g.drawImageAt (multi.createComponentSnapshot (multi.getLocalBounds()), 0, 452);
            g.drawImageAt (stats.createComponentSnapshot (stats.getLocalBounds()), 905, 0);
            g.drawImageAt (tonal.createComponentSnapshot (tonal.getLocalBounds()), 905, 424);
            g.drawImageAt (markers.createComponentSnapshot (markers.getLocalBounds()), 905, 628);

            EffectDialog::Options nrOpts;
            nrOpts.message = "Lowers whatever matches the captured noise print by up to the reduction. Raise the threshold if noise is left between sounds; lower it if quiet sounds are thinned.";
            nrOpts.fields = { { "reduction", "Reduction (dB)", 12.0, 1, {}, 0.0, 60.0, 0.5 },
                              { "threshold", "Threshold above the print (dB)", 3.0, 1, {}, -10.0, 20.0, 0.5 } };
            nrOpts.applyText = "Reduce";
            nrOpts.canPreview = true;
            nrOpts.drawPreview = [] (torq::Graphics& dg, torq::Rectangle<float> well, const EffectDialog::Values& v, bool bypassed)
            {
                const auto plot = well.reduced (8.0f, 6.0f);
                const auto red = (float) v.at ("reduction"), thr = (float) v.at ("threshold");
                torq::Path baseP, thrP, redP;
                for (int i = 0; i <= 64; ++i)
                {
                    const auto t = (float) i / 64.0f;
                    const auto x = plot.getX() + t * plot.getWidth();
                    const auto db = -52.0f + 10.0f * std::sin (t * 7.5f) + 8.0f * std::exp (-std::pow ((t - 0.35f) * 5.0f, 2.0f));
                    const auto yOf = [&] (float d) { return plot.getBottom() - torq::jlimit (0.0f, 1.0f, (d + 96.0f) / 96.0f) * plot.getHeight(); };
                    if (i == 0) { baseP.startNewSubPath (x, yOf (db)); thrP.startNewSubPath (x, yOf (db + thr)); redP.startNewSubPath (x, yOf (bypassed ? db : db - red)); }
                    else        { baseP.lineTo (x, yOf (db));          thrP.lineTo (x, yOf (db + thr));          redP.lineTo (x, yOf (bypassed ? db : db - red)); }
                }
                dg.setColour (Theme::dimText.withAlpha (0.55f));
                dg.strokePath (baseP, torq::PathStrokeType (1.1f));
                dg.setColour (Theme::warn.withAlpha (0.65f));
                dg.strokePath (thrP, torq::PathStrokeType (1.0f));
                SoundControls::drawGlowingCurve (dg, redP, bypassed ? Theme::dimText : Theme::accent, plot, true);
                dg.setFont (torq::Font (torq::FontOptions (torq::Font::getDefaultMonospacedFontName(), 10.0f, torq::Font::bold)));
                dg.setColour (Theme::dimText);
                dg.drawText ("NOISE PRINT  -" + torq::String (red, 1) + " dB", plot.toNearestInt(), torq::Justification::topLeft, false);
                dg.setColour (Theme::warn.withAlpha (0.88f));
                dg.drawText ("THR +" + torq::String (thr, 1) + " dB", plot.toNearestInt(), torq::Justification::topRight, false);
            };
            EffectDialog nrDialog (nrOpts);
            nrDialog.setPreviewOn (true, torq::dontSendNotification);
            const auto dialogImg = nrDialog.createComponentSnapshot (nrDialog.getLocalBounds());
            const auto dialogFile = folder.getChildFile ("Dialog-" + name.replaceCharacter (' ', '-') + ".png");
            dialogFile.deleteFile();
            {
                torq::FileOutputStream dout { dialogFile };
                torq::PNGImageFormat().writeImageToStream (dialogImg, dout);
            }

            g.setColour (torq::Colours::white);
            g.drawText (name, 0, 760, 400, 30, torq::Justification::centredLeft);
            const auto file = folder.getChildFile (name.replaceCharacter (' ', '-') + ".png");
            file.deleteFile();
            torq::FileOutputStream out { file };
            torq::PNGImageFormat().writeImageToStream (page, out);
        }

        torq::LookAndFeel::setDefaultLookAndFeel (nullptr);
        return 0;
    }

    if (const auto report = valueOf ("--plugin-sweep"); report.isNotEmpty())
    {
        AudioEngine engine;
        runPluginSweep (engine, torq::File::getCurrentWorkingDirectory().getChildFile (report));
        return 0;
    }

    if (const auto idx = args.indexOf ("--plugin-deep-one"); idx >= 0 && idx + 2 < args.size())
    {
        const auto presetPath = valueOf ("--preset");
        const auto presetFile = presetPath.isNotEmpty() ? torq::File (presetPath) : torq::File();
        return runDeepPluginOne (args[idx + 1], args[idx + 2], presetFile, args.contains ("--gui"));
    }

    if (const auto report = valueOf ("--plugin-deep-sweep"); report.isNotEmpty())
    {
        const auto selfExe = torq::File::getSpecialLocation (torq::File::currentExecutableFile);
        return runDeepPluginSweep (torq::File::getCurrentWorkingDirectory().getChildFile (report), selfExe) == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--write-check"); folder.isNotEmpty())
    {
        runWriteCheckOn (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    if (const auto folder = valueOf ("--023-demos"); folder.isNotEmpty())
    {
        renderRelease023Demos (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        return 0;
    }

    if (const auto folder = valueOf ("--library"); folder.isNotEmpty())
    {
        runSoundLibraryOn (torq::File::getCurrentWorkingDirectory().getChildFile (folder));
        std::cout << (TestUtils::failures == 0 ? "ALL PASSED" : torq::String (TestUtils::failures) + " FAILED") << std::endl;
        return TestUtils::failures == 0 ? 0 : 1;
    }

    int shardIndex = 0;   // 1-based when sharding, 0 when running all suites
    int shardTotal = 1;
    if (const auto shardArg = valueOf ("--shard"); shardArg.isNotEmpty())
    {
        const auto slash = shardArg.indexOfChar ('/');
        if (slash <= 0 || slash + 1 >= shardArg.length())
        {
            std::cerr << "Invalid --shard value (expected i/N, e.g. 1/4): " << shardArg << std::endl;
            return 2;
        }
        shardIndex = shardArg.substring (0, slash).getIntValue();
        shardTotal = shardArg.substring (slash + 1).getIntValue();
        if (shardIndex < 1 || shardTotal < 1 || shardIndex > shardTotal)
        {
            std::cerr << "Invalid --shard range (expected 1 <= i <= N): " << shardArg << std::endl;
            return 2;
        }
    }

    const auto suiteFilterArg = valueOf ("--suite");
    const bool listSuites = args.contains ("--list-suites");
    torq::StringArray suiteFilters;
    if (suiteFilterArg.isNotEmpty())
        suiteFilters.addTokens (suiteFilterArg, ",", "");

    std::cout << "Scan worker: " << TestUtils::appExecutable.getFullPathName() << std::endl;

    {
        AudioEngine engine;
        const bool headless = args.contains ("--headless");

        struct NamedSuite
        {
            const char* name;
            std::function<void()> fn;
        };

        std::vector<NamedSuite> suites;
        suites.reserve (128);
        suites.push_back ({ "Document", [&] { runDocumentTests (engine); } });
        suites.push_back ({ "Recorder", [] { runRecorderTests(); } });
        suites.push_back ({ "Marker", [&] { runMarkerTests (engine); } });
        suites.push_back ({ "Converter", [] { runConverterTests(); } });
        suites.push_back ({ "CommandAudit", [] { runCommandAuditTests(); } });
        suites.push_back ({ "Playhead", [] { runPlayheadTests(); } });
        suites.push_back ({ "Spectral", [] { runSpectralTests(); } });
        suites.push_back ({ "Loudness", [] { runLoudnessTests(); } });
        suites.push_back ({ "SoundLibrary", [] { runSoundLibraryTests(); } });
        suites.push_back ({ "Eq", [] { runEqTests(); } });
        suites.push_back ({ "GraphicEq", [] { runGraphicEqTests(); } });
        suites.push_back ({ "Multiband", [] { runMultibandTests(); } });
        suites.push_back ({ "DynamicEq", [] { runDynamicEqTests(); } });
        suites.push_back ({ "Exciter", [] { runExciterTests(); } });
        suites.push_back ({ "Maximizer", [] { runMaximizerTests(); } });
        suites.push_back ({ "TransientShaper", [] { runTransientShaperTests(); } });
        suites.push_back ({ "MatchEq", [] { runMatchEqTests(); } });
        suites.push_back ({ "TonalBalance", [] { runTonalBalanceTests(); } });
        suites.push_back ({ "Statistics", [] { runStatisticsTests(); } });
        suites.push_back ({ "ExtremeStretch", [] { runExtremeStretchTests(); } });
        suites.push_back ({ "TimeFormat", [] { runTimeFormatTests(); } });
        suites.push_back ({ "Dither", [] { runDitherTests(); } });
        suites.push_back ({ "DialogueIsolation", [] { runDialogueIsolationTests(); } });
        suites.push_back ({ "AdaptiveDenoise", [] { runAdaptiveDenoiseTests(); } });
        suites.push_back ({ "Plosive", [] { runPlosiveTests(); } });
        suites.push_back ({ "Breath", [] { runBreathTests(); } });
        suites.push_back ({ "Spill", [] { runSpillTests(); } });
        suites.push_back ({ "WowFlutter", [] { runWowFlutterTests(); } });
        suites.push_back ({ "SpectralRecovery", [] { runSpectralRecoveryTests(); } });
        suites.push_back ({ "Rebalance", [] { runRebalanceTests(); } });
        suites.push_back ({ "Ambience", [] { runAmbienceTests(); } });
        suites.push_back ({ "DialogueContour", [] { runDialogueContourTests(); } });
        suites.push_back ({ "Azimuth", [] { runAzimuthTests(); } });
        suites.push_back ({ "Guide", [] { runGuideTests(); } });
        suites.push_back ({ "Home", [] { runHomeTests(); } });
        suites.push_back ({ "Resume", [] { runResumeTests(); } });
        suites.push_back ({ "Ai", [] { runAiTests(); } });
        suites.push_back ({ "CodecPreview", [] { runCodecPreviewTests(); } });
        suites.push_back ({ "Dynamics", [] { runDynamicsTests(); } });
        suites.push_back ({ "Modulation", [] { runModulationTests(); } });
        suites.push_back ({ "Reverb", [] { runReverbTests(); } });
        suites.push_back ({ "Convolver", [] { runConvolverTests(); } });
        suites.push_back ({ "EffectPresets", [] { runEffectPresetsTests(); } });
        suites.push_back ({ "BuiltInEffects", [&] { runBuiltInEffectsTests (engine); } });
        suites.push_back ({ "Noise", [] { runNoiseTests(); } });
        suites.push_back ({ "Dereverb", [] { runDereverbTests(); } });
        suites.push_back ({ "Leveller", [] { runLevellerTests(); } });
        suites.push_back ({ "Scrubber", [] { runScrubberTests(); } });
        suites.push_back ({ "CentreChannel", [] { runCentreChannelTests(); } });
        suites.push_back ({ "PhaseCorrection", [] { runPhaseCorrectionTests(); } });
        suites.push_back ({ "PitchCorrection", [] { runPitchCorrectionTests(); } });
        suites.push_back ({ "Click", [] { runClickTests(); } });
        suites.push_back ({ "Session", [&] { runSessionTests (engine.formatManager); } });
        suites.push_back ({ "TrackEffects", [] { runTrackEffectsTests(); } });
        suites.push_back ({ "Bus", [] { runBusTests(); } });
        suites.push_back ({ "Sidechain", [] { runSidechainTests(); } });
        suites.push_back ({ "Batch", [&] { runBatchTests (engine); } });
        suites.push_back ({ "Sequences", [&] { runSequencesTests (engine); } });
        suites.push_back ({ "EffectPreview", [&] { runEffectPreviewTests (engine); } });
        suites.push_back ({ "Surround", [&] { runSurroundTests (engine); } });
        suites.push_back ({ "SurroundSession", [&] { runSurroundSessionTests (engine); } });
        suites.push_back ({ "SurroundEffects", [&] { runSurroundEffectsTests (engine); } });
        suites.push_back ({ "SpatialAdm", [&] { runSpatialAdmTests (engine); } });
        suites.push_back ({ "AdmCompliance", [&] { runAdmComplianceTests (engine); } });
        suites.push_back ({ "SpatialBaseline", [&] { runSpatialBaselineTests (engine); } });
        suites.push_back ({ "SpatialRenderCompliance", [&] { runSpatialRenderComplianceTests (engine); } });
        suites.push_back ({ "SessionScrub", [&] { runSessionScrubTests (engine); } });
        suites.push_back ({ "Video", [] { runVideoTests(); } });
        suites.push_back ({ "Project", [] { runProjectTests(); } });
        suites.push_back ({ "Automation", [&] { runAutomationTests (engine.formatManager); } });
        suites.push_back ({ "MultitrackView", [&] { runMultitrackViewTests (engine); } });
        suites.push_back ({ "MixDown", [&] { runMixDownTests (engine); } });
        suites.push_back ({ "EffectAutomation", [&] { runEffectAutomationTests (engine.formatManager); } });
        suites.push_back ({ "TrackRecording", [&] { runTrackRecordingTests (engine.formatManager); } });
        suites.push_back ({ "Comp", [&] { runCompTests (engine.formatManager); } });
        suites.push_back ({ "Arranger", [&] { runArrangerTests (engine.formatManager); } });
        suites.push_back ({ "AutomationMode", [&] { runAutomationModeTests (engine); } });
        suites.push_back ({ "DrumGrid", [&] { runDrumGridTests (engine.formatManager); } });
        suites.push_back ({ "MidiOut", [] { runMidiOutTests(); } });
        suites.push_back ({ "ControlSurface", [&] { runControlSurfaceTests (engine); } });
        suites.push_back ({ "TempoFollow", [] { runTempoFollowTests(); } });
        suites.push_back ({ "SoundDesign", [&] { runSoundDesignTests (engine); } });
        suites.push_back ({ "Picture", [&] { runPictureTests (engine); } });
        suites.push_back ({ "SmallPieces", [&] { runSmallPiecesTests (engine); } });
        suites.push_back ({ "Sequence", [&] { runSequenceTests (engine); } });
        suites.push_back ({ "Crossfade", [&] { runCrossfadeTests (engine); } });
        suites.push_back ({ "Metronome", [&] { runMetronomeTests (engine.formatManager); } });
        suites.push_back ({ "Mixer", [&] { runMixerTests (engine); } });
        suites.push_back ({ "Bounce", [] { runBounceTests(); } });
        suites.push_back ({ "Audition", [&] { runAuditionTests (engine); } });
        suites.push_back ({ "Dock", [] { runDockTests(); } });
        suites.push_back ({ "OpenFiles", [] { runOpenFilesTests(); } });
        suites.push_back ({ "SettingsPanel", [] { runSettingsPanelTests(); } });
        suites.push_back ({ "Panel", [] { runPanelTests(); } });
        suites.push_back ({ "Theme", [] { runThemeTests(); } });
        suites.push_back ({ "EditorBar", [] { runEditorBarTests(); } });
        suites.push_back ({ "Navigation", [] { runNavigationTests(); } });
        suites.push_back ({ "Restoration", [] { runRestorationTests(); } });
        suites.push_back ({ "Generator", [] { runGeneratorTests(); } });
        suites.push_back ({ "Instrument", [&] { runInstrumentTests (engine, false); } });
        suites.push_back ({ "InstrumentKeys", [] { runInstrumentKeysTests(); } });
        suites.push_back ({ "WaveSynth", [&] { runWaveSynthTests (engine); } });
        suites.push_back ({ "SignalConsole", [] { runSignalConsoleTests(); } });
        suites.push_back ({ "SynthClick", [&] { runSynthClickTests (engine); } });
        suites.push_back ({ "WaveSynthBank", [] { runWaveSynthBankTests(); } });
        suites.push_back ({ "SwarmGuitar", [&] { runSwarmGuitarTests (engine); } });
        suites.push_back ({ "PatternEditor", [&] { runPatternEditorTests (engine); } });
        suites.push_back ({ "Vst2Host", [&] { runVst2HostTests (engine); } });
        suites.push_back ({ "Sampler", [&] { runSamplerTests (engine); } });
        suites.push_back ({ "DrumMachine", [&] { runDrumMachineTests (engine); } });
        suites.push_back ({ "SoundControls", [] { runSoundControlsTests(); } });
        suites.push_back ({ "InstrumentTrack", [&] { runInstrumentTrackTests (engine); } });
        suites.push_back ({ "NoteEditor", [] { runNoteEditorTests(); } });
        suites.push_back ({ "DesktopGuiInteraction", [&] { runDesktopGuiInteractionTests (engine); } });
        suites.push_back ({ "MidiInput", [] { runMidiInputTests(); } });
        suites.push_back ({ "LossyFiles", [] { runLossyFilesTests(); } });
        suites.push_back ({ "Ffmpeg", [] { runFfmpegTests(); } });
        suites.push_back ({ "FileInfo", [] { runFileInfoTests(); } });
        suites.push_back ({ "SpectralShape", [] { runSpectralShapeTests(); } });
        suites.push_back ({ "Ducking", [] { runDuckingTests(); } });
        suites.push_back ({ "FadeHandle", [] { runFadeHandleTests(); } });
        suites.push_back ({ "TimeViewStrip", [] { runTimeViewStripTests(); } });
        suites.push_back ({ "Release023", [] { runRelease023Tests(); } });
        suites.push_back ({ "MaschineKit", [] { runMaschineKitTests(); } });
        suites.push_back ({ "FlpImport", [&] { runFlpImportTests (engine); } });
        suites.push_back ({ "DawProject", [&] { runDawProjectTests (engine); } });
        suites.push_back ({ "Release024", [] { runRelease024Tests(); } });
        if (headless)
        {
            suites.push_back ({ "Plugin", [&]
            {
                if (found.isEmpty())
                    for (auto& d : BuiltInEffects::getDescriptions())
                        if (! d.isInstrument)
                            found.add (d);

                runPluginTests (engine);
                testPluginMenu (found);
            } });
        }

        if (listSuites)
        {
            for (const auto& suite : suites)
                std::cout << suite.name << std::endl;
            return 0;
        }

        auto matchesFilter = [&] (const char* name)
        {
            if (suiteFilters.isEmpty())
                return true;
            const torq::String n (name);
            for (const auto& f : suiteFilters)
                if (f.trim().isNotEmpty() && n.containsIgnoreCase (f.trim()))
                    return true;
            return false;
        };

        size_t ran = 0;
        for (size_t i = 0; i < suites.size(); ++i)
        {
            if (! matchesFilter (suites[i].name))
                continue;

            if (shardIndex == 0 || static_cast<int> (i % static_cast<size_t> (shardTotal)) == (shardIndex - 1))
            {
                suites[i].fn();
                ++ran;
            }
        }

        if (! suiteFilters.isEmpty())
        {
            std::cout << "Filter --suite " << suiteFilterArg << ": ran " << ran << "/" << suites.size() << " suites" << std::endl;
            if (ran == 0)
            {
                std::cerr << "No test suites matched --suite " << suiteFilterArg << " (use --list-suites to see names)" << std::endl;
                return 2;
            }
        }
        else if (shardIndex > 0)
            std::cout << "Shard " << shardIndex << "/" << shardTotal << ": ran " << ran << "/" << suites.size() << " suites" << std::endl;

        if (! headless && suiteFilters.isEmpty())
        {
            if (shardIndex == 0 || shardIndex == 1)
            {
                // Scan the way the app does: on a background thread, with the message loop running.
                std::atomic<bool> scanned { false };
                std::thread scanThread ([&] { testScanner (engine, found); scanned = true; });
                runUntil ([&] { return scanned.load(); }, 600000);
                scanThread.join();

                // Without Apple's effects, with no plug-ins installed, check the menu and rack with Torqwave's own.
                if (found.isEmpty())
                    for (auto& d : BuiltInEffects::getDescriptions())
                        if (! d.isInstrument)
                            found.add (d);

                runPluginTests (engine);
                testPluginMenu (found);
                testDevice (engine);
                testOutputLatency (engine);
                runSurroundDeviceTests (engine);
                runMasterRackDeviceTests (engine);
                if (liveInput)
                    testLiveInput (engine);
                testRack (engine, found);
            }
        }
    }

    tq::shutdownVst3Modules();
    const auto failures = TestUtils::failures;
    std::cout << (failures == 0 ? "ALL PASSED" : torq::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
