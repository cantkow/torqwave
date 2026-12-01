#include "AdmBwf.h"
#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > 512u * 1024u)
        return 0;

    // 1. Fuzz full RIFF/RF64/BW64 + ds64 + fmt + chna + axml ADM BWF validation
    const auto report = AdmBwf::validateBytes (data, size);
    (void) report.ok;

    // 2. Fuzz raw binary chna parser directly
    int numTracks = 0;
    std::vector<AdmBwf::ChnaEntry> entries;
    (void) AdmBwf::parseChna (data, size, numTracks, entries);

    // 3. Fuzz ADM timecode parser on short prefix
    const size_t tlen = size < 48 ? size : 48;
    const torq::String timeStr (std::string (reinterpret_cast<const char*> (data), tlen));
    (void) AdmBwf::parseAdmTime (timeStr);

    return 0;
}
