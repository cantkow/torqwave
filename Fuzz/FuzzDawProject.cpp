#include "DawProjectImport.h"
#include "PluginImportHelper.h"

#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0 || size > (512u * 1024u))
        return 0;

    static torq::AudioFormatManager formats;
    const std::span<const uint8_t> span (data, size);

    DawProjectImport::Options opts;
    opts.sampleRate = 48000.0;
    opts.allowExternalDiskPaths = false;

    // 1. Fuzz full .dawproject ZIP archive pipeline (no disk I/O)
    auto zipParsed = DawProjectImport::parseArchiveBuffer (span);
    if (zipParsed.ok())
    {
        auto built = DawProjectImport::buildSession (
            zipParsed.project, zipParsed.embeddedStates, torq::File(), torq::File(), formats, opts);
        (void) built.report.summaryText();
    }

    // 2. Fuzz raw project.xml parser directly for deep XML coverage
    auto xmlParsed = DawProjectImport::parseXmlBuffer (span);
    if (xmlParsed.ok())
    {
        auto built = DawProjectImport::buildSession (
            xmlParsed.project, {}, torq::File(), torq::File(), formats, opts);
        (void) built.report.summaryText();
    }

    // 3. Fuzz PluginImportHelper state packers directly
    torq::PluginDescription desc;
    desc.pluginFormatName = "VST2";
    desc.uniqueId = 0x54515632;
    (void) PluginImportHelper::packVst3Preset ("00112233445566778899AABBCCDDEEFF", span);
    (void) PluginImportHelper::packVst2FxbOrFxp (desc, span);

    return 0;
}
