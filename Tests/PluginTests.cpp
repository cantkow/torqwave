#include <torq/TorqHeader.h>
#include "../Source/OfflineRender.h"
#include "../Source/PluginScanner.h"
#include "../Source/ClapHost.h"
#include "../Source/BuiltInEffects.h"
#include "../Source/DrumKitImport.h"
#include "../Source/MassiveXImport.h"
#include "../Source/WaveSynth.h"
#include "TestUtils.h"
#include "PluginTests.h"

#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if ! defined (_WIN32)
 #include <execinfo.h>
 #include <unistd.h>
#endif

namespace
{
    using TestUtils::check;
    using TestUtils::runUntil;

    constexpr double rate = 48000.0;

    /** Keeps what is logged, so a test can see that a failure was written down. */
    struct CapturingLogger final : public torq::Logger
    {
        void logMessage (const torq::String& message) override
        {
            const std::lock_guard<std::mutex> lock (mutex);
            lines.add (message);
        }

        torq::String find (const torq::String& text) const
        {
            const std::lock_guard<std::mutex> lock (mutex);

            for (auto& line : lines)
                if (line.contains (text))
                    return line;

            return {};
        }

        mutable std::mutex mutex;
        torq::StringArray lines;
    };

    torq::AudioPluginFormat* findFormat (AudioEngine& engine, const torq::String& name)
    {
        for (auto* f : engine.pluginFormatManager.getFormats())
            if (f->getName() == name)
                return f;

        return nullptr;
    }

    /** How many scan workers are running on this machine. */
    int countWorkers()
    {
        torq::ChildProcess pgrep;
       #if TORQ_WINDOWS
        pgrep.start (torq::StringArray { "powershell", "-NoProfile", "-Command",
                                         torq::String ("Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -like '*")
                                             + scannerProcessUID + "*' -and $_.Name -ne 'powershell.exe' } | ForEach-Object ProcessId" });
       #else
        pgrep.start (torq::StringArray { "/usr/bin/pgrep", "-f", scannerProcessUID });
       #endif
        auto pids = torq::StringArray::fromLines (pgrep.readAllProcessOutput());
        pids.removeEmptyStrings();
        return pids.size();
    }

    /** Runs fn on a background thread with the message loop going, as the app's scans do. */
    void inBackground (const std::function<void()>& fn)
    {
        std::atomic<bool> done { false };
        std::thread thread ([&] { fn(); done = true; });
        runUntil ([&] { return done.load(); }, 600000);
        thread.join();
    }

    // Kilohearts' free gain plug-in, installed as both VST3 and AU: it opens no licence window,
    // and at its default setting it passes audio through unchanged.
    const torq::String gainVst3 = "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Gain.vst3";
    const torq::String gainComponent = "/Library/Audio/Plug-Ins/Components/kHs Gain.component";

    void testCheck (AudioEngine& engine)
    {
        auto* au = findFormat (engine, "AudioUnit");

        if (au == nullptr)
            return;

        torq::OwnedArray<torq::PluginDescription> types;
        au->findAllTypesForFile (types, "AudioUnit:Effects/aufx,dely,appl");
        check (types.size() == 1 && ScannerWorker::check (*au, *types[0]).isEmpty(),
               "plug-in check: Apple's AUDelay loads, plays noise and restores its state");
    }

