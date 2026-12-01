#include "Markers.h"

#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 2 || size > (1u << 20))
        return 0;

    const uint8_t selector = data[0] % 3u;
    const std::string text (reinterpret_cast<const char*> (data + 1), size - 1);
    const torq::String s (text);

    switch (selector)
    {
        case 0:
        {
            if (auto markers = MarkerEdits::fromCsv (s, 48000.0, 4800000))
            {
                (void) MarkerEdits::toCsv (*markers, 48000.0);
                (void) MarkerEdits::toMetadata (*markers);
            }
            break;
        }
        case 1:
        {
            torq::StringPairArray meta;
            size_t pos = 0;
            int idx = 0;
            while (pos < text.size() && idx < 32)
            {
                const size_t nl = text.find ('\n', pos);
                const std::string line = (nl == std::string::npos) ? text.substr (pos) : text.substr (pos, nl - pos);
                const size_t eq = line.find ('=');
                if (eq != std::string::npos)
                    meta.set (torq::String (line.substr (0, eq)), torq::String (line.substr (eq + 1)));
                if (nl == std::string::npos) break;
                pos = nl + 1;
                ++idx;
            }
            (void) MarkerEdits::fromMetadata (meta, 4800000);
            break;
        }
        default:
        {
            if (auto xml = torq::parseXML (s))
                (void) xml->toString();
            break;
        }
    }

    return 0;
}
