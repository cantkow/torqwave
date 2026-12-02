// Generates valid minimal seed corpora for all Torqwave fuzz targets using TorqCore + Torqwave's
// own encoders (zero binary fixtures committed to git).

#include "AdmBwf.h"
#include "BatteryKit.h"
#include "Markers.h"
#include "MaschineKit.h"
#include "MpcKit.h"
#include "Sf2Import.h"

#include "tq/AudioFormats.h"
#include "tq/Deflate.h"
#include "tq/ImageCodec.h"
#include "tq/Json.h"
#include "tq/Midi.h"
#include "tq/Xml.h"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <vector>

#ifdef TORQWAVE_FUZZ_STANDALONE_COV
extern "C" void __sanitizer_cov_trace_pc_guard_init (uint32_t*, uint32_t*) {}
extern "C" void __sanitizer_cov_trace_pc_guard (uint32_t*) {}
#endif

namespace fs = std::filesystem;

namespace
{
    void writeFile (const fs::path& p, const void* data, size_t size)
    {
        fs::create_directories (p.parent_path());
        std::ofstream f (p, std::ios::binary);
        f.write (reinterpret_cast<const char*> (data), static_cast<std::streamsize> (size));
    }

    void writePrefixed (const fs::path& p, uint8_t selector, const void* data, size_t size)
    {
        std::vector<uint8_t> buf;
        buf.reserve (size + 1);
        buf.push_back (selector);
        const auto* b = static_cast<const uint8_t*> (data);
        buf.insert (buf.end(), b, b + size);
        writeFile (p, buf.data(), buf.size());
    }

    void writePrefixedText (const fs::path& p, uint8_t selector, const std::string& text)
    {
        writePrefixed (p, selector, text.data(), text.size());
    }

    std::vector<uint8_t> readBytes (const fs::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        if (! f) return {};
        f.seekg (0, std::ios::end);
        const auto n = f.tellg();
        if (n <= 0) return {};
        std::vector<uint8_t> out (static_cast<size_t> (n));
        f.seekg (0, std::ios::beg);
        f.read (reinterpret_cast<char*> (out.data()), n);
        return out;
    }

    void generateAudioSeeds (const fs::path& dir)
    {
        const fs::path tmpDir = dir / "_tmp";
        fs::create_directories (tmpDir);

        constexpr int kFrames = 256;
        std::vector<float> ch0 (kFrames), ch1 (kFrames);
        for (int i = 0; i < kFrames; ++i)
        {
            const float v = 0.25f * std::sin (2.0f * 3.14159265f * 440.0f * i / 48000.0f);
            ch0[i] = v;
            ch1[i] = -v;
        }
        const float* ptrs[2] = { ch0.data(), ch1.data() };

        tq::AudioWriteOptions opt;
        opt.sampleRate = 48000.0;
        opt.numChannels = 2;
        opt.bitsPerSample = 16;

        auto makeAudioSeed = [&] (uint8_t selector, const std::unique_ptr<tq::AudioCodec>& codec, const std::string& name)
        {
            const fs::path tmp = tmpDir / name;
            if (auto w = codec->createFileWriter (tmp, opt))
            {
                (void) w->write (ptrs, kFrames);
                (void) w->finalize();
            }
            const auto bytes = readBytes (tmp);
            if (! bytes.empty())
                writePrefixed (dir / (name + ".seed"), selector, bytes.data(), bytes.size());
        };

        makeAudioSeed (0, tq::createWavCodec(),  "sine.wav");
        makeAudioSeed (0, tq::createWavCodec(),  "sine.bw64");
        makeAudioSeed (1, tq::createAiffCodec(), "sine.aiff");
        makeAudioSeed (2, tq::createFlacCodec(), "sine.flac");

        // Minimal OggS page capture header
        const std::string fakeOgg = "OggS\x00\x02\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x1e\x01vorbis";
        writePrefixed (dir / "page.ogg.seed", 3, fakeOgg.data(), fakeOgg.size());

        std::error_code ec;
        fs::remove_all (tmpDir, ec);
    }