    torq::Array<torq::PluginDescription> testScan (AudioEngine& engine)
    {
        torq::Array<torq::PluginDescription> found;
        CapturingLogger log;
        torq::Logger::setCurrentLogger (&log);

        // A bundle that looks like a VST3 but holds no code.
        const auto dir = torq::File::createTempFile ("plugins");
        const auto broken = dir.getChildFile ("Broken.vst3");
        broken.getChildFile ("Contents/MacOS").createDirectory();
        broken.getChildFile ("Contents/MacOS/Broken").replaceWithText ("not a plug-in");
        broken.getChildFile ("Contents/Info.plist").replaceWithText ("<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
                                                                      "<key>CFBundleExecutable</key><string>Broken</string></dict></plist>");

        inBackground ([&]
        {
            OutOfProcessScanner scanner (TestUtils::appExecutable);
            torq::OwnedArray<torq::PluginDescription> results;

            if (auto* vst3 = findFormat (engine, "VST3"))
            {
                const auto start = torq::Time::getMillisecondCounter();
                const auto ok = scanner.findPluginTypesFor (*vst3, results, broken.getFullPathName());
                check (! ok && results.isEmpty() && torq::Time::getMillisecondCounter() - start < 20000,
                       "plug-in scan: a broken VST3 is reported as not working, without waiting out the timeout");

                const torq::File bundles (TORQWAVE_TEST_BUNDLES);

               #if TORQ_ARM
                results.clear();
                const auto intelOnly = scanner.findPluginTypesFor (*vst3, results, bundles.getChildFile ("IntelOnlyBundle.vst3").getFullPathName());
                check (! intelOnly && log.find ("IntelOnlyBundle").contains ("no code for Apple silicon"),
                       "plug-in scan: a VST3 built only for Intel is reported as having no code for Apple silicon");
               #elif TORQ_MAC
                results.clear();
                const auto armOnly = scanner.findPluginTypesFor (*vst3, results, bundles.getChildFile ("ArmOnlyBundle.vst3").getFullPathName());
                check (! armOnly && log.find ("ArmOnlyBundle").contains ("no code for Intel Macs"),
                       "plug-in scan: a VST3 built only for Apple silicon is reported as having no code for Intel Macs");
               #elif TORQ_WINDOWS
                results.clear();
                const auto only32 = scanner.findPluginTypesFor (*vst3, results, bundles.getChildFile ("IntelOnlyBundle.vst3").getFullPathName());
                check (! only32 && log.find ("IntelOnlyBundle").contains ("no 64-bit code"),
                       "plug-in scan: a VST3 built only for 32-bit Windows is reported as having no 64-bit code ("
                           + log.find ("IntelOnlyBundle") + ")");
               #endif

                results.clear();
                const auto crashed = scanner.findPluginTypesFor (*vst3, results, bundles.getChildFile ("CrashingBundle.vst3").getFullPathName());
                check (! crashed && log.find ("CrashingBundle").contains ("crashed while loading"),
                       "plug-in scan: a VST3 that crashes as it loads is marked not working, and the scan goes on (" + log.find ("CrashingBundle") + ")");

                // A plug-in that hangs holds the worker's message thread for good; once the scan
                // gives up on it, the worker must still go away.
                const auto workersBefore = countWorkers();
                {
                    OutOfProcessScanner quick (TestUtils::appExecutable, 3000);
                    results.clear();
                    const auto hung = quick.findPluginTypesFor (*vst3, results, bundles.getChildFile ("HangingBundle.vst3").getFullPathName());
                    check (! hung && log.find ("HangingBundle").contains ("took longer than 3 s"),
                           "plug-in scan: a VST3 that hangs as it loads is given up on after the timeout (" + log.find ("HangingBundle") + ")");
                }

                const auto workersGone = runUntil ([&] { return countWorkers() <= workersBefore; }, 5000);
                check (workersGone, "plug-in scan: the worker stuck in the hung plug-in exits (" + torq::String (countWorkers())
                                        + " workers running, " + torq::String (workersBefore) + " before)");

                if (torq::File (gainVst3).isDirectory())
                {
                    results.clear();
                    check (scanner.findPluginTypesFor (*vst3, results, gainVst3) && results.size() == 1,
                           "plug-in scan: a third-party VST3 (kHs Gain) loads and plays in the app's worker");

                    for (auto* d : results)
                        found.add (*d);
                }
                else
                {
                    std::cout << "      (kHs Gain VST3 is not installed; skipped)" << std::endl;
                }
            }

            if (auto* au = findFormat (engine, "AudioUnit"))
            {
                for (auto& id : au->searchPathsForPlugins ({}, true, false))
                {
                    if (au->getNameOfPluginFromIdentifier (id) != "kHs Gain")
                        continue;

                    results.clear();
                    const auto ok = scanner.findPluginTypesFor (*au, results, id);
                    check (ok && results.size() == 1, "plug-in scan: a third-party Audio Unit (kHs Gain) loads and plays in the app's worker"
                                                          + (ok ? torq::String() : " (" + log.find (id) + ")"));

                    for (auto* d : results)
                        found.add (*d);
                }
            }

            scanner.scanFinished();
        });

        torq::Logger::setCurrentLogger (nullptr);
        const auto line = log.find ("Broken.vst3");
        check (line.contains ("Plug-in not working (VST3)"), "plug-in scan: the failure is logged with its reason (" + line + ")");
        dir.deleteRecursively();
        return found;
    }

   #if TORQ_PLUGINHOST_LV2
    /** LV2: the test gain bundle (built with the tests) is found by the scan in the app's worker,
        then loads here, plays at the gain its control is set to and keeps it in its state. */
    void testLv2 (AudioEngine& engine, torq::Array<torq::PluginDescription>& found)
    {
        auto* lv2 = findFormat (engine, "LV2");
        check (lv2 != nullptr, "LV2: the plug-in format is there");

        if (lv2 == nullptr)
            return;

        const auto bundle = torq::File (TORQWAVE_TEST_BUNDLES).getChildFile ("TorqwaveTestGain.lv2").getFullPathName();
        torq::OwnedArray<torq::PluginDescription> results;
        bool ok = false;

        inBackground ([&]
        {
            OutOfProcessScanner scanner (TestUtils::appExecutable);
            ok = scanner.findPluginTypesFor (*lv2, results, bundle);
            scanner.scanFinished();
        });

        check (ok && results.size() == 1 && results[0]->name == "Torqwave Test Gain" && results[0]->pluginFormatName == "LV2"
                   && results[0]->fileOrIdentifier == "urn:torqwave:test:gain" && results[0]->numInputChannels == 2,
               "LV2: the scan finds the test gain in its bundle and checks it in the app's worker");

        if (results.size() != 1)
            return;

        // The app knows the plug-ins in the LV2 folders from the start; this bundle is elsewhere.
        torq::OwnedArray<torq::PluginDescription> here;
        lv2->findAllTypesForFile (here, bundle);

        torq::String error;
        auto plugin = lv2->createInstanceFromDescription (*results[0], rate, 512, error);
        check (plugin != nullptr, "LV2: the test gain loads in the app" + (error.isEmpty() ? torq::String() : ": " + error));

        if (plugin == nullptr)
            return;

        torq::AudioProcessorParameter* gain = nullptr;

        for (auto* p : plugin->getParameters())
            if (p->getName (32) == "Gain")
                gain = p;

        check (gain != nullptr, "LV2: the test gain's control is a parameter");

        if (gain == nullptr)
            return;

        // 0 to 2: a quarter of the way is half the level. A change reaches the plug-in at the
        // next block it plays, so one block goes first.
        plugin->prepareToPlay (rate, 512);
        gain->setValueNotifyingHost (0.25f);
        torq::AudioBuffer<float> audio (2, 512);
        torq::MidiBuffer midi;
        plugin->processBlock (audio, midi);

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                audio.setSample (ch, i, 0.8f * std::sin ((float) i * 0.05f + (float) ch));

        const torq::AudioBuffer<float> input (audio);
        plugin->processBlock (audio, midi);
        float worst = 0.0f;

        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 512; ++i)
                worst = torq::jmax (worst, std::abs (audio.getSample (ch, i) - 0.5f * input.getSample (ch, i)));

        check (worst < 1.0e-6f, "LV2: the test gain plays at the level its control is set to (worst " + torq::String (worst, 8) + ")");

        torq::MemoryBlock state;
        plugin->getStateInformation (state);
        plugin->releaseResources();
        auto second = lv2->createInstanceFromDescription (*results[0], rate, 512, error);
        torq::AudioProcessorParameter* secondGain = nullptr;

