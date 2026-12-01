#pragma once

class AudioEngine;

/** Clean-room compliance tests for BS.2051-3 layouts, BS.2127-1 Cartesian & Polar rendering,
    block-size invariance, audio bug fixes, BS.1770-5 loudness, and session/UI/engine integration. */
void runSpatialRenderComplianceTests (AudioEngine& engine);