    void generateDataSeeds (const fs::path& dir)
    {
        const std::string sample = "Torqwave clean-room TorqCore fuzz seed 0123456789 repeated repeated repeated!";
        const std::span<const uint8_t> sampleSpan (reinterpret_cast<const uint8_t*> (sample.data()), sample.size());

        const auto z = tq::deflateZlib (sampleSpan);
        writePrefixed (dir / "zlib.seed", 0, z.data(), z.size());

        tq::ZipArchive::Builder zb;
        zb.addEntry ("hello.txt", sampleSpan, true);
        zb.addEntry ("raw.bin", sampleSpan, false);
        const auto zip = zb.build();
        writePrefixed (dir / "archive.zip.seed", 1, zip.data(), zip.size());

        tq::ImageBuffer img;
        img.width = 8;
        img.height = 8;
        img.rgba.resize (8 * 8 * 4);
        for (size_t i = 0; i < img.rgba.size(); ++i)
            img.rgba[i] = static_cast<uint8_t> ((i * 37u) & 0xffu);

        const auto png = tq::encodePng (img, true);
        writePrefixed (dir / "tiny.png.seed", 2, png.data(), png.size());

        const auto jpg = tq::encodeJpeg (img, 85);
        writePrefixed (dir / "tiny.jpg.seed", 3, jpg.data(), jpg.size());

        writePrefixedText (dir / "doc.xml.seed", 4,
            "<?xml version=\"1.0\"?><TORQWAVE version=\"0.25.0\"><TRACK name=\"Lead\" vol=\"0.8\"/></TORQWAVE>");

        writePrefixedText (dir / "doc.json.seed", 5,
            "{\"name\":\"Torqwave\",\"version\":\"0.25.0\",\"tracks\":[1,2,3],\"ok\":true}");

        writePrefixedText (dir / "lv2.ttl.seed", 6,
            "@prefix lv2: <http://lv2plug.in/ns/lv2core#> .\n<http://example.org/g> a lv2:Plugin ; lv2:name \"Gain\" .\n");

        tq::MidiFile mf;
        mf.ticksPerQuarterNote = 480;
        tq::MidiFile::Track tr;
        tr.events.push_back (tq::MidiMessage::noteOn (1, 60, uint8_t (100)));
        tr.events.back().setTimeStamp (0.0);
        tr.events.push_back (tq::MidiMessage::noteOff (1, 60, uint8_t (0)));
        tr.events.back().setTimeStamp (480.0);
        mf.tracks.push_back (std::move (tr));
        const auto midi = mf.writeToMemory();
        writePrefixed (dir / "clip.mid.seed", 7, midi.data(), midi.size());
    }

    void generateTrueTypeSeeds (const fs::path& dir)
    {
        // Minimal valid-looking sfnt header seed (plus copy a small system TTF if available).
        const uint8_t minimalSfnt[12] = { 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00 };
        writeFile (dir / "minimal.ttf.seed", minimalSfnt, sizeof (minimalSfnt));

        const char* candidates[] = {
            "/System/Library/Fonts/Supplemental/Courier New.ttf",
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        };
        for (const char* c : candidates)
        {
            if (fs::exists (c))
            {
                const auto b = readBytes (c);
                if (! b.empty() && b.size() <= (1u << 20))
                {
                    writeFile (dir / "system.ttf.seed", b.data(), b.size());
                    break;
                }
            }
        }
    }

    void generateNiSeeds (const fs::path& dir)
    {
        MaschineKit::Kit mk;
        mk.name = "FuzzKit";
        MaschineKit::Sound snd;
        snd.index = 0;
        snd.name = "Kick";
        MaschineKit::Module mod;
        mod.kind = MaschineKit::ModuleKind::kick;
        mod.typeName = "Kick";
        snd.modules.push_back (mod);
        mk.sounds.push_back (snd);
        const auto mkBytes = MaschineKit::write (mk);
        writePrefixed (dir / "kit.mxgrp.seed", 0, mkBytes.getData(), mkBytes.getSize());

        // Minimal RIFF/NIKS header for Massive X
        const uint8_t niks[24] = {
            'R','I','F','F', 16,0,0,0, 'N','I','K','S',
            'P','L','I','D',  4,0,0,0,  0,0,0,0
        };
        writePrefixed (dir / "patch.nksf.seed", 1, niks, sizeof (niks));

        BatteryKit::Kit bk;
        BatteryKit::Cell cell;
        cell.index = 0;
        cell.name = "Kick";
        bk.cells.push_back (cell);
        const auto bkBytes = BatteryKit::write (bk);
        writePrefixed (dir / "kit.nbkt.seed", 2, bkBytes.getData(), bkBytes.getSize());

        const std::string raw = "Battery4 LZ77 test stream repeated repeated repeated!";
        const auto packed = BatteryKit::pack (raw.data(), raw.size());
        std::vector<uint8_t> lz;
        lz.push_back (3);
        lz.push_back (0);
        lz.push_back (static_cast<uint8_t> (raw.size()));
        const auto* pb = static_cast<const uint8_t*> (packed.getData());
        lz.insert (lz.end(), pb, pb + packed.getSize());
        writeFile (dir / "stream.lz.seed", lz.data(), lz.size());
    }

    void generateSamplerSeeds (const fs::path& dir)
    {
        std::vector<int16_t> pcm (64, 0);
        for (int i = 0; i < 64; ++i)
            pcm[i] = static_cast<int16_t> (8000.0 * std::sin (2.0 * 3.14159265 * i / 16.0));
        const auto sf2 = Sf2Import::writeMinimal ("FuzzPreset", pcm);
        writePrefixed (dir / "bank.sf2.seed", 0, sf2.getData(), sf2.getSize());

        writePrefixedText (dir / "inst.sfz.seed", 1,
            "<control>\ndefault_path=Samples/\n<global>\nampeg_release=0.25\n"
            "<group>\nseq_length=2\n<region>\nsample=kick.wav lokey=36 hikey=36 pitch_keycenter=36\n");

        MpcKit::Program prog;
        prog.name = "FuzzMpc";
        MpcKit::Instrument inst;
        inst.number = 1;
        inst.name = "Pad A01";
        MpcKit::Layer layer;
        layer.sampleName = "Kick01";
        inst.layers.push_back (layer);
        prog.instruments.push_back (inst);
        writePrefixedText (dir / "prog.xpm.seed", 2, MpcKit::writeXml (prog).toStdString());
    }

