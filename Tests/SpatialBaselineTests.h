#pragma once

class AudioEngine;

/** Reference render and export hashes for ADM / spatial compliance work.
    - Group A (FROZEN): stereo, 5.1, 7.1 renders and non-BW64 multichannel WAV output.
      Must remain bit-identical across the entire compliance effort.
    - Group B (TRACKED): 3D spatial renders (7.1.2, 7.1.4, 9.1.6, stereo, 5.1, 7.1,
      binaural off/near/mid/far) and ADM BWF exports (bed only, bed + 4 objects,
      bed + 118 objects). Changes are permitted only when annotated with a finding ID. */
void runSpatialBaselineTests (AudioEngine& engine);
