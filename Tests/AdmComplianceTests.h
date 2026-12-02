#pragma once

class AudioEngine;

/** Clean-room compliance verification suite for BW64/RF64/BWF containers, ITU-R BS.2076-3 ADM,
    ITU-R BS.2094-2 Common Definitions, Dolby Atmos Master ADM Profile v1.1, and BS.1770-5 5.1 QC. */
void runAdmComplianceTests (AudioEngine& engine);