        if (second != nullptr)
        {
            second->setStateInformation (state.getData(), (int) state.getSize());

            for (auto* p : second->getParameters())
                if (p->getName (32) == "Gain")
                    secondGain = p;
        }

        check (secondGain != nullptr && std::abs (secondGain->getValue() - 0.25f) < 1.0e-4f,
               "LV2: the control's setting comes back from the plug-in's state");

        found.add (*results[0]);
    }
   #endif

    void testThirdPartyInRack (AudioEngine& engine, const torq::Array<torq::PluginDescription>& found)
    {
        for (auto& d : found)
        {
            if (d.manufacturerName == "Apple")
                continue;

            bool finished = false;
            torq::String error;
            engine.clearRack();
            engine.addPlugin (d, [&] (const torq::String& e) { error = e; finished = true; });
            runUntil ([&] { return finished; }, 30000);
            check (finished && error.isEmpty() && engine.getNumRackSlots() == 1,
                   "rack: " + d.pluginFormatName + " " + d.name + " loads in the app's rack" + (error.isEmpty() ? torq::String() : ": " + error));

            if (engine.getNumRackSlots() != 1)
                continue;

            // Noise through it offline, the way Effects > Apply Rack renders: at its default it
            // must hand the audio back unchanged (within float rounding), in time.
            torq::AudioBuffer<float> audio (2, 48000);
            torq::Random r (7);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < audio.getNumSamples(); ++i)
                    audio.setSample (ch, i, (r.nextFloat() - 0.5f) * 0.5f);

            const torq::AudioBuffer<float> input (audio);
            const auto xml = engine.createRackXml();
            torq::String renderError;
            inBackground ([&] { renderError = OfflineRender::processThroughRack (*xml, engine.pluginFormatManager, rate, audio, {}); });

            float worst = 0.0f;

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < audio.getNumSamples(); ++i)
                    worst = torq::jmax (worst, std::abs (audio.getSample (ch, i) - input.getSample (ch, i)));

            check (renderError.isEmpty() && worst < 1.0e-5f,
                   "rack: audio through " + d.pluginFormatName + " " + d.name + " comes back unchanged at unity gain (worst "
                       + torq::String (worst, 8) + ")");

            // Its state survives a save and reload of the rack.
            finished = false;
            engine.clearRack();
            engine.loadRackXml (*xml, [&] (const torq::String& e) { error = e; finished = true; });
            runUntil ([&] { return finished; }, 30000);
            check (finished && error.isEmpty() && engine.getNumRackSlots() == 1 && engine.getRackPlugin (0)->getName() == d.name,
                   "rack: " + d.pluginFormatName + " " + d.name + " restores from a saved rack");
        }

        engine.clearRack();
    }
}

void runPluginTests (AudioEngine& engine)
{
    testCheck (engine);
    auto found = testScan (engine);
   #if TORQ_PLUGINHOST_LV2
    testLv2 (engine, found);
   #endif
    testThirdPartyInRack (engine, found);
}

int runPluginSweep (AudioEngine& engine, const torq::File& report)
{
    torq::KnownPluginList list;
    CapturingLogger log;
    torq::Logger::setCurrentLogger (&log);

    const auto start = torq::Time::getMillisecondCounterHiRes();
    PluginScan scan (engine.pluginFormatManager, list, false, TestUtils::appExecutable);
    auto lastShown = -1;

    while (! scan.isFinished())
    {
        torq::MessageManager::getInstance()->runDispatchLoopUntil (200);
        const auto percent = (int) (scan.getProgress() * 100.0);

        if (percent / 5 != lastShown)
        {
            lastShown = percent / 5;
            std::cout << "      sweep " << percent << "%: " << scan.getNumWorking() << " files work, " << scan.getNumNotWorking()
                      << " don't (" << scan.getCurrentName() << ")" << std::endl;
        }
    }

    torq::Logger::setCurrentLogger (nullptr);
    const auto minutes = (torq::Time::getMillisecondCounterHiRes() - start) / 60000.0;

    torq::StringArray lines;
    std::map<torq::String, int> byFormat;

    for (auto& t : list.getTypes())
        ++byFormat[t.pluginFormatName + (t.isInstrument ? " instruments" : " effects")];

    lines.add ("Plug-in sweep: " + torq::String (list.getNumTypes()) + " working types, "
               + torq::String (list.getBlacklistedFiles().size()) + " files not working, " + torq::String (minutes, 1) + " min");

    for (auto& [kind, count] : byFormat)
        lines.add ("  " + kind + ": " + torq::String (count));

    lines.add ({});
    lines.add ("Not working:");

    for (auto& line : log.lines)
        if (line.startsWith ("Plug-in not working") || line.startsWith ("Plug-in type not working"))
            lines.add ("  " + line);

    lines.add ({});
    lines.add ("Working:");

    for (auto& t : list.getTypes())
        lines.add ("  " + t.pluginFormatName + "  " + t.manufacturerName + "  " + t.name + (t.isInstrument ? "  (instrument)" : ""));

    report.replaceWithText (lines.joinIntoString ("\n") + "\n");
    std::cout << lines[0] << std::endl;
    return list.getBlacklistedFiles().size();
}

//==============================================================================
namespace
{
    void deepExitOnCrash (int sig)
    {
       #if ! defined (_WIN32)
        char hdr[64];
        const int n = std::snprintf (hdr, sizeof (hdr), "\n[DEEP_CRASH sig=%d]\n", sig);
        if (n > 0) (void) ::write (STDERR_FILENO, hdr, (size_t) n);
        void* frames[32];
        const int cnt = ::backtrace (frames, 32);
        ::backtrace_symbols_fd (frames, cnt, STDERR_FILENO);
       #else
        (void) sig;
       #endif
        std::_Exit (70);
    }

