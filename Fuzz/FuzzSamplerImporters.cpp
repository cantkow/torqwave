#include "MpcKit.h"
#include "Sf2Import.h"
#include "SfzImport.h"

#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 2 || size > (2u << 20))
        return 0;

    const uint8_t selector = data[0] % 3u;
    const uint8_t* payload = data + 1;
    const size_t payloadSize = size - 1;

    switch (selector)
    {
        case 0:
        {
            (void) Sf2Import::parse (payload, payloadSize, 0);
            break;
        }
        case 1:
        {
            const torq::String text (std::string (reinterpret_cast<const char*> (payload), payloadSize));
            (void) SfzImport::parse (text, torq::File());
            break;
        }
        default:
        {
            const torq::String text (std::string (reinterpret_cast<const char*> (payload), payloadSize));
            MpcKit::Program prog;
            (void) MpcKit::parse (text, prog);
            break;
        }
    }

    return 0;
}
