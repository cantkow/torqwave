#pragma once

#include <torq/TorqHeader.h>

/** Tests for 0.24.0 features: Akai MPC (.xpm) Drum & Keygroup import, SoundFont 2 (.sf2) import,
    Frequency Shifter (Hilbert SSB + Ring Mod), Shimmer Delay (granular pitch-shifted feedback),
    Vocoder, Spectral Freeze, Grand-Staff Score / Notation window, and Zero Telemetry invariant. */
void runRelease024Tests();

/** Validates a list of real local Massive X (.nksf) preset files (returns 0 if all pass). */
int runMassiveXFiles (const torq::StringArray& files);

/** 1:1 A/B comparison harness: loads each .nksf preset into both the locally installed Massive X VST3
    and Torqwave Synth (via MassiveXImport), renders identical MIDI notes to WAVs in outDir, and reports
    perceptual spectral/loudness/pitch distance via Decrypt::distance. */
int runMassiveXCompare (const torq::StringArray& files, const torq::File& outDir);

/** Renders @2x retina guide screenshots for 0.24.0 (guide-score.png) into <folder>. */
void saveRelease024Pictures (const torq::File& folder);
