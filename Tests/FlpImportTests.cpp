#include "FlpImportTests.h"
#include "TestUtils.h"

#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
#include "../Source/FlpEffectMap.h"
#include "../Source/FlpImport.h"
#include "../Source/Sampler.h"
#include "../Source/TrackColours.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace
{
    using TestUtils::check;
    using TestUtils::runUntil;

    //==========================================================================
    // Clean-room synthetic .flp binary builder for tests (zero external assets)

    class FlpBuilder
    {
    public:
        FlpBuilder (int16_t format = 0, uint16_t numChannels = 0, int16_t ppq = 96, bool utf16Strings = true)
            : fmt (format), chanCount (numChannels), ticksPerQuarter (ppq), utf16 (utf16Strings)
        {
        }

        void writeU8 (uint8_t id, uint8_t val)
        {
            events.push_back (id);
            events.push_back (val);
        }

        void writeU16 (uint8_t id, uint16_t val)
        {
            events.push_back (id);
            pushU16 (events, val);
        }

        void writeU32 (uint8_t id, uint32_t val)
        {
            events.push_back (id);
            pushU32 (events, val);
        }

        void writeData (uint8_t id, const std::vector<uint8_t>& payload)
        {
            events.push_back (id);
            pushVlq (events, payload.size());
            events.insert (events.end(), payload.begin(), payload.end());
        }

        void writeAsciiString (uint8_t id, const std::string& s)
        {
            std::vector<uint8_t> payload (s.begin(), s.end());
            payload.push_back (0);
            writeData (id, payload);
        }

        void writeFlString (uint8_t id, const std::u16string& s)
        {
            if (utf16)
            {
                std::vector<uint8_t> payload;
                payload.reserve ((s.size() + 1) * 2);
                for (char16_t c : s)
                {
                    payload.push_back (static_cast<uint8_t> (c & 0xFFu));
                    payload.push_back (static_cast<uint8_t> ((c >> 8) & 0xFFu));
                }
                payload.push_back (0);
                payload.push_back (0);
                writeData (id, payload);
            }
            else
            {
                std::vector<uint8_t> payload;
                payload.reserve (s.size() + 1);
                for (char16_t c : s)
                    payload.push_back (static_cast<uint8_t> (c <= 0xFFu ? c : '?'));
                payload.push_back (0);
                writeData (id, payload);
            }
        }

        void writeText (uint8_t id, const std::string& ascii)
        {
            std::u16string u;
            u.reserve (ascii.size());
            for (unsigned char c : ascii)
                u.push_back (static_cast<char16_t> (c));
            writeFlString (id, u);
        }

        static void appendNoteRecord (std::vector<uint8_t>& buf,
                                      uint32_t position,
                                      uint16_t flags,
                                      uint16_t rackChannel,
                                      uint32_t length,
                                      uint16_t key,
                                      uint16_t group = 0,
                                      uint8_t finePitch = 120,
                                      uint8_t release = 64,
                                      uint8_t midiChannel = 0,
                                      uint8_t pan = 64,
                                      uint8_t velocity = 100,
                                      uint8_t modX = 128,
                                      uint8_t modY = 128)
        {
            pushU32 (buf, position);
            pushU16 (buf, flags);
            pushU16 (buf, rackChannel);
            pushU32 (buf, length);
            pushU16 (buf, key);
            pushU16 (buf, group);
            buf.push_back (finePitch);
            buf.push_back (0);
            buf.push_back (release);
            buf.push_back (midiChannel);
            buf.push_back (pan);
            buf.push_back (velocity);
            buf.push_back (modX);
            buf.push_back (modY);
        }

        static void appendPlaylistPatternItem (std::vector<uint8_t>& buf,
                                               uint32_t position,
                                               uint16_t patternId1Based,
                                               uint32_t length,
                                               uint32_t rawTrackIndex,
                                               uint16_t flags = 0,
                                               int32_t startOffsetTicks = -1,
                                               int32_t endOffsetTicks = -1,
                                               uint16_t patternBase = 20480)
        {
            pushU32 (buf, position);
            pushU16 (buf, patternBase);
            pushU16 (buf, static_cast<uint16_t> (patternBase + patternId1Based));
            pushU32 (buf, length);
            pushU32 (buf, rawTrackIndex);
            pushU16 (buf, 0); // group
            pushU16 (buf, 0); // unk1
            pushU16 (buf, flags);
            pushU16 (buf, 0); // unk2
            pushU32 (buf, static_cast<uint32_t> (startOffsetTicks));
            pushU32 (buf, static_cast<uint32_t> (endOffsetTicks));
        }

        static void appendPlaylistAudioItem (std::vector<uint8_t>& buf,
                                             uint32_t position,
                                             uint16_t channelIdx0Based,
                                             uint32_t length,
                                             uint32_t rawTrackIndex,
                                             uint16_t flags = 0,
                                             float startOffsetSec = -1.0f,
                                             float endOffsetSec = -1.0f,
                                             uint16_t patternBase = 20480)
        {
            pushU32 (buf, position);
            pushU16 (buf, patternBase);
            pushU16 (buf, channelIdx0Based);
            pushU32 (buf, length);
            pushU32 (buf, rawTrackIndex);
            pushU16 (buf, 0);
            pushU16 (buf, 0);
            pushU16 (buf, flags);
            pushU16 (buf, 0);
            uint32_t sBits = 0, eBits = 0;
            std::memcpy (&sBits, &startOffsetSec, 4);
            std::memcpy (&eBits, &endOffsetSec, 4);
            pushU32 (buf, sBits);
            pushU32 (buf, eBits);
        }

        void writeBasicChanParams (int32_t pan, int32_t volume, int32_t pitchCents,
                                   uint16_t cut = 0, uint16_t cutBy = 0,
                                   uint8_t rootNote = 60, uint8_t sampleFlags = 0)
        {
            std::vector<uint8_t> buf;
            pushU32 (buf, static_cast<uint32_t> (pan));
            pushU32 (buf, static_cast<uint32_t> (volume));
            pushU32 (buf, static_cast<uint32_t> (pitchCents));
            pushU32 (buf, 0); // flags
            pushU16 (buf, cut);
            pushU16 (buf, cutBy);
            buf.push_back (rootNote);
            buf.push_back (sampleFlags);
            writeData (215, buf);
        }

        void writeSampleParams (float startNorm, float endNorm, float trim, int32_t pitchCents, uint32_t flags)
        {
            std::vector<uint8_t> buf;
            uint32_t sb = 0, eb = 0, tb = 0;
            std::memcpy (&sb, &startNorm, 4);
            std::memcpy (&eb, &endNorm, 4);
            std::memcpy (&tb, &trim, 4);
            pushU32 (buf, sb);
            pushU32 (buf, eb);
            pushU32 (buf, tb);
            pushU32 (buf, static_cast<uint32_t> (pitchCents));
            pushU32 (buf, flags);
            writeData (229, buf);
        }

        void writePlaylistTrackInfo (uint32_t index, uint32_t colorBgr, int32_t icon, uint8_t enabled, const std::string& name)
        {
            std::vector<uint8_t> buf;
            pushU32 (buf, index);
            pushU32 (buf, colorBgr);
            pushU32 (buf, static_cast<uint32_t> (icon));
            buf.push_back (enabled);
            if (! name.empty())
            {
                if (utf16)
                {
                    for (unsigned char c : name)
                    {
                        buf.push_back (c);
                        buf.push_back (0);
                    }
                    buf.push_back (0);
                    buf.push_back (0);
                }
                else
                {
                    buf.insert (buf.end(), name.begin(), name.end());
                    buf.push_back (0);
                }
            }
            writeData (238, buf);
        }

        void writeTimeMarker (uint32_t posTicks, uint8_t type, uint8_t num, uint8_t den, const std::string& name)
        {
            std::vector<uint8_t> buf;
            pushU32 (buf, posTicks);
            buf.push_back (type);
            buf.push_back (num);
            buf.push_back (den);
            buf.push_back (0);
            if (! name.empty())
            {
                if (utf16)
                {
                    for (unsigned char c : name)
                    {
                        buf.push_back (c);
                        buf.push_back (0);
                    }
                    buf.push_back (0);
                    buf.push_back (0);
                }
                else
                {
                    buf.insert (buf.end(), name.begin(), name.end());
                    buf.push_back (0);
                }
            }
            writeData (239, buf);
        }

        static void appendMixerParam (std::vector<uint8_t>& buf, uint8_t paramId, uint8_t srcInsert, uint8_t dstInsert, int32_t value)
        {
            pushU32 (buf, 0x00000014u);
            buf.push_back (paramId);
            buf.push_back (srcInsert);
            buf.push_back (dstInsert);
            buf.push_back (0);
            pushU32 (buf, static_cast<uint32_t> (value));
        }

        static void appendEditEvent (std::vector<uint8_t>& buf, uint32_t position, uint32_t targetId, int32_t value)
        {
            pushU32 (buf, position);
            pushU32 (buf, targetId);
            pushU32 (buf, static_cast<uint32_t> (value));
        }

        struct RawAutoPt
        {
            double deltaBeats = 0.0;
            double value = 0.0;
            float tension = 0.0f;
            uint32_t mode = 0;
        };

        void writeAutomationClip (float minVal, float maxVal, const std::vector<RawAutoPt>& pts)
        {
            std::vector<uint8_t> buf;
            pushU32 (buf, 1u); // version
            pushU32 (buf, 0u); // flags
            pushF32 (buf, minVal);
            pushF32 (buf, maxVal);
            pushU32 (buf, static_cast<uint32_t> (pts.size()));
            for (const auto& p : pts)
            {
                pushF64 (buf, p.deltaBeats);
                pushF64 (buf, p.value);
                pushF32 (buf, p.tension);
                pushU32 (buf, p.mode);
            }
            writeData (223, buf);
        }

        void writeAutomationLink (uint16_t autoChannelIndex, uint16_t paramId, uint16_t targetId)
        {
            std::vector<uint8_t> buf;
            pushU16 (buf, 0u);
            pushU16 (buf, autoChannelIndex);
            pushU16 (buf, paramId);
            pushU16 (buf, targetId);
            // Pad to 20 bytes like FL Studio's RemoteCtrl record
            for (int i = 0; i < 12; ++i)
                buf.push_back (0);
            writeData (227, buf);
        }

        void writeFxSlotHeader (uint16_t insertIdx, uint16_t slotIdx, bool enabled)
        {
            std::vector<uint8_t> buf;
            pushU16 (buf, insertIdx);
            pushU16 (buf, slotIdx);
            buf.push_back (enabled ? 1u : 0u);
            writeData (212, buf);
        }

        static std::vector<uint8_t> makeWrapperBlob (uint32_t formatCode,
                                                     const std::string& pluginName,
                                                     const std::string& vendor,
                                                     const std::string& filePath,
                                                     uint32_t idTag,
                                                     const std::vector<uint8_t>& idBytes,
                                                     const std::vector<uint8_t>& rawState)
        {
            std::vector<uint8_t> blob;
            pushU32 (blob, 1u); // wrapper version

            auto addTlv = [&] (uint32_t tag, const std::vector<uint8_t>& payload)
            {
                pushU32 (blob, tag);
                pushU64 (blob, static_cast<uint64_t> (payload.size()));
                blob.insert (blob.end(), payload.begin(), payload.end());
            };

            if (formatCode != 0)
            {
                std::vector<uint8_t> fmt;
                pushU32 (fmt, formatCode);
                addTlv (30u, fmt);
            }
            if (! idBytes.empty())
                addTlv (idTag, idBytes);
            if (! pluginName.empty())
                addTlv (53u, std::vector<uint8_t> (pluginName.begin(), pluginName.end()));
            if (! filePath.empty())
                addTlv (54u, std::vector<uint8_t> (filePath.begin(), filePath.end()));
            if (! vendor.empty())
                addTlv (55u, std::vector<uint8_t> (vendor.begin(), vendor.end()));
            if (! rawState.empty())
                addTlv (1u, rawState);
            return blob;
        }

        std::vector<uint8_t> build() const
        {
            std::vector<uint8_t> out;
            out.reserve (22 + events.size());

            // FLhd chunk
            out.insert (out.end(), { 'F', 'L', 'h', 'd' });
            pushU32 (out, 6u);
            pushU16 (out, static_cast<uint16_t> (fmt));
            pushU16 (out, chanCount);
            pushU16 (out, static_cast<uint16_t> (ticksPerQuarter));

            // FLdt chunk
            out.insert (out.end(), { 'F', 'L', 'd', 't' });
            pushU32 (out, static_cast<uint32_t> (events.size()));
            out.insert (out.end(), events.begin(), events.end());
            return out;
        }

    private:
        static void pushU16 (std::vector<uint8_t>& v, uint16_t x)
        {
            v.push_back (static_cast<uint8_t> (x & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 8) & 0xFFu));
        }

        static void pushU32 (std::vector<uint8_t>& v, uint32_t x)
        {
            v.push_back (static_cast<uint8_t> (x & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 8) & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 16) & 0xFFu));
            v.push_back (static_cast<uint8_t> ((x >> 24) & 0xFFu));
        }

        static void pushU64 (std::vector<uint8_t>& v, uint64_t x)
        {
            for (int i = 0; i < 8; ++i)
                v.push_back (static_cast<uint8_t> ((x >> (i * 8)) & 0xFFu));
        }

        static void pushF32 (std::vector<uint8_t>& v, float f)
        {
            uint32_t u = 0;
            std::memcpy (&u, &f, sizeof (float));
            pushU32 (v, u);
        }

        static void pushF64 (std::vector<uint8_t>& v, double d)
        {
            uint64_t u = 0;
            std::memcpy (&u, &d, sizeof (double));
            pushU64 (v, u);
        }

        static void pushVlq (std::vector<uint8_t>& v, size_t n)
        {
            do
            {
                uint8_t b = static_cast<uint8_t> (n & 0x7Fu);
                n >>= 7u;
                if (n != 0)
                    b |= 0x80u;
                v.push_back (b);
            } while (n != 0);
        }

        int16_t fmt = 0;
        uint16_t chanCount = 0;
        int16_t ticksPerQuarter = 96;
        bool utf16 = true;
        std::vector<uint8_t> events;
    };

    // Helper: write a short synthetic 16-bit stereo WAV file to disk
    bool writeTestWav (const torq::File& target, double sampleRate, int numFrames, double freqHz, torq::AudioFormatManager& formats)
    {
        torq::AudioBuffer<float> buf (2, numFrames);
        for (int i = 0; i < numFrames; ++i)
        {
            const float s = 0.5f * static_cast<float> (std::sin (torq::MathConstants<double>::twoPi * freqHz * i / sampleRate));
            buf.setSample (0, i, s);
            buf.setSample (1, i, s);
        }
        auto snap = AudioEdits::fromBuffer (std::move (buf));
        return AudioFileIO::save (*snap, sampleRate, target, 16, formats).isEmpty();
    }

    //==========================================================================
    // Test 1: Header, PPQ (96 & 384), ANSI (FL 11) vs UTF-16LE (FL 21), milli-BPM

    void testHeaderStringsAndTempo()
    {
        // FL 11.1 (ANSI / Win-1252) at PPQ 96 with legacy tempo + fine milli-BPM
        {
            FlpBuilder b (0, 2, 96, false);
            b.writeAsciiString (199, "11.1.1");
            b.writeU16 (66, 120);          // legacy tempo
            b.writeU32 (156, 128500);      // fine tempo = 128.5 BPM overrides legacy
            b.writeU8 (17, 3);             // 3/4 time
            b.writeU8 (18, 4);             // 4 steps per beat
            b.writeU8 (11, 64);            // 50% global swing
            // Win-1252 string with 'e-acute' (0xE9) -> "Caf\xE9 Beat"
            b.writeFlString (194, u"Caf\u00E9 Beat");
            b.writeText (195, "ANSI comment line");
            b.writeText (206, "House");
            b.writeText (207, "Test Author");

            const auto bytes = b.build();
            const auto parsed = FlpImport::parseBuffer (bytes);
            check (parsed.ok(), "FLP ANSI (11.1.1) parses cleanly");
            check (parsed.project.ppq == 96 && ! parsed.project.useUtf16, "FLP 11.1.1 sets PPQ 96 and ANSI string mode");
            check (std::abs (parsed.project.tempo - 128.5) < 1e-6, "FLP milli-BPM 156 overrides legacy 66 (128.5 BPM)");
            check (parsed.project.beatsPerBar == 3 && parsed.project.stepsPerBeat == 4, "FLP time signature 3/4 parsed");
            check (parsed.project.title == torq::String::fromUTF8 ("Caf\xC3\xA9 Beat"), "FLP ANSI Win-1252 title decoded accurately");
            check (parsed.project.genre == "House" && parsed.project.author == "Test Author", "FLP genre and author parsed");
        }

        // FL 21.2 (UTF-16LE) at PPQ 384 with non-ASCII Unicode title
        {
            FlpBuilder b (0, 1, 384, true);
            b.writeAsciiString (199, "21.2.3.4004");
            b.writeU32 (156, 140250);      // 140.25 BPM
            b.writeFlString (194, u"Tokyo \u97F3\u697D 21");

            const auto bytes = b.build();
            const auto parsed = FlpImport::parseBuffer (bytes);
            check (parsed.ok(), "FLP UTF-16LE (21.2.3) parses cleanly");
            check (parsed.project.ppq == 384 && parsed.project.useUtf16, "FLP 21.2.3 sets PPQ 384 and UTF-16LE mode");
            check (std::abs (parsed.project.tempo - 140.25) < 1e-6, "FLP 21.2.3 milli-BPM 140.25 parsed");
            check (parsed.project.title == torq::String::fromUTF8 ("Tokyo \xE9\x9F\xB3\xE6\xA5\xBD 21"),
                   "FLP UTF-16LE Unicode title decoded accurately");
        }
    }

    //==========================================================================
    // Test 2: Step sequencer zero-length notes -> oneShot, choke groups, Sampler XML round-trip,
    //         unmapped native synth (Sytrus), >16-bar pattern (32 bars)

    void testSamplersPatternsUnmappedSynthAndLongPattern (AudioEngine& engine)
    {
        const auto workDir = torq::File::createTempFile ("flp_test_samplers");
        workDir.createDirectory();

        const auto kickWav = workDir.getChildFile ("Kick.wav");
        const auto hatWav = workDir.getChildFile ("Hat.wav");
        check (writeTestWav (kickWav, 48000.0, 24000, 60.0, engine.formatManager), "created synthetic Kick.wav");
        check (writeTestWav (hatWav, 48000.0, 12000, 4000.0, engine.formatManager), "created synthetic Hat.wav");

        FlpBuilder b (0, 3, 96, true);
        b.writeAsciiString (199, "21.1.0");
        b.writeU32 (156, 120000); // 120 BPM
        b.writeU8 (17, 4);        // 4/4
        b.writeU8 (18, 4);        // 16 steps/bar
        b.writeText (194, "Beat Project");

        // Channel 0: Sampler Kick with zero-length step notes -> oneShot, reverse, cut group 1, root 60
        b.writeU16 (64, 0);
        b.writeU8 (21, 0); // Sampler
        b.writeU8 (0, 1);  // enabled
        b.writeText (203, "Kick");
        b.writeText (196, "Kick.wav");
        b.writeU32 (128, 0x004040FFu); // Red in BGR -> nearest Red
        b.writeU16 (97, 1);            // Insert 1
        b.writeBasicChanParams (6400, 10000, 50, 1, 1, 60, 0x01u); // +50 cents, cut=1, cutBy=1, reverse=1
        b.writeSampleParams (0.1f, 0.9f, 0.0f, 50, 0x01u);

        // Channel 1: Sampler Hat with normal length notes -> loop forward, choke group 3
        b.writeU16 (64, 1);
        b.writeU8 (21, 0);
        b.writeU8 (0, 1);
        b.writeText (203, "Hat");
        b.writeText (196, "Hat.wav");
        b.writeU16 (97, 1); // Also routed to Insert 1 -> creates shared Bus!
        b.writeBasicChanParams (9600, 8000, 0, 3, 3, 62, 0x02u); // pan +50%, cut=3/cutBy=3, loop=1

        // Channel 2: Unmapped FL native synth (Sytrus)
        b.writeU16 (64, 2);
        b.writeU8 (21, 2); // Generator
        b.writeU8 (0, 1);
        b.writeText (201, "Sytrus");
        b.writeText (203, "Lead Sytrus");
        b.writeU16 (97, 2); // Insert 2 (1:1 collapse!)

        // Pattern 1: multi-channel drum + lead pattern (1 bar)
        b.writeU16 (65, 1);
        b.writeText (193, "Main Groove");
        b.writeU32 (150, 0x00FF8040u); // Blue-ish BGR
        {
            std::vector<uint8_t> notes;
            // Kick zero-length step triggers on beats 1 and 2 (ticks 0 and 96)
            FlpBuilder::appendNoteRecord (notes, 0, 0, 0, 0, 60, 0, 120, 64, 0, 64, 120);
            FlpBuilder::appendNoteRecord (notes, 96, 0, 0, 0, 60, 0, 120, 64, 0, 64, 110);
            // Hat held note (duration 48 ticks = eighth note)
            FlpBuilder::appendNoteRecord (notes, 48, 0, 1, 48, 62, 0, 120, 64, 1, 64, 96);
            // Sytrus lead note (duration 192 ticks = half note, MIDI ch 3 -> idx 2)
            FlpBuilder::appendNoteRecord (notes, 0, 0, 2, 192, 72, 0, 120, 64, 2, 64, 100);
            b.writeData (224, notes);
        }

        // Pattern 2: long 32-bar pattern (PPQ 96 * 4 beats = 384 ticks/bar; note ending at bar 32 = 32 * 384 = 12288)
        b.writeU16 (65, 2);
        b.writeText (193, "Epic 32 Bar");
        {
            std::vector<uint8_t> notes;
            FlpBuilder::appendNoteRecord (notes, 31u * 384u, 0, 2, 384u, 64, 0, 120, 64, 0, 64, 100);
            b.writeData (224, notes);
        }

        // Mixer Inserts: Insert 0 (Master), Insert 1 (Drums Bus), Insert 2 (Lead 1:1)
        b.writeText (204, "Master");
        b.writeText (204, "Drums Bus");
        b.writeText (204, "Lead Insert");
        {
            std::vector<uint8_t> mparams;
            // Master volume = 12800 (0 dB), flags = 0
            FlpBuilder::appendMixerParam (mparams, 0xC0u, 0, 0, 12800);
            // Insert 1 (shared bus) volume = 10000, pan = -3200 (-0.5)
            FlpBuilder::appendMixerParam (mparams, 0xC0u, 1, 0, 10000);
            FlpBuilder::appendMixerParam (mparams, 0xC1u, 1, 0, -3200);
            // Insert 2 (1:1 collapse onto Sytrus) volume = 14000, pan = +3200 (+0.5), invertPolarity (bit 2 = 4)
            FlpBuilder::appendMixerParam (mparams, 0xC0u, 2, 0, 14000);
            FlpBuilder::appendMixerParam (mparams, 0xC1u, 2, 0, 3200);
            FlpBuilder::appendMixerParam (mparams, 0xC3u, 2, 0, 0x04);
            b.writeData (236, mparams);
        }

        const auto flpFile = workDir.getChildFile ("BeatProject.flp");
        const auto flpBytes = b.build();
        flpFile.replaceWithData (flpBytes.data(), flpBytes.size());

        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        auto res = FlpImport::importFile (flpFile, engine.formatManager, opts);

        check (res.ok(), "BeatProject.flp imports cleanly: " + res.loaded.error);
        check (res.report.instrumentTracks == 3, "3 instrument tracks created (Kick, Hat, Sytrus)");
        check (res.report.samplesResolved == 2 && res.report.missingSamples.isEmpty(), "both sampler WAVs resolved");
        check (res.report.unmappedPlugins.size() == 1 && res.report.unmappedPlugins[0].contains ("Sytrus"),
               "Sytrus recorded in Report::unmappedPlugins");
        check (res.report.patternsImported == 2, "2 patterns imported");
        check (res.report.busesCreated == 1, "shared Insert 1 created 1 Bus while Insert 2 collapsed 1:1");

        // Verify 32-bar pattern bars count
        const SessionPattern* pat1 = nullptr;
        const SessionPattern* pat2 = nullptr;
        for (const auto& p : res.loaded.state.patterns)
        {
            if (p.name == "Main Groove") pat1 = &p;
            if (p.name == "Epic 32 Bar") pat2 = &p;
        }
        check (pat1 != nullptr && pat1->bars == 1 && pat1->channels.size() == 3,
               "Main Groove pattern has 1 bar and 3 active channels (including Sytrus MIDI)");
        check (pat2 != nullptr && pat2->bars == 32,
               "Epic 32 Bar pattern preserves bars == 32 without clamping to 16");

        // Verify Sytrus track has empty effects (unmapped), MIDI intact, and 1:1 mixer collapse applied
        torq::uint32 kickTrackId = 0, hatTrackId = 0, sytrusTrackId = 0, drumsBusId = 0;
        for (const auto& t : res.loaded.state.tracks)
        {
            if (t.name == "Kick") kickTrackId = t.id;
            if (t.name == "Hat") hatTrackId = t.id;
            if (t.name == "Lead Sytrus") sytrusTrackId = t.id;
            if (t.isBus && ! t.isMaster && t.name == "Drums Bus") drumsBusId = t.id;
        }
        check (kickTrackId != 0 && hatTrackId != 0 && sytrusTrackId != 0 && drumsBusId != 0,
               "expected tracks and Drums Bus created");

        const auto* kickTrack = res.loaded.state.findTrack (kickTrackId);
        const auto* hatTrack = res.loaded.state.findTrack (hatTrackId);
        const auto* sytrusTrack = res.loaded.state.findTrack (sytrusTrackId);
        const auto* drumsBus = res.loaded.state.findTrack (drumsBusId);

        check (kickTrack != nullptr && kickTrack->outputBusId == drumsBusId && hatTrack != nullptr && hatTrack->outputBusId == drumsBusId,
               "Kick and Hat both route to shared Drums Bus");
        check (drumsBus != nullptr && std::abs (drumsBus->pan - (-0.5f)) < 0.02f,
               "Drums Bus preserves Insert 1 pan (-0.5)");
        check (sytrusTrack != nullptr && sytrusTrack->outputBusId == 0 && sytrusTrack->invertPolarity
                   && std::abs (sytrusTrack->pan - 0.5f) < 0.02f && sytrusTrack->gainDb > 1.0f,
               "Sytrus Insert 2 collapsed 1:1 onto track (pan +0.5, polarity invert, positive gain)");
        check (res.loaded.effects.count (sytrusTrackId) == 0,
               "Unmapped Sytrus track has no attached effects XML");

        // Verify zero-length step note converted to 1-step duration (at 120 BPM, 48 kHz: 1/16 note = 6000 frames)
        if (pat1 != nullptr)
        {
            const auto* kickCh = pat1->findChannel (kickTrackId);
            check (kickCh != nullptr && kickCh->notes.size() == 2 && kickCh->notes[0].length == 6000,
                   "Zero-length step note converted to 1-step duration (6000 frames at 120 BPM / 48 kHz)");
            const auto* sytrusCh = pat1->findChannel (sytrusTrackId);
            check (sytrusCh != nullptr && sytrusCh->notes.size() == 1 && sytrusCh->notes[0].pitch == 72 && sytrusCh->channel == 3,
                   "Unmapped Sytrus keeps intact MIDI note (pitch 72, channel 3)");
        }

        // End-to-end verification: load generated <EFFECTS> XML through AudioEngine::loadTrackEffects!
        engine.session.reset (res.loaded.state, {});
        engine.clearTrackEffects();
        bool loadedDone = false;
        torq::String loadErrors;
        engine.loadTrackEffects (res.loaded.effects, [&] (const torq::String& err)
        {
            loadErrors = err;
            loadedDone = true;
        });
        check (runUntil ([&] { return loadedDone; }, 5000) && loadErrors.isEmpty(),
               "AudioEngine::loadTrackEffects restores generated Sampler <EFFECTS> XML with zero errors: " + loadErrors);

        auto* kickSampler = dynamic_cast<BuiltInEffects::SamplerProcessor*> (engine.getTrackEffects().getInstrument (kickTrackId));
        auto* hatSampler = dynamic_cast<BuiltInEffects::SamplerProcessor*> (engine.getTrackEffects().getInstrument (hatTrackId));
        check (kickSampler != nullptr && hatSampler != nullptr, "Both Sampler tracks instantiated as SamplerProcessor");

        if (kickSampler != nullptr)
        {
            const auto zones = kickSampler->getZones();
            check (zones.size() == 1 && zones[0].sample != nullptr
                       && zones[0].oneShot && zones[0].reverse && zones[0].choke == 1
                       && zones[0].root == 60 && std::abs (zones[0].tune - 50.0f) < 0.1f
                       && zones[0].start == 2400 && zones[0].end == 21600,
                   "Kick Sampler zone restored identically (sample loaded, oneShot, reverse, choke=1, root=60, tune=+50ct, start/end trim)");
        }

        if (hatSampler != nullptr)
        {
            const auto zones = hatSampler->getZones();
            check (zones.size() == 1 && zones[0].sample != nullptr
                       && ! zones[0].oneShot && zones[0].loop == 1 && zones[0].choke == 3
                       && zones[0].root == 62 && std::abs (zones[0].pan - 50.0f) < 1.0f,
                   "Hat Sampler zone restored identically (sample loaded, loop=forward, choke=3, root=62, pan=+50%)");
        }

        check (res.report.summaryText().contains ("Beat Project") && res.report.summaryText().contains ("Sytrus"),
               "Report::summaryText includes project title and unmapped plugin details");

        engine.clearTrackEffects();
        workDir.deleteRecursively();
    }

    //==========================================================================
    // Test 3: Playlist trimmed/offset/looped pattern clips, mixed folder splitting,
    //         audio clips, and time markers

    void testPlaylistClipsMixedFolderAndMarkers (AudioEngine& engine)
    {
        const auto workDir = torq::File::createTempFile ("flp_test_playlist");
        workDir.createDirectory();

        const auto loopWav = workDir.getChildFile ("VocalStem.wav");
        check (writeTestWav (loopWav, 44100.0, 88200, 330.0, engine.formatManager),
               "created 2-second 44.1 kHz VocalStem.wav (tests resampling to 48 kHz)");

        FlpBuilder b (0, 2, 96, true);
        b.writeAsciiString (199, "20.8.4");
        b.writeU32 (156, 120000); // 120 BPM (1 bar = 384 ticks = 2.0 s = 96000 frames at 48 kHz)
        b.writeU8 (17, 4);
        b.writeU8 (18, 4);

        // Channel 0: Sampler
        b.writeU16 (64, 0);
        b.writeU8 (21, 0);
        b.writeText (203, "Synth");

        // Channel 1: Audio Clip (with +3 semitones pitch shift)
        b.writeU16 (64, 1);
        b.writeU8 (21, 4); // AudioClip
        b.writeU8 (0, 1);
        b.writeText (203, "Vocal Stem");
        b.writeText (196, "VocalStem.wav");
        b.writeBasicChanParams (6400, 10000, 300); // +3 semitones

        // Pattern 1 (1 bar = 384 ticks)
        b.writeU16 (65, 1);
        b.writeText (193, "Chords");
        {
            std::vector<uint8_t> notes;
            FlpBuilder::appendNoteRecord (notes, 0, 0, 0, 384, 60, 0, 120, 64, 0, 64, 100);
            b.writeData (224, notes);
        }

        // FL 20+ Arrangement 0
        {
            std::vector<uint8_t> arrId { 0, 0, 0, 0 };
            b.writeData (241, arrId);
            b.writeText (242, "Main Arrangement");
        }

        // Playlist track 1: Pattern-only track (rawTrack = 500 - 1 = 499 in FL 20+)
        b.writePlaylistTrackInfo (1, 0x00FF8020u, 0, 1, "Chords Lane");
        // Playlist track 2: MIXED track (both Pattern clip + Audio clip -> split into Folder!)
        b.writePlaylistTrackInfo (2, 0x0040E040u, 0, 1, "Mixed Lane");

        {
            std::vector<uint8_t> items;
            // Track 1 (499): Pattern 1 trimmed/offset: starts at bar 1 (384 ticks), offset 96 ticks (1 beat), length 192 ticks (2 beats), muted
            FlpBuilder::appendPlaylistPatternItem (items, 384, 1, 192, 499, 0x2000u, 96, -1);
            // Track 1 (499): Pattern 1 extended/looped: starts at bar 2 (768 ticks), length 768 ticks (2 bars -> loops 1-bar pattern!)
            FlpBuilder::appendPlaylistPatternItem (items, 768, 1, 768, 499, 0, -1, -1);

            // Track 2 (498): Mixed -> Pattern 1 at bar 0 + Audio Clip (ch 1) at bar 1 with 0.5s offset
            FlpBuilder::appendPlaylistPatternItem (items, 0, 1, 384, 498, 0, -1, -1);
            FlpBuilder::appendPlaylistAudioItem (items, 384, 1, 192, 498, 0, 0.5f, -1.0f);
            b.writeData (233, items);
        }

        // Time markers: Intro at tick 0, Chorus at bar 2 (768 ticks), and 3/4 time sig change at bar 4 (1536 ticks)
        b.writeTimeMarker (0, 0, 0, 0, "Intro");
        b.writeTimeMarker (768, 0, 0, 0, "Chorus");
        b.writeTimeMarker (1536, 8, 3, 4, "Bridge 3/4");

        const auto flpFile = workDir.getChildFile ("Arrangement.flp");
        const auto bytes = b.build();
        flpFile.replaceWithData (bytes.data(), bytes.size());

        auto res = FlpImport::importFile (flpFile, engine.formatManager, { 48000.0, {}, {} });
        check (res.ok(), "Arrangement.flp imports cleanly: " + res.loaded.error);
        check (res.report.patternClipsPlaced == 3, "3 pattern clips placed");
        check (res.report.audioClipsPlaced == 1 && res.report.audioTracks == 1, "1 audio clip on 1 audio track");
        check (res.report.markersImported == 3, "3 playlist time markers imported");

        // Verify Chords Lane pattern clips (trimmed/offset/muted + extended/looped)
        const SessionTrack* chordsTrack = nullptr;
        const SessionTrack* mixedFolder = nullptr;
        const SessionTrack* mixedPat = nullptr;
        const SessionTrack* mixedAud = nullptr;

        for (const auto& t : res.loaded.state.tracks)
        {
            if (t.isPattern && t.name == "Chords Lane") chordsTrack = &t;
            if (t.isFolder && t.name == "Mixed Lane") mixedFolder = &t;
            if (t.isPattern && t.name == "Mixed Lane (Patterns)") mixedPat = &t;
            if (! t.isPattern && ! t.isInstrument && ! t.isBus && ! t.isControl() && t.name == "Mixed Lane (Audio)") mixedAud = &t;
        }

        check (chordsTrack != nullptr && chordsTrack->noteClips.size() == 2,
               "Pattern-only playlist track creates Pattern Track with 2 linked NoteClips");
        if (chordsTrack != nullptr && chordsTrack->noteClips.size() == 2)
        {
            const auto& c0 = chordsTrack->noteClips[0];
            const auto& c1 = chordsTrack->noteClips[1];
            check (c0.position == 96000 && c0.offset == 24000 && c0.length == 48000 && c0.loopLength == 0 && c0.muted,
                   "Trimmed pattern clip preserves position, offset, length, non-looping, and muted flag");
            check (c1.position == 192000 && c1.offset == 0 && c1.length == 192000 && c1.loopLength == 96000 && ! c1.muted,
                   "Extended pattern clip sets loopLength to 1-bar pattern length (96000 frames)");
        }

        check (mixedFolder != nullptr && mixedPat != nullptr && mixedAud != nullptr
                   && mixedPat->folderId == mixedFolder->id && mixedAud->folderId == mixedFolder->id,
               "Mixed playlist track splits into sibling Pattern + Audio tracks inside named Folder");

        if (mixedAud != nullptr && mixedAud->clips.size() == 1)
        {
            const auto& ac = mixedAud->clips[0];
            check (ac.position == 96000 && ac.offset == 24000 && ac.length == 48000
                       && ac.audio != nullptr && std::abs (ac.effects.semitones - 3.0) < 0.01,
                   "Audio clip resampled to 48 kHz with exact position, 0.5s offset (24000), length (48000), and +3 st pitch");
        }

        // Verify markers + time signature change
        check (res.loaded.state.markers.size() == 3 && res.loaded.state.markers[0].name == "Intro"
                   && res.loaded.state.markers[1].name == "Chorus" && res.loaded.state.markers[1].start == 192000,
               "Markers imported with accurate sample positions");
        check (res.loaded.state.tempoChanges.size() == 1
                   && res.loaded.state.tempoChanges[0].bar == 4 && res.loaded.state.tempoChanges[0].beatsPerBar == 3,
               "Time signature marker creates SessionState::tempoChanges entry (3/4 at bar 4)");

        workDir.deleteRecursively();
    }

    //==========================================================================
    // Test 4: Zipped Loop Package (.zip) extraction + default folder + zip-slip rejection

    void testZipExtractionAndZipSlip (AudioEngine& engine)
    {
        const auto workDir = torq::File::createTempFile ("flp_test_zip");
        workDir.createDirectory();

        // Create a valid WAV and FLP referencing it via Windows backslash path
        const auto srcWav = workDir.getChildFile ("Snare.wav");
        check (writeTestWav (srcWav, 48000.0, 12000, 220.0, engine.formatManager), "created Snare.wav for zip");

        FlpBuilder b (0, 1, 96, true);
        b.writeAsciiString (199, "24.1.0");
        b.writeU32 (156, 130000);
        b.writeText (194, "Zipped Song");
        b.writeU16 (64, 0);
        b.writeU8 (21, 0);
        b.writeText (203, "Snare");
        b.writeText (196, "C:\\Users\\Demo\\Samples\\Snare.wav");

        const auto srcFlp = workDir.getChildFile ("ZippedSong.flp");
        const auto flpBytes = b.build();
        srcFlp.replaceWithData (flpBytes.data(), flpBytes.size());

        // Build clean Zipped Loop Package
        const auto zipFile = workDir.getChildFile ("MyLoopPack.zip");
        {
            torq::ZipFile::Builder zb;
            zb.addFile (srcFlp, 6, "ZippedSong.flp");
            zb.addFile (srcWav, 6, "Samples/Snare.wav");
            torq::FileOutputStream out (zipFile);
            check (zb.writeToStream (out), "created valid MyLoopPack.zip");
        }

        // Remove source files so resolution MUST come from extracted ZIP directory
        srcFlp.deleteFile();
        srcWav.deleteFile();

        check (FlpImport::isFlpOrZipProject (zipFile), "isFlpOrZipProject recognizes valid .zip loop package");

        auto res = FlpImport::importFile (zipFile, engine.formatManager, { 48000.0, {}, {} });
        const auto expectedExtractDir = workDir.getChildFile ("MyLoopPack Imported Files");
        check (res.ok(), "Zipped Loop Package imports cleanly: " + res.loaded.error);
        check (expectedExtractDir.isDirectory() && expectedExtractDir.getChildFile ("Samples/Snare.wav").existsAsFile(),
               "Default ZIP extraction creates '<ProjectName> Imported Files/' beside the .zip");
        check (res.report.samplesResolved == 1 && res.report.missingSamples.isEmpty(),
               "Windows path sample resolved automatically from extracted ZIP directory");

        // Test ZIP-slip rejection ("../evil.wav")
        const auto evilZip = workDir.getChildFile ("EvilTraversal.zip");
        {
            const auto dummy = workDir.getChildFile ("dummy.txt");
            dummy.replaceWithText ("nope");
            const auto tmpFlp = workDir.getChildFile ("ok.flp");
            tmpFlp.replaceWithData (flpBytes.data(), flpBytes.size());

            torq::ZipFile::Builder zb;
            zb.addFile (tmpFlp, 0, "ok.flp");
            zb.addFile (dummy, 0, "../escaped.wav");
            torq::FileOutputStream out (evilZip);
            (void) zb.writeToStream (out);
            dummy.deleteFile();
            tmpFlp.deleteFile();
        }

        auto evilRes = FlpImport::importFile (evilZip, engine.formatManager, { 48000.0, {}, {} });
        check (! evilRes.ok() && evilRes.loaded.error.containsIgnoreCase ("traversal"),
               "ZIP-slip path traversal entry ('../escaped.wav') is rejected cleanly");
        check (! workDir.getParentDirectory().getChildFile ("escaped.wav").exists(),
               "No file written outside extraction folder on ZIP-slip rejection");

        // Non-FLP ZIP should not be recognized as an FLP project
        const auto plainZip = workDir.getChildFile ("PlainArchive.zip");
        {
            const auto readme = workDir.getChildFile ("readme.txt");
            readme.replaceWithText ("hello");
            torq::ZipFile::Builder zb;
            zb.addFile (readme, 0, "readme.txt");
            torq::FileOutputStream out (plainZip);
            (void) zb.writeToStream (out);
            readme.deleteFile();
        }
        check (! FlpImport::isFlpOrZipProject (plainZip), "isFlpOrZipProject returns false for .zip without .flp");

        workDir.deleteRecursively();
    }

    //==========================================================================
    // Test 5: Malformed & truncated inputs (bounds safety, no UB, no crashes)

    void testMalformedAndTruncatedInputs (AudioEngine& engine)
    {
        // Empty & short buffers
        check (! FlpImport::parseBuffer ({}).ok(), "Empty buffer rejected cleanly");
        const std::vector<uint8_t> shortBuf { 'F', 'L', 'h', 'd', 6, 0, 0, 0 };
        check (! FlpImport::parseBuffer (shortBuf).ok(), "Short buffer rejected cleanly");

        // Wrong magic
        std::vector<uint8_t> badMagic (32, 0);
        std::memcpy (badMagic.data(), "RIFF", 4);
        check (! FlpImport::parseBuffer (badMagic).ok(), "Non-FLhd magic rejected cleanly");

        // Negative SMPTE PPQ
        {
            FlpBuilder b (0, 0, -24, true);
            const auto bytes = b.build();
            const auto parsed = FlpImport::parseBuffer (bytes);
            check (! parsed.ok() && parsed.error.containsIgnoreCase ("SMPTE"),
                   "Negative SMPTE PPQ rejected cleanly with descriptive error");
        }

        // Truncated VLQ payload (claims 10000 bytes, only 4 bytes follow)
        {
            std::vector<uint8_t> trunc {
                'F','L','h','d', 6,0,0,0, 0,0, 0,0, 96,0,
                'F','L','d','t', 8,0,0,0,
                194, 0x90, 0x4E, 'a', 'b', 'c', 'd' // event 194, VLQ=10000, only 4 bytes
            };
            const auto parsed = FlpImport::parseBuffer (trunc);
            check (parsed.ok() && ! parsed.project.parseWarnings.isEmpty(),
                   "Truncated VLQ payload handled safely without OOB and records warning");
        }

        // Overlong VLQ (> 5 bytes continuation bits)
        {
            std::vector<uint8_t> badVlq {
                'F','L','h','d', 6,0,0,0, 0,0, 0,0, 96,0,
                'F','L','d','t', 8,0,0,0,
                194, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00
            };
            const auto parsed = FlpImport::parseBuffer (badVlq);
            check (parsed.ok() && ! parsed.project.parseWarnings.isEmpty(),
                   "Overlong VLQ (> 5 bytes) rejected safely with warning");
        }

        // Every prefix truncation of a real synthetic .flp must never crash
        FlpBuilder full (0, 1, 96, true);
        full.writeAsciiString (199, "21.0.0");
        full.writeU32 (156, 125000);
        full.writeU16 (64, 0);
        full.writeText (203, "Kick");
        full.writeU16 (65, 1);
        std::vector<uint8_t> notes;
        FlpBuilder::appendNoteRecord (notes, 0, 0, 0, 96, 60);
        full.writeData (224, notes);
        const auto fullBytes = full.build();

        bool allSafe = true;
        for (size_t cut = 0; cut <= fullBytes.size(); ++cut)
        {
            auto p = FlpImport::parseBuffer (std::span<const uint8_t> (fullBytes.data(), cut));
            if (p.ok())
            {
                auto s = FlpImport::buildSession (p.project, torq::File(), engine.formatManager, { 48000.0, {}, {} });
                if (! s.ok())
                    allSafe = false;
            }
        }
        check (allSafe, "All byte-by-byte prefix truncations parse and build without error or crash");
    }

    //==========================================================================
    // Test 6 (Phase 2): Automation Clip parsing & curve baking (linear, hold,
    //         single-curve tension < 0.5% error, trimmed/repeated placements) + bar-quantized tempo

    void testAutomationClipsAndTempoQuantization (AudioEngine& engine)
    {
        FlpBuilder b (0, 5, 96, true);
        b.writeAsciiString (199, "21.2.0");
        b.writeU32 (156, 120000); // 120 BPM (1 beat = 24000 frames, 1 bar = 96000 frames at 48 kHz)
        b.writeU8 (17, 4);
        b.writeU8 (18, 4);

        // Channel 0: Sampler routed to Insert 1 (1:1 collapse)
        b.writeU16 (64, 0);
        b.writeU8 (21, 0);
        b.writeText (203, "Lead");
        b.writeU16 (97, 1);

        // Channel 1: Automation Clip -> Insert 1 Pan (linear 0.0 -> 1.0 over 2 beats, then hold at 0.25 for 2 beats)
        b.writeU16 (64, 1);
        b.writeU8 (21, 5);
        b.writeText (203, "PanAuto");
        b.writeAutomationClip (0.0f, 1.0f, {
            { 0.0, 0.0, 0.0f, 0u }, // linear singleCurve
            { 2.0, 1.0, 0.0f, 2u }, // hold mode for [2..4] beats
            { 2.0, 0.25, 0.0f, 0u }
        });
        // Link channel 1 -> Insert 1 Pan (targetId = 0x4000 | (1 << 6), paramId = 0x00C1)
        b.writeAutomationLink (1u, 0x00C1u, static_cast<uint16_t> (0x4000u | (1u << 6)));

        // Channel 2: Automation Clip -> Insert 1 Volume (curved singleCurve tension +0.6, range [0.2, 0.8])
        b.writeU16 (64, 2);
        b.writeU8 (21, 5);
        b.writeText (203, "VolCurve");
        b.writeAutomationClip (0.2f, 0.8f, {
            { 0.0, 0.0, 0.6f, 0u }, // curved singleCurve tension +0.6 over 4 beats
            { 4.0, 1.0, 0.0f, 0u }
        });
        b.writeAutomationLink (2u, 0x00C0u, static_cast<uint16_t> (0x4000u | (1u << 6)));

        // Channel 3: Tempo Automation Clip (120 BPM at bar 0 -> 140 BPM at bar 2, linear)
        // FL tempo normalized: (120 - 10) / 512 = 0.21484375, (140 - 10) / 512 = 0.25390625
        b.writeU16 (64, 3);
        b.writeU8 (21, 5);
        b.writeText (203, "TempoRamp");
        b.writeAutomationClip (0.0f, 1.0f, {
            { 0.0, (120.0 - 10.0) / 512.0, 0.0f, 0u },
            { 8.0, (140.0 - 10.0) / 512.0, 0.0f, 0u }
        });
        b.writeAutomationLink (3u, 5u, 0x8000u); // Global Tempo

        // Playlist placements:
        // - PanAuto placed at tick 0 (len 384 = 4 beats, offset 0), repeated trimmed at tick 768 (offset 1.0 beat, len 96 = 1 beat),
        //   plus a MUTED placement at tick 1152 that must be ignored!
        // - VolCurve placed at tick 0 (len 384 = 4 beats)
        // - TempoRamp placed at tick 0 (len 768 = 8 beats = 2 bars)
        {
            std::vector<uint8_t> items;
            FlpBuilder::appendPlaylistAudioItem (items, 0u,    1u, 384u, 499u, 0u,      -1.0f, -1.0f);
            FlpBuilder::appendPlaylistAudioItem (items, 768u,  1u, 96u,  499u, 0u,       1.0f, -1.0f); // trimmed start at beat 1.0
            FlpBuilder::appendPlaylistAudioItem (items, 1152u, 1u, 192u, 499u, 0x2000u, -1.0f, -1.0f); // muted -> skipped!
            FlpBuilder::appendPlaylistAudioItem (items, 0u,    2u, 384u, 498u, 0u,      -1.0f, -1.0f);
            FlpBuilder::appendPlaylistAudioItem (items, 0u,    3u, 768u, 497u, 0u,      -1.0f, -1.0f);
            b.writeData (233, items);
        }

        const auto bytes = b.build();
        const auto parsed = FlpImport::parseBuffer (bytes);
        check (parsed.ok(), "Phase 2 automation FLP parses cleanly");
        check (parsed.project.automationClips.size() == 3, "Parsed 3 automation clips from event 223");
        check (parsed.project.automationLinks.size() == 3, "Parsed 3 automation links from event 227");

        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        const auto res = FlpImport::buildSession (parsed.project, torq::File(), engine.formatManager, opts);
        check (res.ok(), "Phase 2 automation session builds cleanly");
        check (res.report.automationClipsBaked == 3, "All 3 automation clips baked (pan, volume, tempo)");

        // Verify Tempo Automation bar quantization + honest warning
        check (std::abs (res.loaded.state.tempo - 120.0) < 0.2, "Tempo at bar 0 is 120 BPM");
        check (res.loaded.state.tempoChanges.size() >= 2, "Tempo automation produced bar-quantized tempoChanges at bar 1 and bar 2");
        if (res.loaded.state.tempoChanges.size() >= 2)
        {
            check (res.loaded.state.tempoChanges[0].bar == 1
                       && std::abs (res.loaded.state.tempoChanges[0].tempo - 130.0) < 0.5,
                   "Tempo at bar 1 quantized cleanly to ~130 BPM");
            check (res.loaded.state.tempoChanges[1].bar == 2
                       && std::abs (res.loaded.state.tempoChanges[1].tempo - 140.0) < 0.5,
                   "Tempo at bar 2 quantized cleanly to ~140 BPM");
        }

        bool hasTempoWarn = false;
        for (const auto& w : res.report.warnings)
            if (w.containsIgnoreCase ("Tempo automation") && w.containsIgnoreCase ("bar"))
                hasTempoWarn = true;
        check (hasTempoWarn, "Report::warnings notes sub-bar tempo ramps were quantized to bar boundaries");

        // Verify Lead track envelopes + AutomationMode::read
        const SessionTrack* lead = nullptr;
        for (const auto& t : res.loaded.state.tracks)
            if (t.name == "Lead")
                lead = &t;
        check (lead != nullptr, "Lead track found");

        if (lead != nullptr)
        {
            check (lead->automationMode == AutomationMode::read, "Automated track has AutomationMode::read");
            check (! lead->panEnvelope.isEmpty(), "Pan automation baked onto Lead panEnvelope");
            check (! lead->volumeEnvelope.isEmpty(), "Curved volume automation baked onto Lead volumeEnvelope");

            const auto tm = res.loaded.state.tempoMap();
            const torq::int64 fBeat0 = tm.frameAtBeatPosition (0.0);
            const torq::int64 fBeat1 = tm.frameAtBeatPosition (1.0);
            const torq::int64 fBeat2 = tm.frameAtBeatPosition (2.0);
            const torq::int64 fBeat3 = tm.frameAtBeatPosition (3.0);
            const torq::int64 fBeat4 = tm.frameAtBeatPosition (4.0);
            const torq::int64 fBeat8 = tm.frameAtBeatPosition (8.0);
            const torq::int64 fBeat9 = tm.frameAtBeatPosition (9.0);

            // Linear span [0..2 beats]: -1.0 -> 0.0 -> +1.0
            check (std::abs (lead->panEnvelope.valueAt (fBeat0) - (-1.0f)) < 0.02f, "Pan at beat 0 is -1.0");
            check (std::abs (lead->panEnvelope.valueAt (fBeat1) - 0.0f) < 0.02f, "Pan at beat 1 (linear mid) is 0.0");
            check (std::abs (lead->panEnvelope.valueAt (fBeat2) - 1.0f) < 0.02f, "Pan at beat 2 is +1.0");

            // Hold span [2..4 beats]: stays +1.0 at beat 3, jumps to -0.5 (raw 0.25) at beat 4
            check (std::abs (lead->panEnvelope.valueAt (fBeat3) - 1.0f) < 0.02f, "Hold segment stays flat at +1.0 through beat 3");
            check (std::abs (lead->panEnvelope.valueAt (fBeat4) - (-0.5f)) < 0.02f, "Hold segment steps to -0.5 at beat 4");

            // Trimmed/repeated placement at beat 8 (offset 1.0 beat, len 1 beat -> pan 0.0 -> +1.0)
            check (std::abs (lead->panEnvelope.valueAt (fBeat8) - 0.0f) < 0.03f, "Trimmed repeated placement starts at offset beat 1 value (0.0)");
            check (std::abs (lead->panEnvelope.valueAt (fBeat9) - 1.0f) < 0.03f, "Trimmed repeated placement reaches +1.0 at beat 9");

            // Linear + hold + trimmed placement should stay sparse (not densely oversampled)
            check (lead->panEnvelope.points.size() <= 12u, "Linear/hold automation stays sparse (" + torq::String (static_cast<int> (lead->panEnvelope.points.size())) + " pts)");

            // Muted placement at beat 12 must not add points past beat 9
            check (lead->panEnvelope.points.back().frame <= fBeat9 + 2, "Muted automation clip placement was ignored");

            // Curved single-curve tension (+0.6) accuracy check (< 0.5% of 72 dB span = 0.36 dB across 20 test samples)
            check (lead->volumeEnvelope.points.size() > 4u, "Curved single-curve tension adaptively subdivided");
            double maxRelErr = 0.0;
            for (int k = 0; k <= 20; ++k)
            {
                const double u = static_cast<double> (k) / 20.0;
                const torq::int64 f = tm.frameAtBeatPosition (u * 4.0);
                const float bakedDb = lead->volumeEnvelope.valueAt (f);

                const double curveY = FlpImport::evaluateAutomationCurve (u, 0.0, 1.0, 0.6f, 0u);
                const double ranged = 0.2 + curveY * (0.8 - 0.2);
                const double ratio = (ranged * 16000.0) / 12800.0;
                const double expectedDb = std::clamp (20.0 * std::log10 (std::max (std::pow (ratio, 2.9), 1.0e-6)), -60.0, 12.0);
                const double relErr = std::abs (static_cast<double> (bakedDb) - expectedDb) / 72.0;
                maxRelErr = std::max (maxRelErr, relErr);
            }
            check (maxRelErr < 0.005, "Curved single-curve tension envelope stays within < 0.5% error (max=" + torq::String (maxRelErr * 100.0, 3) + "%)");
        }
    }

    //==========================================================================
    // Test 7 (Phase 2): Pattern Edit Events -> PatternChannel::lanes (CC 1 Mod Wheel + Pitch Bend)

    void testPatternEditEventsToControllerLanes (AudioEngine& engine)
    {
        FlpBuilder b (0, 1, 96, true);
        b.writeAsciiString (199, "21.2.0");
        b.writeU32 (156, 120000);
        b.writeU8 (17, 4);
        b.writeU8 (18, 4);

        b.writeU16 (64, 0);
        b.writeU8 (21, 0);
        b.writeText (203, "SynthLead");

        b.writeU16 (65, 1);
        b.writeText (193, "ModPattern");
        {
            std::vector<uint8_t> notes;
            FlpBuilder::appendNoteRecord (notes, 0u, 0u, 0u, 384u, 60u);
            b.writeData (224, notes);
        }
        {
            std::vector<uint8_t> ee;
            // Channel 0, CC 1 (Mod Wheel: targetId = (0 << 16) | (0x1000 + 1))
            FlpBuilder::appendEditEvent (ee, 0u,   0x00001001u, 0);
            FlpBuilder::appendEditEvent (ee, 96u,  0x00001001u, 64);
            FlpBuilder::appendEditEvent (ee, 192u, 0x00001001u, 127);
            // Channel 0, Pitch Bend (targetId = (0 << 16) | 0x1080)
            FlpBuilder::appendEditEvent (ee, 0u,   0x00001080u, 8192);
            FlpBuilder::appendEditEvent (ee, 96u,  0x00001080u, 16383);
            FlpBuilder::appendEditEvent (ee, 192u, 0x00001080u, 0);
            b.writeData (225, ee);
        }

        const auto parsed = FlpImport::parseBuffer (b.build());
        check (parsed.ok(), "Pattern edit events FLP parses cleanly");
        const auto res = FlpImport::buildSession (parsed.project, torq::File(), engine.formatManager, { 48000.0, {}, {} });
        check (res.ok(), "Pattern edit events session builds cleanly");
        check (res.report.editEventLanes == 2, "Report::editEventLanes counts 2 lanes (CC 1 + Pitch Bend)");

        torq::uint32 synthTrackId = 0;
        for (const auto& t : res.loaded.state.tracks)
            if (t.name == "SynthLead")
                synthTrackId = t.id;

        check (! res.loaded.state.patterns.empty() && synthTrackId != 0, "Pattern and SynthLead track created");
        if (! res.loaded.state.patterns.empty() && synthTrackId != 0)
        {
            const auto* pCh = res.loaded.state.patterns[0].findChannel (synthTrackId);
            check (pCh != nullptr && pCh->lanes.size() == 2, "PatternChannel has 2 ControllerLanes");
            if (pCh != nullptr)
            {
                const ControllerLane* cc1 = nullptr;
                const ControllerLane* pb = nullptr;
                for (const auto& l : pCh->lanes)
                {
                    if (l.controller == 1) cc1 = &l;
                    if (l.controller == ControllerLane::pitchBend) pb = &l;
                }
                check (cc1 != nullptr && cc1->envelope.points.size() == 3, "CC 1 Mod Wheel lane has 3 points");
                if (cc1 != nullptr && cc1->envelope.points.size() == 3)
                {
                    check (std::abs (cc1->envelope.points[0].value - 0.0f) < 0.01f
                               && std::abs (cc1->envelope.points[1].value - (64.0f / 127.0f)) < 0.02f
                               && std::abs (cc1->envelope.points[2].value - 1.0f) < 0.01f
                               && cc1->envelope.points[1].frame == 24000,
                           "CC 1 Mod Wheel points have accurate frames and normalized values");
                }
                check (pb != nullptr && pb->envelope.points.size() == 3, "Pitch Bend lane has 3 points");
                if (pb != nullptr && pb->envelope.points.size() == 3)
                {
                    check (std::abs (pb->envelope.points[0].value - 0.5f) < 0.01f
                               && std::abs (pb->envelope.points[1].value - 1.0f) < 0.01f
                               && std::abs (pb->envelope.points[2].value - 0.0f) < 0.01f,
                           "Pitch Bend lane maps center (0.5), max (1.0), and min (0.0) accurately");
                }
            }
        }
    }

    //==========================================================================
    // Test 8 (Phase 2): Mixer Insert FX slot mapping (all core stock FX + unmapped warning)
    //         + 0%-level sidechain wiring + AudioEngine::loadTrackEffects round-trip

    void testMixerFxMappingAndSidechains (AudioEngine& engine)
    {
        FlpBuilder b (0, 4, 96, true);
        b.writeAsciiString (199, "21.2.0");
        b.writeU32 (156, 128000);
        b.writeU8 (17, 4);
        b.writeU8 (18, 4);

        // Ch 0: Kick -> Insert 1 (1:1)
        b.writeU16 (64, 0); b.writeU8 (21, 0); b.writeText (203, "Kick"); b.writeU16 (97, 1);
        // Ch 1: Bass -> Insert 2 (1:1, receives 0% sidechain from Insert 1)
        b.writeU16 (64, 1); b.writeU8 (21, 0); b.writeText (203, "Bass"); b.writeU16 (97, 2);
        // Ch 2 & Ch 3: Synth A & Synth B -> Insert 3 (shared Bus!)
        b.writeU16 (64, 2); b.writeU8 (21, 0); b.writeText (203, "SynthA"); b.writeU16 (97, 3);
        b.writeU16 (64, 3); b.writeU8 (21, 0); b.writeText (203, "SynthB"); b.writeU16 (97, 3);

        // Insert 0 (Master): Fruity Limiter
        b.writeText (204, "Master");
        b.writeText (201, "Fruity Limiter");
        b.writeText (203, "Master Limiter");

        // Insert 1 (Kick 1:1): Parametric EQ 2 + Fast Dist (bypassed!)
        b.writeText (204, "KickIns");
        b.writeText (201, "Fruity parametric EQ 2");
        b.writeText (203, "Kick EQ");
        b.writeText (201, "Fruity Fast Dist");
        b.writeText (203, "Kick Grit");
        b.writeU8 (0, 0); // bypassed!

        // Insert 2 (Bass 1:1): Compressor (takesSidechain!) + Gross Beat (VolumeShaper)
        b.writeText (204, "BassIns");
        b.writeText (201, "Fruity Compressor");
        b.writeText (203, "Bass Comp");
        b.writeText (201, "Gross Beat");
        b.writeText (203, "Bass Pump");

        // Insert 3 (Shared Bus): Reverb 2, Delay 3, Chorus, Flanger, Phaser, plus unmapped Patcher
        b.writeText (204, "SynthBus");
        b.writeText (201, "Fruity Reeverb 2");
        b.writeText (201, "Fruity delay 3");
        b.writeText (201, "Fruity Chorus");
        b.writeText (201, "Fruity Flanger");
        b.writeText (201, "Fruity Phaser");
        b.writeText (201, "Patcher");
        b.writeText (203, "Custom Patcher");

        // Mixer routing: Insert 1 -> Insert 2 at 0% (sidechain!), Insert 1 -> Insert 3 at 0% (no sidechain-capable slot -> warning)
        {
            std::vector<uint8_t> mp;
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 0, 12800); // Kick -> Master
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 2, 0);     // Kick -> Bass sidechain (0%)
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 3, 0);     // Kick -> SynthBus sidechain (0%, no comp -> warning)
            b.writeData (236, mp);
        }

        const auto parsed = FlpImport::parseBuffer (b.build());
        check (parsed.ok(), "Mixer FX + sidechain FLP parses cleanly");
        const auto res = FlpImport::buildSession (parsed.project, torq::File(), engine.formatManager, { 48000.0, {}, {} });
        check (res.ok(), "Mixer FX + sidechain session builds cleanly");

        // 10 stock FX mapped: Limiter + PEQ2 + FastDist + Comp + GrossBeat + Reverb2 + Delay3 + Chorus + Flanger + Phaser
        check (res.report.fxMapped >= 10, "All 10 stock FL effects mapped (" + torq::String (res.report.fxMapped) + ")");
        check (res.report.sidechainsWired == 1, "1 sidechain wired (Kick -> Bass Compressor)");

        torq::uint32 kickId = 0, bassId = 0, synthBusId = 0, masterId = 0;
        for (const auto& t : res.loaded.state.tracks)
        {
            if (t.name == "Kick") kickId = t.id;
            if (t.name == "Bass") bassId = t.id;
            if (t.isBus && ! t.isMaster && t.name == "SynthBus") synthBusId = t.id;
            if (t.isMaster) masterId = t.id;
        }

        check (kickId != 0 && bassId != 0 && synthBusId != 0 && masterId != 0, "Expected tracks, bus, and master exist");
        const auto* bassTrack = res.loaded.state.findTrack (bassId);
        check (bassTrack != nullptr && bassTrack->sidechains.size() == 1
                   && bassTrack->sidechains[0].keyTrackId == kickId
                   && bassTrack->sidechains[0].slotId >= 2u,
               "Bass track sidechains entry targets Compressor slot with Kick as keyTrackId");

        // Verify bypassed flag preserved on Kick's Fast Dist slot
        bool foundBypassedSlot = false;
        if (const auto it = res.loaded.effects.find (kickId); it != res.loaded.effects.end() && it->second != nullptr)
        {
            for (auto* slot : it->second->getChildWithTagNameIterator ("SLOT"))
                if (slot->getBoolAttribute ("bypassed"))
                    foundBypassedSlot = true;
        }
        check (foundBypassedSlot, "Bypassed FX slot preserves bypassed=\"1\" attribute");

        // Verify unmapped Patcher warning + missing sidechain-slot warning
        bool hasPatcherWarn = false;
        bool hasNoScSlotWarn = false;
        for (const auto& w : res.report.warnings)
        {
            if (w.containsIgnoreCase ("Patcher"))
                hasPatcherWarn = true;
            if (w.containsIgnoreCase ("Sidechain") && w.containsIgnoreCase ("no sidechain-capable"))
                hasNoScSlotWarn = true;
        }
        check (hasPatcherWarn, "Unmapped FX (Patcher) logged in Report::warnings");
        check (hasNoScSlotWarn, "0%-level sidechain to insert without sidechain-capable slot logs warning");

        // End-to-end: load ALL generated stock FX chains through AudioEngine::loadTrackEffects!
        engine.session.reset (res.loaded.state, {});
        engine.clearTrackEffects();
        bool loadedDone = false;
        torq::String loadErrors;
        engine.loadTrackEffects (res.loaded.effects, [&] (const torq::String& err)
        {
            loadErrors = err;
            loadedDone = true;
        });
        check (runUntil ([&] { return loadedDone; }, 5000) && loadErrors.isEmpty(),
               "AudioEngine::loadTrackEffects restores all 10 mapped stock FX slots with zero errors: " + loadErrors);

        // Verify Master has Limiter (1 slot), Kick has Sampler + EQ + FastDist (3 slots), SynthBus has 5 slots
        check (engine.getTrackEffects().getNumSlots (masterId) == 1, "Master track loaded 1 FX slot (Limiter)");
        check (engine.getTrackEffects().getNumSlots (kickId) == 3, "Kick track loaded 3 slots (Sampler + PEQ2 + bypassed Distortion)");
        check (engine.getTrackEffects().getNumSlots (bassId) == 3, "Bass track loaded 3 slots (Sampler + Compressor + VolumeShaper)");
        check (engine.getTrackEffects().getNumSlots (synthBusId) == 5, "SynthBus loaded 5 FX slots (Reverb, Delay, Chorus, Flanger, Phaser)");

        engine.clearTrackEffects();
    }

    //==========================================================================
    // Test 9 (Phase 2): Fruity Wrapper TLV decoding (VST3/CLAP/AU/VST2) + KnownPluginList matching

    void testFruityWrapperDecodingAndMatching (AudioEngine& engine)
    {
        // Build synthetic TLV blobs matching FlpEffectMap::decodeFruityWrapper contract
        const std::vector<uint8_t> fuidBytes {
            0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
            0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10
        };
        const std::vector<uint8_t> vst3State { 'V', 'S', 'T', '3', 0x11, 0x22, 0x33, 0x44 };
        const auto vst3Blob = FlpBuilder::makeWrapperBlob (2u, "SuperSynth", "AcmeAudio",
                                                           "/Library/Audio/Plug-Ins/VST3/SuperSynth.vst3",
                                                           51u, fuidBytes, vst3State);

        const std::string clapId = "com.acme.clap.eq";
        const std::vector<uint8_t> clapState { 'C', 'L', 'A', 'P', 0x55, 0x66 };
        const auto clapBlob = FlpBuilder::makeWrapperBlob (3u, "AcmeEQ", "AcmeAudio",
                                                           "/Library/Audio/Plug-Ins/CLAP/AcmeEQ.clap",
                                                           56u, std::vector<uint8_t> (clapId.begin(), clapId.end()), clapState);

        const std::string auId = "aufx,dely,Acme";
        const std::vector<uint8_t> auState { 'A', 'U', 'P', 'L', 0x77, 0x88 };
        const auto auBlob = FlpBuilder::makeWrapperBlob (4u, "AcmeDelay", "AcmeAudio",
                                                         "/Library/Audio/Plug-Ins/Components/AcmeDelay.component",
                                                         57u, std::vector<uint8_t> (auId.begin(), auId.end()), auState);

        const std::vector<uint8_t> vst2Id { 0x53, 0x72, 0x6D, 0x31 }; // 'Srm1'
        const auto vst2Blob = FlpBuilder::makeWrapperBlob (1u, "Serum", "Xfer",
                                                           "C:\\VstPlugins\\Serum_x64.dll",
                                                           50u, vst2Id, { 0x01, 0x02, 0x03 });

        // 1) Direct decodeFruityWrapper checks
        const auto w3 = FlpEffectMap::decodeFruityWrapper (vst3Blob);
        check (w3.isWrapper && w3.format == FlpEffectMap::WrapperFormat::vst3
                   && w3.pluginName == "SuperSynth" && w3.vendor == "AcmeAudio"
                   && w3.uniqueId == "0123456789ABCDEFFEDCBA9876543210"
                   && w3.rawState == vst3State,
               "Fruity Wrapper decodes VST3 FUID, metadata, and raw state accurately");

        const auto wc = FlpEffectMap::decodeFruityWrapper (clapBlob);
        check (wc.isWrapper && wc.format == FlpEffectMap::WrapperFormat::clap
                   && wc.pluginName == "AcmeEQ" && wc.uniqueId == "com.acme.clap.eq"
                   && wc.rawState == clapState,
               "Fruity Wrapper decodes CLAP string ID, metadata, and raw state accurately");

        const auto wa = FlpEffectMap::decodeFruityWrapper (auBlob);
        check (wa.isWrapper && wa.format == FlpEffectMap::WrapperFormat::au
                   && wa.pluginName == "AcmeDelay" && wa.uniqueId == "aufx,dely,Acme"
                   && wa.rawState == auState,
               "Fruity Wrapper decodes AU 4CC triplet, metadata, and raw state accurately");

        const auto w2 = FlpEffectMap::decodeFruityWrapper (vst2Blob);
        check (w2.isWrapper && w2.format == FlpEffectMap::WrapperFormat::vst2
                   && w2.pluginName == "Serum",
               "Fruity Wrapper classifies VST2 blob accurately");

        // 2) KnownPluginList matching inside FlpImport::buildSession
        torq::KnownPluginList kp;
        {
            torq::PluginDescription d;
            d.name = "SuperSynth";
            d.descriptiveName = "SuperSynth";
            d.pluginFormatName = "VST3";
            d.manufacturerName = "AcmeAudio";
            d.fileOrIdentifier = "/Library/Audio/Plug-Ins/VST3/SuperSynth.vst3";
            d.isInstrument = true;
            kp.addType (d);
        }
        {
            torq::PluginDescription d;
            d.name = "AcmeEQ";
            d.descriptiveName = "AcmeEQ";
            d.pluginFormatName = "CLAP";
            d.manufacturerName = "AcmeAudio";
            d.fileOrIdentifier = "com.acme.clap.eq";
            d.isInstrument = false;
            kp.addType (d);
        }
        {
            torq::PluginDescription d;
            d.name = "AcmeDelay";
            d.descriptiveName = "AcmeDelay";
            d.pluginFormatName = "AudioUnit";
            d.manufacturerName = "AcmeAudio";
            d.fileOrIdentifier = "AudioUnit:Effects/aufx,dely,Acme";
            d.isInstrument = false;
            kp.addType (d);
        }
        {
            // Installed VST3 equivalent of the VST2 "Serum"
            torq::PluginDescription d;
            d.name = "Serum";
            d.descriptiveName = "Serum";
            d.pluginFormatName = "VST3";
            d.manufacturerName = "Xfer";
            d.fileOrIdentifier = "/Library/Audio/Plug-Ins/VST3/Serum.vst3";
            d.isInstrument = true;
            kp.addType (d);
        }

        FlpBuilder b (0, 2, 96, true);
        b.writeAsciiString (199, "21.2.0");
        b.writeU32 (156, 124000);

        // Ch 0: VST3 Generator (SuperSynth) -> Insert 1
        b.writeU16 (64, 0);
        b.writeU8 (21, 2);
        b.writeText (201, "Fruity wrapper");
        b.writeText (203, "SuperSynth Lead");
        b.writeData (213, vst3Blob);
        b.writeU16 (97, 1);

        // Ch 1: VST2 Generator (Serum) -> Insert 2 (must be skipped cleanly with VST2 notice!)
        b.writeU16 (64, 1);
        b.writeU8 (21, 2);
        b.writeText (201, "Fruity wrapper");
        b.writeText (203, "Serum Bass");
        b.writeData (213, vst2Blob);
        b.writeU16 (97, 2);

        // Mixer Insert 0 (Master) + Insert 1 (CLAP + AU wrapper FX)
        b.writeText (204, "Master");
        b.writeText (204, "LeadIns");
        b.writeText (201, "Fruity wrapper");
        b.writeText (203, "AcmeEQ");
        b.writeData (213, clapBlob);
        b.writeText (201, "Fruity wrapper");
        b.writeText (203, "AcmeDelay");
        b.writeData (213, auBlob);

        const auto parsed = FlpImport::parseBuffer (b.build());
        check (parsed.ok(), "Wrapper test FLP parses cleanly");

        FlpImport::Options opts;
        opts.sampleRate = 48000.0;
        opts.knownPlugins = &kp;
        const auto res = FlpImport::buildSession (parsed.project, torq::File(), engine.formatManager, opts);
        check (res.ok(), "Wrapper test session builds cleanly");
        check (res.report.wrappersMapped == 3, "3 third-party wrappers mapped (VST3 gen + CLAP FX + AU FX)");
        check (res.report.vst2Skipped == 1, "1 VST2 plugin skipped and counted in Report::vst2Skipped");

        torq::uint32 leadId = 0, serumId = 0;
        for (const auto& t : res.loaded.state.tracks)
        {
            if (t.name == "SuperSynth Lead") leadId = t.id;
            if (t.name == "Serum Bass") serumId = t.id;
        }
        check (leadId != 0 && serumId != 0, "Generator tracks created");
        check (res.loaded.effects.count (leadId) == 1 && res.loaded.effects.at (leadId)->getNumChildElements() == 3,
               "SuperSynth Lead has 3 <SLOT> children (VST3 generator + CLAP FX + AU FX)");
        check (res.loaded.effects.count (serumId) == 0,
               "Skipped VST2 Serum track has empty effects chain");

        const auto summary = res.report.summaryText();
        check (summary.contains ("VST2 skipped") && summary.contains ("Serum"),
               "Report::summaryText includes VST2 skipped notice and Serum details");
    }

    //==========================================================================
    // Test 10 (Phase 2): Bus-to-bus parallel send emission + cycle rejection in FlpImport::buildSession

    void testBusToBusParallelSends (AudioEngine& engine)
    {
        FlpBuilder b (0, 2, 96, true);
        b.writeAsciiString (199, "21.2.0");
        b.writeU32 (156, 120000);

        // Ch 0 & Ch 1 both target Insert 1 -> creates Drums Bus (isBus = true)
        b.writeU16 (64, 0); b.writeU8 (21, 0); b.writeText (203, "Kick");  b.writeU16 (97, 1);
        b.writeU16 (64, 1); b.writeU8 (21, 0); b.writeText (203, "Snare"); b.writeU16 (97, 1);

        // Mixer inserts: 0 Master, 1 Drums Bus, 2 Reverb Return, 3 Delay Return
        b.writeText (204, "Master");
        b.writeText (204, "Drums Bus");
        b.writeText (204, "Reverb Return");
        b.writeText (204, "Delay Return");

        {
            std::vector<uint8_t> mp;
            // Drums Bus (1) -> Master (0) + parallel send to Reverb (2) @ 8000 + parallel send to Delay (3) @ 6400
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 0, 12800);
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 2, 8000);
            FlpBuilder::appendMixerParam (mp, 0xC4u, 1, 3, 6400);
            // Reverb Return (2) -> Master (0) + parallel send to Delay (3) @ 4000
            FlpBuilder::appendMixerParam (mp, 0xC4u, 2, 0, 12800);
            FlpBuilder::appendMixerParam (mp, 0xC4u, 2, 3, 4000);
            // Delay Return (3) -> Master (0) + CYCLIC send back to Drums Bus (1) @ 5000 (must be rejected!)
            FlpBuilder::appendMixerParam (mp, 0xC4u, 3, 0, 12800);
            FlpBuilder::appendMixerParam (mp, 0xC4u, 3, 1, 5000);
            b.writeData (236, mp);
        }

        const auto parsed = FlpImport::parseBuffer (b.build());
        check (parsed.ok(), "Bus-to-bus parallel send FLP parses cleanly");
        const auto res = FlpImport::buildSession (parsed.project, torq::File(), engine.formatManager, { 48000.0, {}, {} });
        check (res.ok(), "Bus-to-bus parallel send session builds cleanly");
        check (res.report.busesCreated == 3, "3 buses created (Drums Bus, Reverb Return, Delay Return)");

        const SessionTrack* drumsBus = nullptr;
        const SessionTrack* reverbBus = nullptr;
        const SessionTrack* delayBus = nullptr;
        for (const auto& t : res.loaded.state.tracks)
        {
            if (t.isBus && ! t.isMaster && t.name == "Drums Bus") drumsBus = &t;
            if (t.isBus && ! t.isMaster && t.name == "Reverb Return") reverbBus = &t;
            if (t.isBus && ! t.isMaster && t.name == "Delay Return") delayBus = &t;
        }

        check (drumsBus != nullptr && reverbBus != nullptr && delayBus != nullptr, "All 3 bus tracks found");
        if (drumsBus != nullptr && reverbBus != nullptr && delayBus != nullptr)
        {
            check (drumsBus->sends.size() == 2, "Drums Bus has 2 parallel bus-to-bus sends");
            check (drumsBus->findSend (reverbBus->id) != nullptr && drumsBus->findSend (delayBus->id) != nullptr,
                   "Drums Bus sends in parallel to both Reverb Return and Delay Return");
            check (reverbBus->sends.size() == 1 && reverbBus->findSend (delayBus->id) != nullptr,
                   "Reverb Return sends in parallel to Delay Return");
            check (delayBus->findSend (drumsBus->id) == nullptr,
                   "Cyclic bus-to-bus send (Delay Return -> Drums Bus) rejected cleanly");
        }

        bool hasCycleWarn = false;
        for (const auto& w : res.report.warnings)
            if (w.containsIgnoreCase ("cyclic"))
                hasCycleWarn = true;
        check (hasCycleWarn, "Cyclic bus-to-bus send rejection logged in Report::warnings");
    }
} // namespace

void runFlpImportTests (AudioEngine& engine)
{
    std::cout << "-- FlpImportTests --" << std::endl;
    testHeaderStringsAndTempo();
    testSamplersPatternsUnmappedSynthAndLongPattern (engine);
    testPlaylistClipsMixedFolderAndMarkers (engine);
    testZipExtractionAndZipSlip (engine);
    testMalformedAndTruncatedInputs (engine);
    testAutomationClipsAndTempoQuantization (engine);
    testPatternEditEventsToControllerLanes (engine);
    testMixerFxMappingAndSidechains (engine);
    testFruityWrapperDecodingAndMatching (engine);
    testBusToBusParallelSends (engine);
}
