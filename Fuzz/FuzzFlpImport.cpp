#include "FlpImport.h"

#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > (512u * 1024u))
        return 0;

    static torq::AudioFormatManager formats;

    auto parsed = FlpImport::parseBuffer (std::span<const uint8_t> (data, size));
    if (parsed.ok())
    {
        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        // Pass empty sourceDir / extraSampleFolder so fuzzing never touches host disk.
        auto built = FlpImport::buildSession (parsed.project, torq::File(), formats, opts);
        (void) built.report.summaryText();
    }

    return 0;
}
