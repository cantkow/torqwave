#include "AdmBwf.h"
#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > 512u * 1024u)
        return 0;

    // 1. Fuzz full RIFF/RF64/BW64 + ds64 + fmt + bext + dbmd + chna + axml validation
    //    across permissive, strict Dolby Atmos v1.1, and ITU-R BS.2076-3 profiles
    const auto rPerm  = AdmBwf::validateBytes (data, size, AdmBwf::ValidationProfile::permissive);
    const auto rDolby = AdmBwf::validateBytes (data, size, AdmBwf::ValidationProfile::dolbyAtmosV1_1);
    const auto rItu   = AdmBwf::validateBytes (data, size, AdmBwf::ValidationProfile::ituBs2076_3);
    (void) rPerm.ok;
    (void) rDolby.ok;
    (void) rItu.ok;

    // 2. Fuzz raw binary chna parser directly
    int numTracks = 0;
    std::vector<AdmBwf::ChnaEntry> entries;
    (void) AdmBwf::parseChna (data, size, numTracks, entries);

    // 3. Fuzz EBU Tech 3285 Suppl. 6 dbmd framing/checksum validator directly
    (void) AdmBwf::validateDbmdChunk (data, size, nullptr);

    // 4. Fuzz ADM timecode parser (including S-fractional and plain decimal forms)
    const size_t tlen = size < 64 ? size : 64;
    const torq::String timeStr (std::string (reinterpret_cast<const char*> (data), tlen));
    (void) AdmBwf::parseAdmTime (timeStr);

    return 0;
}
