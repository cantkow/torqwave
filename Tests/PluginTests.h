#pragma once

#include "../Source/AudioEngine.h"

/** Third-party VST3 and Audio Unit hosting through the built app: the scan worker's load-and-play
    check, a broken plug-in marked not working without a prompt, and real plug-ins processing audio
    in the rack. */
void runPluginTests (AudioEngine&);

/** Scans every plug-in on this machine the way the app does and writes a report (opt-in: it takes
    a while, and some plug-ins open licence windows). Returns the number not working. */
int runPluginSweep (AudioEngine&, const torq::File& report);

/** Isolated single-plugin deep torture worker: instantiate, optional preset/kit load, rich audio +
    MIDI render with finite & RMS check, state save/restore round-trip, and optional native GUI
    create/paint/resize/teardown. Prints a DEEP_RESULT|... line. */
int runDeepPluginOne (const torq::String& formatName, const torq::String& target,
                      const torq::File& presetFile, bool testGui);

/** Runs isolated deep real-world torture tests across 50+ flagship commercial VST3, AU, and CLAP
    instruments, drum machines, samplers, and FX (including real presets/kits and native custom UI
    editors) plus end-to-end built-in Battery 4 / Maschine / Massive X kit audio playback, writing
    a structured report. Returns the number of failures. */
int runDeepPluginSweep (const torq::File& report, const torq::File& selfExecutable);
