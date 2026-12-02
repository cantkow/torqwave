#pragma once

#include <torq/TorqHeader.h>

class AudioEngine;

void runPatternEditorTests (AudioEngine&);
void savePatternEditorSnapshots (AudioEngine&, const torq::File& folder);