    bool extractNksPchk (const torq::File& f, torq::MemoryBlock& out)
    {
        torq::MemoryBlock raw;
        if (! f.loadFileAsData (raw) || raw.getSize() < 24) return false;
        const auto* b = static_cast<const uint8_t*> (raw.getData());
        if (std::memcmp (b, "RIFF", 4) != 0 || std::memcmp (b + 8, "NIKS", 4) != 0) return false;
        size_t pos = 12;
        while (pos + 8 <= raw.getSize())
        {
            const uint32_t sz = (uint32_t) b[pos + 4] | ((uint32_t) b[pos + 5] << 8)
                              | ((uint32_t) b[pos + 6] << 16) | ((uint32_t) b[pos + 7] << 24);
            if (std::memcmp (b + pos, "PCHK", 4) == 0 && pos + 8 + sz <= raw.getSize() && sz > 4)
            {
                out.replaceAll (b + pos + 8 + 4, sz - 4);
                return true;
            }
            pos += 8 + (size_t) sz + (sz & 1u);
        }
        return false;
    }

    struct DeepPlayHead final : torq::AudioPlayHead
    {
        torq::int64 samplePos = 0;
        double sampleRate = 48000.0;
        torq::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo p;
            p.setBpm (120.0);
            p.setIsPlaying (true);
            p.setTimeInSamples (samplePos);
            p.setTimeInSeconds ((double) samplePos / sampleRate);
            p.setPpqPosition (((double) samplePos / sampleRate) * 2.0);
            p.setTimeSignature (TimeSignature { 4, 4 });
            return p;
        }
    };
}

