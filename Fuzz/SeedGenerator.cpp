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
#include <cstring>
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

    void generateFlpSeeds (const fs::path& dir)
    {
        auto pushU16 = [] (std::vector<uint8_t>& v, uint16_t x)
        {
            v.push_back (static_cast<uint8_t> (x & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 8) & 0xFFu));
        };
        auto pushU32 = [] (std::vector<uint8_t>& v, uint32_t x)
        {
            v.push_back (static_cast<uint8_t> (x & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 8) & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 16) & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 24) & 0xFFu));
        };
        auto buildMinimalFlp = [&] (const char* versionStr, bool utf16)
        {
            std::vector<uint8_t> ev;
            // Event 199: version (always ASCII)
            const size_t vlen = std::strlen (versionStr) + 1;
            ev.push_back (199);
            ev.push_back (static_cast<uint8_t> (vlen));
            ev.insert (ev.end(), versionStr, versionStr + vlen);

            // Event 156: milli-BPM = 128000 (128.0 BPM)
            ev.push_back (156);
            pushU32 (ev, 128000u);

            // Event 17 / 18: 4/4, 4 steps/beat
            ev.push_back (17); ev.push_back (4);
            ev.push_back (18); ev.push_back (4);

            // Event 64: channel 0, Event 21: Sampler, Event 97: insert 1
            ev.push_back (64); pushU16 (ev, 0);
            ev.push_back (21); ev.push_back (0);
            ev.push_back (97); pushU16 (ev, 1);

            // Event 203: channel name "Kick"
            ev.push_back (203);
            if (utf16)
            {
                const uint8_t name16[] = { 'K',0, 'i',0, 'c',0, 'k',0, 0,0 };
                ev.push_back (static_cast<uint8_t> (sizeof (name16)));
                ev.insert (ev.end(), std::begin (name16), std::end (name16));
            }
            else
            {
                const uint8_t name8[] = { 'K', 'i', 'c', 'k', 0 };
                ev.push_back (static_cast<uint8_t> (sizeof (name8)));
                ev.insert (ev.end(), std::begin (name8), std::end (name8));
            }

            // Event 65: pattern 1 + Event 224: one 24-byte note record
            ev.push_back (65); pushU16 (ev, 1);
            ev.push_back (224); ev.push_back (24);
            pushU32 (ev, 0);   // pos
            pushU16 (ev, 0);   // flags
            pushU16 (ev, 0);   // rackChannel
            pushU32 (ev, 96);  // length
            pushU16 (ev, 60);  // key
            pushU16 (ev, 0);   // group
            ev.insert (ev.end(), { 120, 0, 64, 0, 64, 100, 128, 128 });

            // Event 233: one 32-byte playlist item
            ev.push_back (233); ev.push_back (32);
            pushU32 (ev, 0);      // pos
            pushU16 (ev, 20480);  // patternBase
            pushU16 (ev, 20481);  // pattern 1
            pushU32 (ev, 384);    // length
            pushU32 (ev, 499);    // track 1
            pushU16 (ev, 0);
            pushU16 (ev, 0);
            pushU16 (ev, 0);
            pushU16 (ev, 0);
            pushU32 (ev, 0xFFFFFFFFu);
            pushU32 (ev, 0xFFFFFFFFu);

            std::vector<uint8_t> flp;
            flp.insert (flp.end(), { 'F', 'L', 'h', 'd' });
            pushU32 (flp, 6u);
            pushU16 (flp, 0);
            pushU16 (flp, 1);
            pushU16 (flp, 96);
            flp.insert (flp.end(), { 'F', 'L', 'd', 't' });
            pushU32 (flp, static_cast<uint32_t> (ev.size()));
            flp.insert (flp.end(), ev.begin(), ev.end());
            return flp;
        };

        const auto ansiFlp = buildMinimalFlp ("11.1.1", false);
        writeFile (dir / "minimal_fl11.flp.seed", ansiFlp.data(), ansiFlp.size());

        const auto utf16Flp = buildMinimalFlp ("21.2.3", true);
        writeFile (dir / "minimal_fl21.flp.seed", utf16Flp.data(), utf16Flp.size());

        // Phase 2 seed: Automation clip + link, Pattern Edit Events, Mixer FX, and Fruity Wrapper TLV blob
        {
            auto pushU64 = [] (std::vector<uint8_t>& v, uint64_t x)
            {
                for (int i = 0; i < 8; ++i)
                    v.push_back (static_cast<uint8_t> ((x >> (i * 8)) & 0xFFu));
            };
            auto pushF32 = [&] (std::vector<uint8_t>& v, float f)
            {
                uint32_t u = 0;
                std::memcpy (&u, &f, 4);
                pushU32 (v, u);
            };
            auto pushF64 = [&] (std::vector<uint8_t>& v, double d)
            {
                uint64_t u = 0;
                std::memcpy (&u, &d, 8);
                pushU64 (v, u);
            };
            auto pushVlq = [] (std::vector<uint8_t>& v, size_t n)
            {
                do
                {
                    uint8_t b = static_cast<uint8_t> (n & 0x7Fu);
                    n >>= 7u;
                    if (n != 0) b |= 0x80u;
                    v.push_back (b);
                } while (n != 0);
            };
            auto writeData = [&] (std::vector<uint8_t>& ev, uint8_t id, const std::vector<uint8_t>& payload)
            {
                ev.push_back (id);
                pushVlq (ev, payload.size());
                ev.insert (ev.end(), payload.begin(), payload.end());
            };
            auto writeUtf16 = [&] (std::vector<uint8_t>& ev, uint8_t id, const char* ascii)
            {
                std::vector<uint8_t> p;
                for (const char* s = ascii; *s != '\0'; ++s)
                {
                    p.push_back (static_cast<uint8_t> (*s));
                    p.push_back (0);
                }
                p.push_back (0);
                p.push_back (0);
                writeData (ev, id, p);
            };
            auto appendTlv = [&] (std::vector<uint8_t>& blob, uint32_t tag, const std::vector<uint8_t>& val)
            {
                pushU32 (blob, tag);
                pushU64 (blob, static_cast<uint64_t> (val.size()));
                blob.insert (blob.end(), val.begin(), val.end());
            };

            std::vector<uint8_t> ev;
            const char* ver = "21.2.3";
            ev.push_back (199);
            ev.push_back (static_cast<uint8_t> (std::strlen (ver) + 1));
            ev.insert (ev.end(), ver, ver + std::strlen (ver) + 1);
            ev.push_back (156); pushU32 (ev, 128000u);
            ev.push_back (17); ev.push_back (4);
            ev.push_back (18); ev.push_back (4);

            // Channel 0: Sampler Kick -> Insert 1
            ev.push_back (64); pushU16 (ev, 0);
            ev.push_back (21); ev.push_back (0);
            ev.push_back (97); pushU16 (ev, 1);
            writeUtf16 (ev, 203, "Kick");

            // Channel 1: Fruity Wrapper VST3 generator -> Insert 2
            ev.push_back (64); pushU16 (ev, 1);
            ev.push_back (21); ev.push_back (2);
            ev.push_back (97); pushU16 (ev, 2);
            writeUtf16 (ev, 201, "Fruity wrapper");
            writeUtf16 (ev, 203, "LeadSynth");
            {
                std::vector<uint8_t> wrap;
                pushU32 (wrap, 1u); // wrapper version
                std::vector<uint8_t> fmt3 { 2, 0, 0, 0 }; // vst3
                appendTlv (wrap, 30u, fmt3);
                std::vector<uint8_t> fuid (16, 0xABu);
                appendTlv (wrap, 51u, fuid);
                std::string pname = "FuzzSynth";
                appendTlv (wrap, 53u, std::vector<uint8_t> (pname.begin(), pname.end()));
                std::vector<uint8_t> rawState { 1, 2, 3, 4, 5, 6, 7, 8 };
                appendTlv (wrap, 1u, rawState);
                writeData (ev, 213, wrap);
            }

            // Channel 2: Automation Clip (event 223 + event 227 link to Insert 1 volume)
            ev.push_back (64); pushU16 (ev, 2);
            ev.push_back (21); ev.push_back (5);
            writeUtf16 (ev, 203, "VolAuto");
            {
                std::vector<uint8_t> ac;
                pushU32 (ac, 1u);
                pushU32 (ac, 0u);
                pushF32 (ac, 0.0f);
                pushF32 (ac, 1.0f);
                pushU32 (ac, 3u); // 3 points
                pushF64 (ac, 0.0); pushF64 (ac, 0.2); pushF32 (ac, 0.5f); pushU32 (ac, 0u); // singleCurve tension +0.5
                pushF64 (ac, 2.0); pushF64 (ac, 0.9); pushF32 (ac, 0.0f); pushU32 (ac, 2u); // hold
                pushF64 (ac, 2.0); pushF64 (ac, 0.5); pushF32 (ac, 0.0f); pushU32 (ac, 0u);
                writeData (ev, 223, ac);
            }
            {
                std::vector<uint8_t> link;
                pushU16 (link, 0u);
                pushU16 (link, 2u);      // autoChannelIndex = 2
                pushU16 (link, 0x00C0u); // volume
                pushU16 (link, static_cast<uint16_t> (0x4000u | (1u << 6))); // Insert 1
                writeData (ev, 227, link);
            }

            // Pattern 1: note + Pattern Edit Events (CC1 + Pitch Bend)
            ev.push_back (65); pushU16 (ev, 1);
            {
                std::vector<uint8_t> ee;
                pushU32 (ee, 0u);  pushU32 (ee, 0x00011001u); pushU32 (ee, 64u);   // ch 1 CC 1
                pushU32 (ee, 96u); pushU32 (ee, 0x00011080u); pushU32 (ee, 12000u); // ch 1 Pitch Bend
                writeData (ev, 225, ee);
            }

            // Playlist item placing automation clip channel 2 at tick 0, len 384
            {
                std::vector<uint8_t> pl;
                pushU32 (pl, 0u); pushU16 (pl, 20480u); pushU16 (pl, 2u); pushU32 (pl, 384u);
                pushU32 (pl, 499u); pushU16 (pl, 0u); pushU16 (pl, 0u); pushU16 (pl, 0u); pushU16 (pl, 0u);
                pushF32 (pl, -1.0f); pushF32 (pl, -1.0f);
                writeData (ev, 233, pl);
            }

            // Mixer Inserts 0, 1, 2 with stock FX + 0% sidechain route
            writeUtf16 (ev, 204, "Master");
            writeUtf16 (ev, 201, "Fruity Limiter");
            writeUtf16 (ev, 204, "KickIns");
            writeUtf16 (ev, 201, "Fruity parametric EQ 2");
            writeUtf16 (ev, 204, "LeadIns");
            writeUtf16 (ev, 201, "Fruity Compressor");
            writeUtf16 (ev, 201, "Fruity Reeverb 2");
            {
                std::vector<uint8_t> mp;
                pushU32 (mp, 0x14u); mp.push_back (0xC4u); mp.push_back (1); mp.push_back (2); mp.push_back (0); pushU32 (mp, 0u); // sidechain 1->2
                writeData (ev, 236, mp);
            }

            std::vector<uint8_t> flp;
            flp.insert (flp.end(), { 'F', 'L', 'h', 'd' });
            pushU32 (flp, 6u); pushU16 (flp, 0); pushU16 (flp, 3); pushU16 (flp, 96);
            flp.insert (flp.end(), { 'F', 'L', 'd', 't' });
            pushU32 (flp, static_cast<uint32_t> (ev.size()));
            flp.insert (flp.end(), ev.begin(), ev.end());
            writeFile (dir / "phase2_auto_fx_wrapper.flp.seed", flp.data(), flp.size());
        }

        // Phase 3 seed: multi-arrangement (events 100/241/242), 3xOsc/FPC/Slicex blobs, Layer (event 96), and slide notes
        {
            auto pushU64 = [] (std::vector<uint8_t>& v, uint64_t x)
            {
                for (int i = 0; i < 8; ++i)
                    v.push_back (static_cast<uint8_t> ((x >> (i * 8)) & 0xFFu));
            };
            auto pushF32 = [&] (std::vector<uint8_t>& v, float f)
            {
                uint32_t u = 0;
                std::memcpy (&u, &f, 4);
                pushU32 (v, u);
            };
            auto pushVlq = [] (std::vector<uint8_t>& v, size_t n)
            {
                do
                {
                    uint8_t b = static_cast<uint8_t> (n & 0x7Fu);
                    n >>= 7u;
                    if (n != 0) b |= 0x80u;
                    v.push_back (b);
                } while (n != 0);
            };
            auto writeData = [&] (std::vector<uint8_t>& ev, uint8_t id, const std::vector<uint8_t>& payload)
            {
                ev.push_back (id);
                pushVlq (ev, payload.size());
                ev.insert (ev.end(), payload.begin(), payload.end());
            };
            auto writeUtf16 = [&] (std::vector<uint8_t>& ev, uint8_t id, const char* ascii)
            {
                std::vector<uint8_t> p;
                for (const char* s = ascii; *s != '\0'; ++s)
                {
                    p.push_back (static_cast<uint8_t> (*s));
                    p.push_back (0);
                }
                p.push_back (0);
                p.push_back (0);
                writeData (ev, id, p);
            };

            std::vector<uint8_t> ev;
            const char* ver = "21.2.3";
            ev.push_back (199);
            ev.push_back (static_cast<uint8_t> (std::strlen (ver) + 1));
            ev.insert (ev.end(), ver, ver + std::strlen (ver) + 1);
            ev.push_back (156); pushU32 (ev, 128000u);
            ev.push_back (17); ev.push_back (4);
            ev.push_back (18); ev.push_back (4);
            ev.push_back (100); pushU16 (ev, 1u); // active arrangement = 1

            // Ch 0: 3xOsc (Format A 80-byte blob)
            ev.push_back (64); pushU16 (ev, 0u);
            ev.push_back (21); ev.push_back (2u);
            writeUtf16 (ev, 201, "3x Osc");
            writeUtf16 (ev, 203, "Bass3xOsc");
            {
                std::vector<uint8_t> osc { '3', 'X', 'O', 'S' };
                pushU32 (osc, 1u);
                // Osc 1: saw, 0 semi, 0 ct, detune 12.0, mix 1.0, pan 0.0
                pushU32 (osc, 3u); pushU32 (osc, 0u); pushU32 (osc, 0u); pushF32 (osc, 12.0f); pushF32 (osc, 1.0f); pushF32 (osc, 0.0f);
                // Osc 2: square, -12 semi, +5 ct, detune -8.0, mix 0.6, pan -0.25
                pushU32 (osc, 2u); pushU32 (osc, static_cast<uint32_t> (-12)); pushU32 (osc, 5u); pushF32 (osc, -8.0f); pushF32 (osc, 0.6f); pushF32 (osc, -0.25f);
                // Osc 3: noise, 0 semi, 0 ct, detune 0.0, mix 0.2, pan 0.25
                pushU32 (osc, 5u); pushU32 (osc, 0u); pushU32 (osc, 0u); pushF32 (osc, 0.0f); pushF32 (osc, 0.2f); pushF32 (osc, 0.25f);
                writeData (ev, 213, osc);
            }

            // Ch 1: FPC (Format A blob)
            ev.push_back (64); pushU16 (ev, 1u);
            ev.push_back (21); ev.push_back (2u);
            writeUtf16 (ev, 201, "FPC");
            writeUtf16 (ev, 203, "KitFPC");
            {
                std::vector<uint8_t> fpc { 'F', 'P', 'C', '1' };
                pushU32 (fpc, 1u);
                pushU32 (fpc, 1u); // 1 pad
                const std::string pName = "Kick";
                pushU16 (fpc, static_cast<uint16_t> (pName.size()));
                fpc.insert (fpc.end(), pName.begin(), pName.end());
                pushU32 (fpc, 36u); // midiNote
                pushF32 (fpc, -1.5f); // gainDb
                pushF32 (fpc, 0.0f);  // pan
                pushU32 (fpc, 1u);    // cutGroup
                pushU32 (fpc, 2u);    // mixerOffset
                pushU32 (fpc, 1u);    // layerCount
                const std::string lPath = "Kick.wav";
                pushU16 (fpc, static_cast<uint16_t> (lPath.size()));
                fpc.insert (fpc.end(), lPath.begin(), lPath.end());
                pushU32 (fpc, 1u); pushU32 (fpc, 127u); pushF32 (fpc, 0.0f); pushF32 (fpc, 0.0f);
                writeData (ev, 213, fpc);
            }

            // Ch 2: Slicex (Format A blob)
            ev.push_back (64); pushU16 (ev, 2u);
            ev.push_back (21); ev.push_back (2u);
            writeUtf16 (ev, 201, "Slicex");
            writeUtf16 (ev, 203, "BreakSlice");
            {
                std::vector<uint8_t> slx { 'S', 'L', 'X', '1' };
                pushU32 (slx, 1u);
                pushU32 (slx, 60u); // rootKey
                const std::string sp = "Break.wav";
                pushU16 (slx, static_cast<uint16_t> (sp.size()));
                slx.insert (slx.end(), sp.begin(), sp.end());
                pushU32 (slx, 2u); // 2 slices
                const std::string s0 = "Hit1", s1 = "Hit2";
                pushU16 (slx, static_cast<uint16_t> (s0.size())); slx.insert (slx.end(), s0.begin(), s0.end());
                pushU64 (slx, 0u); pushU64 (slx, 4800u); pushU32 (slx, 60u);
                pushU16 (slx, static_cast<uint16_t> (s1.size())); slx.insert (slx.end(), s1.begin(), s1.end());
                pushU64 (slx, 4800u); pushU64 (slx, 9600u); pushU32 (slx, 61u);
                writeData (ev, 213, slx);
            }

            // Ch 3: Layer channel fanning out to Ch 0 + Ch 1
            ev.push_back (64); pushU16 (ev, 3u);
            ev.push_back (21); ev.push_back (3u);
            writeUtf16 (ev, 203, "StackLayer");
            ev.push_back (96); pushU16 (ev, 0u);
            ev.push_back (96); pushU16 (ev, 1u);

            // Pattern 1: monophonic slide note on Ch 0 + Layer note on Ch 3
            ev.push_back (65); pushU16 (ev, 1u);
            {
                std::vector<uint8_t> notes;
                auto addN = [&] (uint32_t pos, uint16_t flg, uint16_t ch, uint32_t len, uint16_t key)
                {
                    pushU32 (notes, pos); pushU16 (notes, flg); pushU16 (notes, ch); pushU32 (notes, len);
                    pushU16 (notes, key); pushU16 (notes, 0u);
                    notes.insert (notes.end(), { 120, 0, 64, 0, 64, 100, 128, 128 });
                };
                addN (0u, 0x0000u, 0u, 384u, 60u);
                addN (96u, 0x0001u, 0u, 96u, 72u); // monophonic slide
                addN (0u, 0x0000u, 3u, 192u, 48u); // layer note
                writeData (ev, 224, notes);
            }

            // Arrangement 0 + Arrangement 1
            for (uint32_t arrId = 0; arrId < 2; ++arrId)
            {
                std::vector<uint8_t> aid;
                pushU32 (aid, arrId);
                writeData (ev, 241, aid);
                writeUtf16 (ev, 242, arrId == 0 ? "Main" : "Alt");
                std::vector<uint8_t> pl;
                pushU32 (pl, 0u); pushU16 (pl, 20480u); pushU16 (pl, 20481u); pushU32 (pl, 384u);
                pushU32 (pl, 499u); pushU16 (pl, 0u); pushU16 (pl, 0u); pushU16 (pl, 0u); pushU16 (pl, 0u);
                pushU32 (pl, 0xFFFFFFFFu); pushU32 (pl, 0xFFFFFFFFu);
                writeData (ev, 233, pl);
            }

            std::vector<uint8_t> flp;
            flp.insert (flp.end(), { 'F', 'L', 'h', 'd' });
            pushU32 (flp, 6u); pushU16 (flp, 0); pushU16 (flp, 4); pushU16 (flp, 96);
            flp.insert (flp.end(), { 'F', 'L', 'd', 't' });
            pushU32 (flp, static_cast<uint32_t> (ev.size()));
            flp.insert (flp.end(), ev.begin(), ev.end());
            writeFile (dir / "phase3_multiarr_gens_layer_slides.flp.seed", flp.data(), flp.size());
        }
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
    generateFlpSeeds      (root / "fuzz_flp_import");
    {
        const auto ddir = root / "fuzz_dawproject";
        std::error_code ec;
        fs::create_directories (ddir, ec);
        static const char kProjXml[] =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<Project version=\"1.0\"><Application name=\"Torqwave\" version=\"0.26.1\"/>"
            "<Transport><Tempo id=\"t1\" unit=\"bpm\" value=\"120\"/><TimeSignature id=\"ts1\" numerator=\"4\" denominator=\"4\"/></Transport>"
            "<Structure><Track id=\"tr1\" name=\"Lead\" contentType=\"notes\"><Channel id=\"ch1\" role=\"regular\">"
            "<Devices><Equalizer deviceName=\"EQ\" deviceRole=\"audioFX\"><Band type=\"bell\"><Freq unit=\"hertz\" value=\"1000\"/><Gain unit=\"decibel\" value=\"3\"/><Q unit=\"linear\" value=\"1\"/></Band></Equalizer></Devices>"
            "<Mute value=\"false\"/><Pan id=\"p1\" unit=\"normalized\" value=\"0.5\"/><Volume id=\"v1\" unit=\"linear\" value=\"1\"/></Channel></Track></Structure>"
            "<Arrangement><Lanes timeUnit=\"beats\"><Lanes track=\"tr1\"><Clips><Clip name=\"C1\" time=\"0\" duration=\"4\">"
            "<Notes><Note time=\"0\" duration=\"1\" channel=\"0\" key=\"60\" vel=\"0.8\"/></Notes></Clip></Clips></Lanes></Lanes></Arrangement></Project>";
        writeFile (ddir / "valid_project.xml.seed", kProjXml, sizeof (kProjXml) - 1);
        tq::ZipArchive::Builder zb;
        zb.addEntry ("project.xml", std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (kProjXml), sizeof (kProjXml) - 1), true);
        const auto zipBytes = zb.build();
        writeFile (ddir / "valid_archive.dawproject.seed", zipBytes.data(), zipBytes.size());
    }
    {
        const auto sdir = root / "fuzz_session_patterns";
        std::error_code ec;
        fs::create_directories (sdir, ec);
        // Seed 1: valid minimal Type 1 MIDI file
        static const uint8_t kMidi[] = {
            'M','T','h','d', 0,0,0,6, 0,1, 0,1, 0,96,
            'M','T','r','k', 0,0,0,11, 0,0x90,60,100, 96,0x80,60,0, 0,0xFF,0x2F,0
        };
        writeFile (sdir / "valid_midi.seed", kMidi, sizeof (kMidi));
        // Seed 2: valid envelope XML
        static const char kEnv[] = "<TRACK><ENVELOPE param=\"0\"><PT f=\"0\" v=\"0.5\"/><PT f=\"48000\" v=\"1.0\"/></ENVELOPE></TRACK>";
        writeFile (sdir / "valid_env_xml.seed", kEnv, sizeof (kEnv) - 1);
        // Seed 3: compact binary opcode stream for SessionState/Pattern/Mixer mutations
        static const uint8_t kOps[] = {
            1, 80, 3, 2, 5, 1, 5, 2, 3, 4, 2, 4, 0, 12,
            0, 0, 1, 0, 0, 1, 60, 200,
            3, 1, 0, 0, 0, 1, 2,
            4, 1, 0, 0,
            6, 0, 2, 120, 1,
            7, 0, 1, 100, 100, 20, 80,
            11, 0, 0, 1, 128, 128, 128, 64, 64
        };
        writeFile (sdir / "session_ops.seed", kOps, sizeof (kOps));
    }
    std::cout << "[fuzz-seeds] Generated seed corpora under " << root.string() << "\n";
    return 0;
}
