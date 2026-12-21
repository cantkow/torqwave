#include "DawProjectImport.h"
#include "FlpImport.h"
#include "PluginImportHelper.h"
#include "SfzImport.h"

#include <tq/Deflate.h>
#include <tq/Midi.h>
#include <tq/WireFormat.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace
{
    int gFailures = 0;

    void check (bool cond, const char* name, const std::string& detail = {})
    {
        if (cond)
        {
            std::printf ("[PASS] %s\n", name);
        }
        else
        {
            ++gFailures;
            std::printf ("[FAIL] %s%s%s\n", name, detail.empty() ? "" : " : ", detail.c_str());
        }
    }

    // Write a minimal valid 16-bit mono 48kHz PCM WAV (64 frames of silence)
    void writeTinyWav (const std::filesystem::path& path)
    {
        constexpr uint32_t sampleRate = 48000;
        constexpr uint16_t channels = 1;
        constexpr uint16_t bitsPerSample = 16;
        constexpr uint32_t numFrames = 64;
        constexpr uint32_t dataBytes = numFrames * channels * (bitsPerSample / 8);
        constexpr uint32_t riffSize = 36 + dataBytes;
        constexpr uint32_t byteRate = sampleRate * channels * (bitsPerSample / 8);
        constexpr uint16_t blockAlign = channels * (bitsPerSample / 8);

        std::vector<uint8_t> wav (44 + dataBytes, 0);
        std::memcpy (wav.data() + 0, "RIFF", 4);
        std::memcpy (wav.data() + 4, &riffSize, 4);
        std::memcpy (wav.data() + 8, "WAVE", 4);
        std::memcpy (wav.data() + 12, "fmt ", 4);
        const uint32_t fmtSize = 16;
        const uint16_t audioFmt = 1;
        std::memcpy (wav.data() + 16, &fmtSize, 4);
        std::memcpy (wav.data() + 20, &audioFmt, 2);
        std::memcpy (wav.data() + 22, &channels, 2);
        std::memcpy (wav.data() + 24, &sampleRate, 4);
        std::memcpy (wav.data() + 28, &byteRate, 4);
        std::memcpy (wav.data() + 32, &blockAlign, 2);
        std::memcpy (wav.data() + 34, &bitsPerSample, 2);
        std::memcpy (wav.data() + 36, "data", 4);
        std::memcpy (wav.data() + 40, &dataBytes, 4);

        std::ofstream f (path, std::ios::binary);
        f.write (reinterpret_cast<const char*> (wav.data()), static_cast<std::streamsize> (wav.size()));
    }

    void writeText (const std::filesystem::path& path, const std::string& content)
    {
        std::ofstream f (path, std::ios::binary);
        f.write (content.data(), static_cast<std::streamsize> (content.size()));
    }

    void testDawProjectZipUnderflowRejected()
    {
        const std::string xml = "<?xml version=\"1.0\"?><Project version=\"1.0\"><Structure/><Arrangement/></Project>";
        tq::ZipArchive::Builder b;
        b.addEntry ("project.xml",
                    std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (xml.data()), xml.size()),
                    false);
        const std::string dummy = "audio";
        b.addEntry ("audio/kick.wav",
                    std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (dummy.data()), dummy.size()),
                    false);
        auto zip = b.build();

        // Patch Central Directory uncompressedSize of "audio/kick.wav" to 3 GiB (0xC0000000).
        // Previously this underflowed (maxZipTotalBytes - e.uncompressedSize) on uint64_t and bypassed the 2 GiB cap.
        bool patched = false;
        for (size_t i = 0; i + 46 < zip.size(); ++i)
        {
            if (zip[i] == 0x50 && zip[i + 1] == 0x4b && zip[i + 2] == 0x01 && zip[i + 3] == 0x02)
            {
                const uint16_t nameLen = static_cast<uint16_t> (zip[i + 28]) | (static_cast<uint16_t> (zip[i + 29]) << 8);
                if (i + 46 + nameLen <= zip.size())
                {
                    const std::string name (reinterpret_cast<const char*> (zip.data() + i + 46), nameLen);
                    if (name == "audio/kick.wav")
                    {
                        const uint32_t threeGiB = 0xC0000000u;
                        std::memcpy (zip.data() + i + 24, &threeGiB, 4);
                        patched = true;
                    }
                }
            }
        }
        check (patched, "dawproject_zip_bomb_fixture_patched");

        auto parsed = DawProjectImport::parseArchiveBuffer (zip);
        check (! parsed.ok() && parsed.error.containsIgnoreCase ("uncompressed size"),
               "dawproject_zip_3gib_underflow_rejected",
               parsed.error.toStdString());
    }

    void testDawProjectBenignArchiveAccepted()
    {
        const std::string xml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<Project version=\"1.0\">"
            "<Application name=\"Test\" version=\"1.0\"/>"
            "<Transport><Tempo value=\"120\" unit=\"bpm\"/></Transport>"
            "<Structure><Track id=\"t1\" name=\"Audio 1\" contentType=\"audio\"><Channel id=\"c1\" role=\"regular\"/></Track></Structure>"
            "<Arrangement id=\"a1\"><Lanes timeUnit=\"beats\"/></Arrangement>"
            "</Project>";
        tq::ZipArchive::Builder b;
        b.addEntry ("project.xml",
                    std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (xml.data()), xml.size()),
                    false);
        const auto zip = b.build();
        auto parsed = DawProjectImport::parseArchiveBuffer (zip);
        check (parsed.ok(), "dawproject_benign_archive_parity", parsed.error.toStdString());
    }

    void testDawProjectTraversalAndSymlinkBlocked (const std::filesystem::path& tmp)
    {
        const auto extractDir = tmp / "daw_extract";
        std::filesystem::create_directories (extractDir);

        const auto outsideWav = tmp / "outside_secret.wav";
        writeTinyWav (outsideWav);
        const auto okWav = extractDir / "legit.wav";
        writeTinyWav (okWav);

        const auto symlinkWav = extractDir / "escape_link.wav";
        std::error_code ec;
        std::filesystem::create_symlink (outsideWav, symlinkWav, ec);

        torq::AudioFormatManager formats;
        formats.registerBasicFormats();

        DawProjectImport::DawProjectData proj;
        proj.tempo = 120.0;
        DawProjectImport::DawTrack tr;
        tr.id = "t1";
        tr.name = "Audio";
        tr.hasAudioContent = true;
        tr.hasChannel = true;
        tr.channel.id = "c1";
        tr.channel.role = DawProjectImport::MixerRole::regular;
        proj.tracks.push_back (tr);

        auto addClip = [&] (const std::string& name, const std::string& path)
        {
            DawProjectImport::DawClip c;
            c.trackId = "t1";
            c.name = name;
            c.isAudio = true;
            c.audioPath = path;
            c.audioExternal = false;
            c.time = 0.0;
            c.duration = 1.0;
            c.hasDuration = true;
            proj.clips.push_back (c);
        };

        // 3 attack clips + 1 benign clip inside extractDir
        addClip ("traversal", "../outside_secret.wav");
        addClip ("absolute", outsideWav.string());
        addClip ("symlink", "escape_link.wav");
        addClip ("legit", "legit.wav");

        DawProjectImport::Options opts;
        opts.sampleRate = 48000.0;
        opts.allowExternalDiskPaths = false;

        auto built = DawProjectImport::buildSession (
            proj, {}, torq::File (extractDir), torq::File(), formats, opts);

        check (built.report.audioClipsPlaced == 1 && built.report.missingSamples.size() == 3,
               "dawproject_audio_traversal_abs_symlink_blocked",
               "placed=" + std::to_string (built.report.audioClipsPlaced)
               + " missing=" + std::to_string (built.report.missingSamples.size()));
    }

    void testFlpUntrustedAbsolutePathBlocked (const std::filesystem::path& tmp)
    {
        const auto outsideWav = tmp / "flp_outside.wav";
        writeTinyWav (outsideWav);

        torq::AudioFormatManager formats;
        formats.registerBasicFormats();

        FlpImport::FlpProject proj;
        proj.tempo = 128.0;
        FlpImport::FlpChannel ch;
        ch.index = 0;
        ch.type = FlpImport::ChannelType::sampler;
        ch.name = "AttackSample";
        ch.samplePath = outsideWav.string();
        proj.channels.push_back (ch);

        FlpImport::Options opts;
        opts.sampleRate = 48000.0;

        // buildSession passes allowHostFlScan = false; absolute host path MUST NOT be read
        auto built = FlpImport::buildSession (proj, torq::File(), formats, opts);
        check (built.report.samplesResolved == 0 && ! built.report.missingSamples.isEmpty(),
               "flp_untrusted_absolute_host_path_blocked",
               "resolved=" + std::to_string (built.report.samplesResolved));
    }

    void testSfzTraversalAbsoluteAndSymlinkBlocked (const std::filesystem::path& tmp)
    {
        const auto sfzDir = tmp / "sfz_root";
        std::filesystem::create_directories (sfzDir);

        const auto outsideWav = tmp / "sfz_outside.wav";
        writeTinyWav (outsideWav);
        const auto insideWav = sfzDir / "kick.wav";
        writeTinyWav (insideWav);

        const auto symlinkWav = sfzDir / "sym_escape.wav";
        std::error_code ec;
        std::filesystem::create_symlink (outsideWav, symlinkWav, ec);

        const std::string sfzText =
            "<region> key=60 sample=../sfz_outside.wav\n"
            "<region> key=61 sample=" + outsideWav.string() + "\n"
            "<region> key=62 sample=sym_escape.wav\n"
            "<region> key=63 sample=kick.wav\n";

        auto res = SfzImport::parse (sfzText, torq::File (sfzDir));
        check (res.zones.size() == 1 && res.missingSamples == 3,
               "sfz_traversal_abs_symlink_blocked",
               "zones=" + std::to_string (res.zones.size())
               + " missing=" + std::to_string (res.missingSamples));
    }

    void testVst2PackU32WrapRejected()
    {
        // Crafted TQ2C header with payloadLen = 0xFFFFFFFE:
        // Previously 24u + payloadLen wrapped modulo 2^32 to 22 <= 24 and attempted a 4 GiB over-read/OOM.
        std::vector<uint8_t> crafted (24, 0);
        std::memcpy (crafted.data(), "TQ2C", 4);
        const uint32_t one = 1u;
        const uint32_t badLen = 0xFFFFFFFEu;
        std::memcpy (crafted.data() + 16, &one, 4);
        std::memcpy (crafted.data() + 20, &badLen, 4);

        torq::PluginDescription desc;
        desc.pluginFormatName = "VST2";
        desc.uniqueId = 0x54515632;

        const auto out = PluginImportHelper::packVst2FxbOrFxp (desc, crafted);
        check (out.size() == crafted.size() && std::memcmp (out.data(), "TQ2C", 4) == 0,
               "plugin_import_tq2c_u32_wrap_rejected",
               "out.size=" + std::to_string (out.size()));
    }

    void testMidiU32WrapRejected()
    {
        // Crafted MThd with hdrLen = 0xFFFFFFFA (8 + hdrLen wrapped to 2 in uint32_t)
        const std::vector<uint8_t> badHdr = {
            'M', 'T', 'h', 'd', 0xFF, 0xFF, 0xFF, 0xFA,
            0x00, 0x01, 0x00, 0x01, 0x01, 0xE0
        };
        tq::MidiFile mf;
        check (! mf.readFromMemory (badHdr), "midi_u32_hdrlen_wrap_rejected");

        // Valid MThd followed by unknown chunk with skip = 0xFFFFFFF8 (8 + skip wrapped to 0 in uint32_t)
        const std::vector<uint8_t> badSkip = {
            'M', 'T', 'h', 'd', 0x00, 0x00, 0x00, 0x06,
            0x00, 0x01, 0x00, 0x02, 0x01, 0xE0,
            'X', 'X', 'X', 'X', 0xFF, 0xFF, 0xFF, 0xF8
        };
        tq::MidiFile mf2;
        check (! mf2.readFromMemory (badSkip) && mf2.tracks.empty(),
               "midi_u32_skip_wrap_bounded");
    }

    void testWireFormatLegacyB64OomPrefixRejected()
    {
        // Malformed size prefix claiming 256 MiB from a 4-char payload must fail before allocating.
        const auto dec = tq::WireFormat::decodeLegacyBase64 ("268435456.AAAA");
        check (! dec.has_value(), "wireformat_legacy_b64_oom_prefix_rejected");
    }
}

int main()
{
    const auto tmp = std::filesystem::temp_directory_path() / "torqwave_sec_invariants";
    std::error_code ec;
    std::filesystem::remove_all (tmp, ec);
    std::filesystem::create_directories (tmp, ec);

    testDawProjectZipUnderflowRejected();
    testDawProjectBenignArchiveAccepted();
    testDawProjectTraversalAndSymlinkBlocked (tmp);
    testFlpUntrustedAbsolutePathBlocked (tmp);
    testSfzTraversalAbsoluteAndSymlinkBlocked (tmp);
    testVst2PackU32WrapRejected();
    testMidiU32WrapRejected();
    testWireFormatLegacyB64OomPrefixRejected();

    std::filesystem::remove_all (tmp, ec);

    if (gFailures > 0)
    {
        std::printf ("Security invariants FAILED (%d failures)\n", gFailures);
        return 1;
    }
    std::printf ("All Torqwave security invariant contracts PASSED (0 failures)\n");
    return 0;
}