int runDeepPluginOne (const torq::String& formatName, const torq::String& target,
                      const torq::File& presetFile, bool testGui)
{
    std::signal (SIGSEGV, deepExitOnCrash);
   #ifdef SIGBUS
    std::signal (SIGBUS,  deepExitOnCrash);
   #endif
    std::signal (SIGABRT, deepExitOnCrash);
    std::signal (SIGILL,  deepExitOnCrash);
    std::signal (SIGFPE,  deepExitOnCrash);

    auto emit = [&] (const torq::String& status, const torq::String& name, const torq::String& kind,
                     int params, size_t stateBytes, int latency, float rms, float peak,
                     const torq::String& presetInfo, const torq::String& editorInfo, const torq::String& detail)
    {
        std::cout << "\nDEEP_RESULT|" << status << "|" << formatName << "|" << name << "|" << kind << "|"
                  << params << "|" << (torq::int64) stateBytes << "|" << latency << "|"
                  << torq::String (rms, 4) << "|" << torq::String (peak, 4) << "|"
                  << presetInfo << "|" << editorInfo << "|" << detail << std::endl;
    };

    torq::AudioPluginFormatManager fm;
    torq::addDefaultFormatsToManager (fm);
    fm.addFormat (ClapHost::createFormat());

    torq::AudioPluginFormat* fmt = nullptr;
    for (int i = 0; i < fm.getNumFormats(); ++i)
        if (fm.getFormat (i)->getName().equalsIgnoreCase (formatName))
            fmt = fm.getFormat (i);

    if (fmt == nullptr)
    {
        emit ("FAIL", target, "-", 0, 0, 0, 0.0f, 0.0f, "-", "-", "format not registered: " + formatName);
        return 1;
    }

    torq::OwnedArray<torq::PluginDescription> types;
    if (formatName.equalsIgnoreCase ("AudioUnit") && ! target.startsWith ("AudioUnit:"))
    {
        const auto paths = fmt->getDefaultLocationsToSearch();
        torq::FileSearchPath sp = paths;
        const auto ids = fmt->searchPathsForPlugins (sp, true, false);
        for (const auto& id : ids)
        {
            torq::OwnedArray<torq::PluginDescription> found;
            fmt->findAllTypesForFile (found, id);
            for (auto* d : found)
                if (d->name.equalsIgnoreCase (target) || d->fileOrIdentifier.equalsIgnoreCase (target))
                    types.add (new torq::PluginDescription (*d));
            if (! types.isEmpty())
                break;
        }
    }
    else
    {
        fmt->findAllTypesForFile (types, target);
    }

    if (types.isEmpty())
    {
        emit ("SKIP", target, "-", 0, 0, 0, 0.0f, 0.0f, "-", "-", "not found on this machine");
        return 0;
    }

    const auto desc = *types[0];
    constexpr double sr = 48000.0;
    constexpr int blockSize = 512;

    torq::String err;
    auto plugin = fm.createPluginInstance (desc, sr, blockSize, err);
    if (plugin == nullptr)
    {
        emit ("FAIL", desc.name, desc.isInstrument ? "INST" : "FX", 0, 0, 0, 0.0f, 0.0f, "-", "-",
              "instantiate failed: " + err);
        return 1;
    }

    DeepPlayHead playHead;
    plugin->setPlayHead (&playHead);
    plugin->setNonRealtime (false);
    plugin->enableAllBuses();
    plugin->prepareToPlay (sr, blockSize);

    const bool isInst = desc.isInstrument || plugin->acceptsMidi();
    const torq::String kind = desc.isInstrument ? "INST" : "FX";

    torq::String presetInfo = "default";
    if (presetFile != torq::File() && presetFile.existsAsFile())
    {
        torq::MemoryBlock presetData;
        bool okLoad = false;
        if (presetFile.hasFileExtension (".nksf;.nbkt;.mxgrp"))
            okLoad = extractNksPchk (presetFile, presetData);
        else
            okLoad = presetFile.loadFileAsData (presetData);

        if (okLoad && presetData.getSize() > 0)
        {
            plugin->setStateInformation (presetData.getData(), (int) presetData.getSize());
            presetInfo = presetFile.getFileName() + " (" + torq::String ((int) presetData.getSize()) + "B)";
        }
        else
        {
            presetInfo = "load-skip:" + presetFile.getFileName();
        }
    }

    const int nCh = torq::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
    torq::AudioBuffer<float> buf (nCh, blockSize);
    torq::MidiBuffer midi;

    auto runAudioPass = [&]()
    {
        double sSq = 0.0;
        int nTot = 0;
        float pk = 0.0f;
        bool fin = true;
        constexpr int numBlocks = 40;

        for (int b = 0; b < numBlocks; ++b)
        {
            buf.clear();
            midi.clear();

            if (! desc.isInstrument)
            {
                for (int i = 0; i < blockSize; ++i)
                {
                    const double t = (double) (b * blockSize + i) / sr;
                    const float sig = 0.18f * std::sin (2.0f * 3.14159265f * 220.0f * (float) t)
                                    + 0.12f * std::sin (2.0f * 3.14159265f * 329.63f * (float) t)
                                    + 0.08f * std::sin (2.0f * 3.14159265f * 440.0f * (float) t);
                    buf.setSample (0, i, sig);
                    if (nCh > 1) buf.setSample (1, i, sig * 0.9f);
                }
            }
            else
            {
                if (b == 0)
                {
                    // Chord + bass + common drum kit notes (C1=36, D1=38, F#1=42, C3=60, E3=64, G3=67)
                    for (int note : { 36, 38, 42, 48, 55, 60, 64, 67 })
                        midi.addEvent (torq::MidiMessage::noteOn (1, note, 0.9f), 0);
                    midi.addEvent (torq::MidiMessage::noteOn (10, 36, 0.95f), 4);
                    midi.addEvent (torq::MidiMessage::noteOn (10, 38, 0.9f), 8);
                    midi.addEvent (torq::MidiMessage::controllerEvent (1, 1, 64), 12);
                    midi.addEvent (torq::MidiMessage::controllerEvent (1, 74, 96), 16);
                    midi.addEvent (torq::MidiMessage::pitchWheel (1, 9000), 20);
                }
                else if (b == 16)
                {
                    for (int note : { 36, 38, 42, 48, 55, 60, 64, 67 })
                        midi.addEvent (torq::MidiMessage::noteOff (1, note), 0);
                    midi.addEvent (torq::MidiMessage::noteOff (10, 36), 0);
                    midi.addEvent (torq::MidiMessage::noteOff (10, 38), 0);
                    for (int note : { 36, 39, 53, 56, 60, 65 })
                        midi.addEvent (torq::MidiMessage::noteOn (1, note, 0.9f), 16);
                    midi.addEvent (torq::MidiMessage::noteOn (10, 42, 0.9f), 20);
                }
                else if (b == 32)
                {
                    for (int note : { 36, 39, 53, 56, 60, 65 })
                        midi.addEvent (torq::MidiMessage::noteOff (1, note), 0);
                    midi.addEvent (torq::MidiMessage::noteOff (10, 42), 0);
                }
            }

            plugin->processBlock (buf, midi);
            playHead.samplePos += blockSize;

            const int checkCh = torq::jmin (2, buf.getNumChannels());
            for (int ch = 0; ch < checkCh; ++ch)
            {
                const auto* p = buf.getReadPointer (ch);
                for (int i = 0; i < blockSize; ++i)
                {
                    const float v = p[i];
                    if (! std::isfinite (v))
                        fin = false;
                    else
                    {
                        sSq += (double) v * (double) v;
                        pk = torq::jmax (pk, std::abs (v));
                    }
                }
                nTot += blockSize;
            }
        }
        return std::tuple<float, float, bool> { nTot > 0 ? (float) std::sqrt (sSq / (double) nTot) : 0.0f, pk, fin };
    };

    // Warm up a couple blocks if preset was loaded so async sample/preset init settles.
    if (presetInfo != "default")
    {
        for (int w = 0; w < 8; ++w)
        {
            buf.clear();
            midi.clear();
            plugin->processBlock (buf, midi);
            playHead.samplePos += blockSize;
        }
        torq::MessageManager::getInstance()->runDispatchLoopUntil (150);
    }

    auto [rms, peak, allFinite] = runAudioPass();

    // Some heavy synths (e.g. Massive X ~1.4s, Mellotron V) finish booting their DSP/sample engine
    // asynchronously on a background thread. If an instrument is initially silent, pump up to ~2.0s and retry once audio arrives.
    if (desc.isInstrument && peak < 1.0e-5f)
    {
        for (int attempt = 0; attempt < 10 && peak < 1.0e-5f; ++attempt)
        {
            torq::MessageManager::getInstance()->runDispatchLoopUntil (200);
            buf.clear();
            midi.clear();
            midi.addEvent (torq::MidiMessage::noteOn (1, 60, 0.9f), 0);
            plugin->processBlock (buf, midi);
            playHead.samplePos += blockSize;
            float probePk = 0.0f;
            for (int w = 0; w < 4; ++w)
            {
                buf.clear();
                midi.clear();
                plugin->processBlock (buf, midi);
                playHead.samplePos += blockSize;
                for (int ch = 0; ch < torq::jmin (2, buf.getNumChannels()); ++ch)
                    for (int i = 0; i < blockSize; ++i)
                        probePk = torq::jmax (probePk, std::abs (buf.getSample (ch, i)));
            }
            if (probePk >= 1.0e-5f)
            {
                auto [r2, p2, f2] = runAudioPass();
                if (! f2) allFinite = false;
                if (p2 > peak) { rms = r2; peak = p2; }
            }
        }
    }

    // Parameter read/write + state round-trip
    torq::MemoryBlock savedState;
    plugin->getStateInformation (savedState);
    const auto& params = plugin->getParameters();
    if (! params.isEmpty())
    {
        auto* p0 = params[0];
        const float orig = p0->getValue();
        p0->setValue (orig > 0.5f ? 0.25f : 0.75f);
        buf.clear();
        midi.clear();
        plugin->processBlock (buf, midi);
    }
    if (savedState.getSize() > 0)
        plugin->setStateInformation (savedState.getData(), (int) savedState.getSize());
    buf.clear();
    midi.clear();
    plugin->processBlock (buf, midi);

    for (int ch = 0; ch < torq::jmin (2, buf.getNumChannels()); ++ch)
        for (int i = 0; i < blockSize; ++i)
            if (! std::isfinite (buf.getSample (ch, i)))
                allFinite = false;

    torq::String editorInfo = "not-tested";
    bool editorOk = true;
    if (testGui)
    {
        torq::ComponentPeer::setDesktopGuiEnabledForTesting (true);
        if (! plugin->hasEditor())
        {
            editorInfo = "generic-only";
        }
        else
        {
            std::unique_ptr<torq::AudioProcessorEditor> ed (plugin->createEditor());
            if (ed == nullptr)
            {
                editorInfo = "createEditor=null";
                editorOk = false;
            }
            else
            {
                const bool isNative = dynamic_cast<torq::GenericAudioProcessorEditor*> (ed.get()) == nullptr;
                const int w = ed->getWidth();
                const int h = ed->getHeight();
                if (w <= 0 || h <= 0)
                {
                    editorInfo = "bad-size:" + torq::String (w) + "x" + torq::String (h);
                    editorOk = false;
                }
                else
                {
                    struct HostWin final : torq::DocumentWindow
                    {
                        HostWin() : DocumentWindow ("Probe", torq::Colour (0xff1a1c22), 0)
                        {
                            setUsingNativeTitleBar (true);
                        }
                    };
                    HostWin win;
                    win.setContentNonOwned (ed.get(), true);
                    win.setTopLeftPosition (-4000, -4000);
                    win.setVisible (true);
                    torq::ComponentPeer::pumpNativeEventLoop (250);

                    const int wAfter = ed->getWidth();
                    const int hAfter = ed->getHeight();
                    if (isNative)
                    {
                        ed->setSize (wAfter + 40, hAfter + 20);
                        torq::ComponentPeer::pumpNativeEventLoop (80);
                    }
                    editorInfo = (isNative ? torq::String ("native:") : torq::String ("generic:"))
                                 + torq::String (wAfter) + "x" + torq::String (hAfter);
                    win.clearContentComponent();
                    win.setVisible (false);
                    ed.reset();
                    torq::ComponentPeer::pumpNativeEventLoop (80);
                }
            }
        }
        torq::ComponentPeer::setDesktopGuiEnabledForTesting (false);
    }

    const int numParams = (int) params.size();
    const int latency = plugin->getLatencySamples();
    plugin->releaseResources();
    plugin.reset();
    torq::MessageManager::getInstance()->runDispatchLoopUntil (120);
    tq::shutdownVst3Modules();

    if (! allFinite)
    {
        emit ("FAIL", desc.name, kind, numParams, savedState.getSize(), latency, rms, peak, presetInfo, editorInfo, "non-finite audio output");
        return 1;
    }
    if (! editorOk)
    {
        emit ("FAIL", desc.name, kind, numParams, savedState.getSize(), latency, rms, peak, presetInfo, editorInfo, "editor error: " + editorInfo);
        return 1;
    }

    emit ("PASS", desc.name, kind, numParams, savedState.getSize(), latency, rms, peak, presetInfo, editorInfo, "ok");
    return 0;
}