    void generateMarkerSeeds (const fs::path& dir)
    {
        Markers ms;
        ms.push_back ({ 0, 0, "Intro", 0 });
        ms.push_back ({ 48000, 96000, "Verse, \"A\"", 2 });
        writePrefixedText (dir / "markers.csv.seed", 0, MarkerEdits::toCsv (ms, 48000.0).toStdString());
        writePrefixedText (dir / "meta.txt.seed", 1, "NumCuePoints=1\nCue0Offset=48000\nCue0Identifier=1\nCueLabel0Text=Hit\n");
        writePrefixedText (dir / "session.xml.seed", 2, "<SESSION rate=\"48000\" tempo=\"128\"><TRACK name=\"Drums\"/></SESSION>");
    }
    void generateAdmBwfSeeds (const fs::path& dir)
    {
        const fs::path tmpDir = dir / "_tmp";
        fs::create_directories (tmpDir);

        auto writeAdmSeed = [&] (const std::string& name, bool forceRf64, bool useBw64,
                                 AdmBwf::ExportProfile profile, bool stereoObj)
        {
            AdmBwf::Metadata meta;
            meta.programmeName = "FuzzSpatial";
            meta.sampleRate = 48000;
            meta.bitsPerSample = 24;
            meta.numChannels = stereoObj ? 12 : 11;
            meta.numFrames = 32;
            meta.hasBed712 = true;
            meta.hasLoudness = true;
            meta.integratedLoudness = -18.5;
            meta.maxTruePeak = -1.2;
            meta.profile = profile;

            AdmBwf::ObjectTrackDesc obj;
            obj.name = stereoObj ? "WidePad" : "LeadObj";
            obj.firstChannelIndex = 10;
            obj.isStereoPair = stereoObj;
            obj.keyframesL.push_back ({ 0.0, 0.00033, -0.5f, 0.5f, 0.25f, 0.1f, 1.0f });
            obj.keyframesL.push_back ({ 0.00033, 0.00034, 0.5f, -0.2f, 0.8f, 0.25f, 0.8f });
            if (stereoObj)
                obj.keyframesR = obj.keyframesL;
            meta.objects.push_back (std::move (obj));

            const fs::path tmp = tmpDir / name;
            AdmBwf::StreamingWriter writer;
            if (writer.open (torq::File (tmp), meta.numChannels, 48000, 24, 0, "FuzzSpatial",
                             forceRf64, useBw64, profile, "2026-01-01", "00:00:00"))
            {
                torq::AudioBuffer<float> buf (meta.numChannels, 32);
                buf.clear();
                for (int i = 0; i < 32; ++i)
                    buf.setSample (10, i, 0.25f * std::sin (2.0f * 3.14159265f * i / 16.0f));
                (void) writer.writeBlock (buf.getArrayOfReadPointers(), 32);
                (void) writer.finalize (meta);
            }
            const auto bytes = readBytes (tmp);
            if (! bytes.empty())
                writeFile (dir / (name + ".seed"), bytes.data(), bytes.size());
        };

        writeAdmSeed ("dolby_v1_1_riff.wav",   false, false, AdmBwf::ExportProfile::dolbyAtmosV1_1, false);
        writeAdmSeed ("dolby_v1_1_rf64.wav",   true,  false, AdmBwf::ExportProfile::dolbyAtmosV1_1, true);
        writeAdmSeed ("itu_bs2076_3_riff.wav", false, false, AdmBwf::ExportProfile::ituBs2076_3,    false);
        writeAdmSeed ("itu_bs2076_3_bw64.wav", true,  true,  AdmBwf::ExportProfile::ituBs2076_3,    true);

        std::error_code ec;
        fs::remove_all (tmpDir, ec);
    }
}

int main (int argc, char** argv)
{
    const fs::path root = (argc > 1) ? fs::path (argv[1]) : fs::path ("build-fuzz/corpus");
    generateAudioSeeds    (root / "fuzz_audio_codecs");
    generateDataSeeds     (root / "fuzz_data_formats");
    generateTrueTypeSeeds (root / "fuzz_truetype");
    generateNiSeeds       (root / "fuzz_ni_importers");
    generateSamplerSeeds  (root / "fuzz_sampler_importers");
    generateMarkerSeeds   (root / "fuzz_markers_csv");
    generateAdmBwfSeeds   (root / "fuzz_adm_bwf");
    std::cout << "[fuzz-seeds] Generated seed corpora under " << root.string() << "\n";
    return 0;
}
