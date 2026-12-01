#include "BatteryKit.h"
#include "MaschineKit.h"
#include "MassiveXImport.h"

#include <algorithm>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 2 || size > (2u << 20))
        return 0;

    const uint8_t selector = data[0] % 4u;
    const uint8_t* payload = data + 1;
    const size_t payloadSize = size - 1;

    switch (selector)
    {
        case 0:
        {
            MaschineKit::Kit kit;
            (void) MaschineKit::read (payload, payloadSize, kit);
            for (const auto& s : kit.sounds)
                for (const auto& m : s.modules)
                    for (const auto& z : m.zones)
                        (void) MaschineKit::isSafeRelativePath (z.relativePath);
            break;
        }
        case 1:
        {
            // Pass an explicit non-existent folder so fuzzing never touches host Massive X files.
            (void) MassiveXImport::importMemory (payload, payloadSize, torq::File ("/nonexistent_fuzz_wt"));
            break;
        }
        case 2:
        {
            BatteryKit::Kit kit;
            (void) BatteryKit::read (payload, payloadSize, kit);
            break;
        }
        default:
        {
            if (payloadSize >= 2)
            {
                const size_t targetOut = std::min<size_t> (static_cast<size_t> (payload[0]) * 64u + payload[1], 65536u);
                torq::MemoryBlock out;
                (void) BatteryKit::unpack (payload + 2, payloadSize - 2, out, targetOut);
            }
            break;
        }
    }

    return 0;
}