int runDeepPluginSweep (const torq::File& report, const torq::File& selfExecutable)
{
    struct Target
    {
        torq::String format;
        torq::String pathOrName;
        torq::String presetPath;
    };

    const auto home = torq::File::getSpecialLocation (torq::File::userHomeDirectory);
    const auto userClap = [&] (const char* rel)
    {
        return home.getChildFile ("Library/Audio/Plug-Ins/CLAP").getChildFile (rel).getFullPathName();
    };
    const auto userPreset = [&] (const char* rel)
    {
        return home.getChildFile ("Library/Audio/Presets").getChildFile (rel).getFullPathName();
    };

    const auto firstExisting = [] (std::initializer_list<torq::String> candidates) -> torq::String
    {
        for (const auto& p : candidates)
            if (p.isNotEmpty() && torq::File (p).existsAsFile())
                return p;
        return {};
    };

    // Discover real local Massive X, Battery 4, and Audio Ease Speakerphone presets on this Mac.
    torq::String mxPreset1, mxPreset2;
    {
        const torq::File mxDir ("/Users/Shared/Massive X Factory Library/Presets");
        if (mxDir.isDirectory())
        {
            const auto found = mxDir.findChildFiles (torq::File::findFiles, true, "*.nksf");
            if (found.size() >= 1) mxPreset1 = found[0].getFullPathName();
            if (found.size() >= 2) mxPreset2 = found[1].getFullPathName();
        }
        if (mxPreset1.isEmpty())
            mxPreset1 = firstExisting ({ "/Users/Shared/Quest Library/Presets/Gentle Goodnight.nksf" });
    }
    const auto spkVstPreset = firstExisting ({
        userPreset ("Audio Ease/Speakerphone/2 POST gramophones/his masters voice.vstpreset"),
        userPreset ("Audio Ease/Speakerphone/2 POST gramophones/stereo dual.vstpreset")
    });
    const auto spkAuPreset = firstExisting ({
        userPreset ("Audio Ease/Speakerphone/2 POST gramophones/stereo dual.aupreset"),
        userPreset ("Audio Ease/Speakerphone/2 POST gramophones/thin 78 rpm.aupreset")
    });

    const std::vector<Target> targets = {
        // Native Instruments (VST3 + AU, including real NKSF / NBKT loads)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Massive X.vst3", mxPreset1 },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Massive X.vst3", mxPreset2 },
        { "AudioUnit", "Massive X", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Battery 4.vst3", {} },
        { "AudioUnit", "Battery 4", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kontakt 8.vst3", {} },
        { "AudioUnit", "Kontakt 8", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kontakt 7.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Maschine 2.vst3", {} },
        { "AudioUnit", "Maschine 2", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Massive.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/FM8.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Reaktor 6.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Guitar Rig 7.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Raum.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Replika XT.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Supercharger GT.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Solid Bus Comp.vst3", {} },

        // Spectrasonics (multi-out flagships)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Omnisphere.vst3", {} },
        { "AudioUnit", "Omnisphere", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/StylusRMX.vst3", {} },
        { "AudioUnit", "Stylus RMX", {} },

        // Arturia V Collection
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Analog Lab V.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Acid V.vst3", {} },
        { "AudioUnit", "Acid V", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/CS-80 V4.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/DX7 V.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Jun-6 V.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Jup-8 V4.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Mini V4.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Prophet-5 V.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/KORG MS-20 V.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Augmented STRINGS.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/B-3 V2.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Mellotron V.vst3", {} },

        // UVI, reFX & u-he (all 3 formats!)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Falcon.vst3", {} },
        { "AudioUnit", "Falcon", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Nexus.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Zebralette3.vst3", {} },
        { "AudioUnit", "Zebralette3", {} },
        { "CLAP", "/Library/Audio/Plug-Ins/CLAP/u-he/Zebralette3.clap", {} },
        { "CLAP", "/Library/Audio/Plug-Ins/CLAP/u-he/TyrellN6.clap", {} },

        // Soundtoys (VST3 + AU)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Soundtoys/Decapitator.vst3", {} },
        { "AudioUnit", "Decapitator", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Soundtoys/EchoBoy.vst3", {} },
        { "AudioUnit", "EchoBoy", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Soundtoys/Crystallizer.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Soundtoys/EffectRack.vst3", {} },

        // iZotope (Mastering, Mixing, Vocals, Restoration, FX)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Ozone 11.vst3", {} },
        { "AudioUnit", "Ozone 11", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Neutron 4.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Nectar 4.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Neoverb.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Trash.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/VocalSynth 2.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/RX 10 Spectral De-noise.vst3", {} },

        // Audio Ease (with real .vstpreset & .aupreset!)
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Altiverb 8.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Indoor.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Speakerphone.vst3", spkVstPreset },
        { "AudioUnit", "Speakerphone", spkAuPreset },

        // Kilohearts, Cableguys, TAL, Unfiltered Audio
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Compressor.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Delay.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Reverb.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Distortion.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Ladder Filter.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Kickstart 2.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Unfiltered Audio BYOME.vst3", {} },
        { "VST3", "/Library/Audio/Plug-Ins/VST3/Unfiltered Audio LION.vst3", {} },

        // Open-Source CLAP Flagships (all 8 installed non-u-he + u-he above = 100% of CLAP suite)
        { "CLAP", userClap ("Surge XT.clap"), {} },
        { "CLAP", userClap ("Surge XT Effects.clap"), {} },
        { "CLAP", userClap ("Odin2.clap"), {} },
        { "CLAP", userClap ("Dexed.clap"), {} },
        { "CLAP", userClap ("CHOWTapeModel.clap"), {} },
        { "CLAP", userClap ("DragonflyHallReverb.clap"), {} },
        { "CLAP", userClap ("Airwindows Consolidated.clap"), {} },

        // Xfer Records & Steinberg (AudioUnit)
        { "AudioUnit", "Serum", {} },
        { "AudioUnit", "Retrologue", {} },
        { "AudioUnit", "Padshop", {} },
        { "AudioUnit", "HALion Sonic", {} },
        { "AudioUnit", "Groove Agent SE", {} },

        // Apple Built-in Audio Units
        { "AudioUnit", "AUDelay", {} },
        { "AudioUnit", "AUMatrixReverb", {} },
        { "AudioUnit", "AUSampler", {} }
    };

    torq::StringArray rows;
    int passed = 0, failed = 0, skipped = 0;

    for (size_t i = 0; i < targets.size(); ++i)
    {
        const auto& t = targets[i];
        torq::StringArray cmd;
        cmd.add (selfExecutable.getFullPathName());
        cmd.add ("--plugin-deep-one");
        cmd.add (t.format);
        cmd.add (t.pathOrName);
        if (t.presetPath.isNotEmpty())
        {
            cmd.add ("--preset");
            cmd.add (t.presetPath);
        }
        cmd.add ("--gui");

        torq::ChildProcess proc;
        if (! proc.start (cmd))
        {
            ++failed;
            rows.add ("FAIL|" + t.format + "|" + t.pathOrName + "|-|-|-|-|-|-|-|-|child failed to start");
            continue;
        }

        const bool finished = proc.waitForProcessToFinish (45000);
        if (! finished)
        {
            proc.kill();
            ++failed;
            const auto row = "FAIL|" + t.format + "|" + t.pathOrName + "|-|-|-|-|-|-|-|-|timeout (>30s)";
            rows.add (row);
            std::cout << "[" << (i + 1) << "/" << targets.size() << "] " << row << std::endl;
            continue;
        }

        const auto output = proc.readAllProcessOutput();
        const auto exitCode = proc.getExitCode();
        torq::String resultLine;
        for (const auto& line : torq::StringArray::fromLines (output))
            if (line.startsWith ("DEEP_RESULT|"))
                resultLine = line.fromFirstOccurrenceOf ("DEEP_RESULT|", false, false);

        if (resultLine.isEmpty())
        {
            ++failed;
            resultLine = "FAIL|" + t.format + "|" + t.pathOrName + "|-|-|-|-|-|-|-|-|crashed (exit " + torq::String ((int) exitCode) + ")";
        }
        else if (resultLine.startsWith ("PASS|") && exitCode != 0)
        {
            ++failed;
            resultLine = "FAIL|" + resultLine.fromFirstOccurrenceOf ("PASS|", false, false) + " [exit-crash " + torq::String ((int) exitCode) + "]";
        }
        else if (resultLine.startsWith ("PASS|"))
            ++passed;
        else if (resultLine.startsWith ("SKIP|"))
            ++skipped;
        else
            ++failed;

        rows.add (resultLine);
        std::cout << "[" << (i + 1) << "/" << targets.size() << "] " << resultLine << std::endl;
    }

    // End-to-end built-in Torqwave kit & patch audio checks on TorqCore (Battery 4 .nbkt, Maschine .mxgrp, Massive X .nksf)
    torq::StringArray kitRows;
    {
        const auto testDrumKit = [&] (const torq::String& kind, const torq::File& kitFile, bool isMaschine)
        {
            if (! kitFile.existsAsFile()) return;
            BuiltInEffects::BasicDrumsProcessor drums;
            drums.prepareToPlay (48000.0, 512);
            DrumKitImport::Plan plan;
            torq::String parseErr;
            if (isMaschine)
            {
                MaschineKit::Kit parsed;
                parseErr = MaschineKit::read (kitFile, parsed);
                if (parseErr.isNotEmpty()) { ++failed; kitRows.add ("FAIL|" + kind + "|" + kitFile.getFileName() + "|parse: " + parseErr); return; }
                plan = DrumKitImport::fromMaschine (parsed, kitFile);
            }
            else
            {
                BatteryKit::Kit parsed;
                parseErr = BatteryKit::read (kitFile, parsed);
                if (parseErr.isNotEmpty()) { ++failed; kitRows.add ("FAIL|" + kind + "|" + kitFile.getFileName() + "|parse: " + parseErr); return; }
                plan = DrumKitImport::fromBattery (parsed, kitFile);
            }
            DrumKitImport::place (plan);
            const auto applyErr = DrumKitImport::apply (drums, plan);
            if (applyErr.isNotEmpty()) { ++failed; kitRows.add ("FAIL|" + kind + "|" + kitFile.getFileName() + "|apply: " + applyErr); return; }

            torq::AudioBuffer<float> buf (2, 512);
            torq::MidiBuffer midi;
            float peak = 0.0f;
            bool finite = true;
            for (int b = 0; b < 24; ++b)
            {
                buf.clear();
                midi.clear();
                if (b == 0)
                    for (const auto& p : plan.pads)
                        midi.addEvent (torq::MidiMessage::noteOn (10, p.note, 0.9f), 0);
                drums.processBlock (buf, midi);
                for (int ch = 0; ch < 2; ++ch)
                    for (int s = 0; s < 512; ++s)
                    {
                        const float v = buf.getSample (ch, s);
                        if (! std::isfinite (v)) finite = false;
                        else peak = torq::jmax (peak, std::abs (v));
                    }
            }
            const bool ok = finite && peak > 0.01f;
            if (ok) ++passed; else ++failed;
            const auto line = torq::String (ok ? "PASS|" : "FAIL|") + kind + "|" + kitFile.getFileName()
                              + "|pads=" + torq::String ((int) plan.pads.size()) + "|peak=" + torq::String (peak, 4);
            kitRows.add (line);
            std::cout << "[KIT] " << line << std::endl;
        };

        testDrumKit ("Battery4-Import", torq::File ("/Users/Shared/Sierra Grove Library/Sounds/Battery Kits/Signature Kit.nbkt"), false);
        testDrumKit ("Battery4-Import", torq::File ("/Users/Shared/Sierra Grove Library/Sounds/Battery Kits/Bookoo Kit.nbkt"), false);
        testDrumKit ("Battery4-Import", torq::File ("/Users/Shared/Sierra Grove Library/Sounds/Battery Kits/Sierra Grove Kicks Kit 1.nbkt"), false);
        testDrumKit ("Maschine-Import", torq::File ("/Users/Shared/Sierra Grove Library/Groups/Kits/Signature Kit.mxgrp"), true);
        testDrumKit ("Maschine-Import", torq::File ("/Users/Shared/Sierra Grove Library/Groups/Kits/Advice Kit.mxgrp"), true);
        testDrumKit ("Maschine-Import", torq::File ("/Users/Shared/Sierra Grove Library/Groups/Kits/Jammore Kit.mxgrp"), true);

        const torq::File mxDir ("/Users/Shared/Massive X Factory Library/Presets");
        if (mxDir.isDirectory())
        {
            const auto mxFiles = mxDir.findChildFiles (torq::File::findFiles, true, "*.nksf");
            for (int i = 0; i < torq::jmin (3, mxFiles.size()); ++i)
            {
                const auto res = MassiveXImport::importFile (mxFiles[i]);
                BuiltInEffects::BasicSynthProcessor synth;
                synth.prepareToPlay (48000.0, 512);
                const bool applied = res.ok && MassiveXImport::applyToSynth (synth, res);
                torq::AudioBuffer<float> buf (2, 512);
                torq::MidiBuffer midi;
                float peak = 0.0f;
                bool finite = true;
                for (int b = 0; b < 24; ++b)
                {
                    buf.clear();
                    midi.clear();
                    if (b == 0)
                        for (int n : { 48, 55, 60 }) midi.addEvent (torq::MidiMessage::noteOn (1, n, 0.9f), 0);
                    synth.processBlock (buf, midi);
                    for (int ch = 0; ch < 2; ++ch)
                        for (int s = 0; s < 512; ++s)
                        {
                            const float v = buf.getSample (ch, s);
                            if (! std::isfinite (v)) finite = false;
                            else peak = torq::jmax (peak, std::abs (v));
                        }
                }
                const bool ok = applied && finite && peak > 0.005f;
                if (ok) ++passed; else ++failed;
                const auto line = torq::String (ok ? "PASS|" : "FAIL|") + "MassiveX-Import|" + mxFiles[i].getFileName()
                                  + "|peak=" + torq::String (peak, 4);
                kitRows.add (line);
                std::cout << "[KIT] " << line << std::endl;
            }
        }
    }

    torq::StringArray out;
    out.add ("Deep Plugin & Kit Torture Sweep: " + torq::String (passed) + " passed, "
             + torq::String (failed) + " failed, " + torq::String (skipped) + " skipped");
    out.add ({});
    out.add ("Plugins:");
    for (const auto& r : rows) out.add ("  " + r);
    out.add ({});
    out.add ("Built-in Kit & Patch Importers:");
    for (const auto& r : kitRows) out.add ("  " + r);

    report.replaceWithText (out.joinIntoString ("\n") + "\n");
    std::cout << out[0] << std::endl;
    return failed;
}
