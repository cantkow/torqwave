#pragma once

class AudioEngine;

/** Instruments played offline: pitches, phrases, their MIDI, the basic synth and rendering. */
void runInstrumentTests (AudioEngine&, bool includeSynthSuites = true);
