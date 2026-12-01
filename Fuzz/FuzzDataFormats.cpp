#include "tq/Deflate.h"
#include "tq/ImageCodec.h"
#include "tq/Json.h"
#include "tq/Midi.h"
#include "tq/Turtle.h"
#include "tq/Xml.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size < 2 || size > (2u << 20))
        return 0;

    const uint8_t selector = data[0] % 8u;
    const std::span<const uint8_t> payload (data + 1, size - 1);
    const std::string_view text (reinterpret_cast<const char*> (payload.data()), payload.size());
    std::string err;

    switch (selector)
    {
        case 0:
        {
            (void) tq::inflateRaw (payload, &err);
            (void) tq::inflateZlib (payload, &err);
            break;
        }
        case 1:
        {
            if (auto zip = tq::ZipArchive::open (payload, &err))
            {
                const size_t n = std::min<size_t> (zip->entries().size(), 4u);
                for (size_t i = 0; i < n; ++i)
                {
                    if (zip->entries()[i].uncompressedSize <= (1u << 20))
                        (void) zip->extract (i, &err);
                }
            }
            break;
        }
        case 2:
        {
            (void) tq::decodePng (payload, &err);
            break;
        }
        case 3:
        {
            (void) tq::decodeJpeg (payload, &err);
            break;
        }
        case 4:
        {
            if (auto xml = tq::XmlElement::parse (text, &err))
                (void) xml->toString (false, 0);
            break;
        }
        case 5:
        {
            if (auto json = tq::JsonValue::parse (text, &err))
                (void) json->toString (0);
            break;
        }
        case 6:
        {
            tq::RdfGraph graph;
            (void) graph.parseTurtle (text, "http://example.org/fuzz/", &err);
            break;
        }
        default:
        {
            tq::MidiFile midi;
            if (midi.readFromMemory (payload))
                midi.convertTimestampTicksToSeconds();
            break;
        }
    }

    return 0;
}
