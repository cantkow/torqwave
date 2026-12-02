#include "FlpImportTests.h"
#include "TestUtils.h"

#include "../Source/AudioEngine.h"
#include "../Source/AudioFileIO.h"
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
} // namespace

void runFlpImportTests (AudioEngine& engine)
{
    std::cout << "-- FlpImportTests --" << std::endl;
    testHeaderStringsAndTempo();
    testSamplersPatternsUnmappedSynthAndLongPattern (engine);
    testPlaylistClipsMixedFolderAndMarkers (engine);
    testZipExtractionAndZipSlip (engine);
    testMalformedAndTruncatedInputs (engine);
}
